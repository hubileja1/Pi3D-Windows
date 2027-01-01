/* BC4, BC5, BC6H and BC7 textures. V3D samples only BC1 to BC3.
 * The image is stored decoded, in a format V3D samples, followed by the original blocks. Copies
 * run on the CPU at submit time, after the GPU is idle: they move the blocks and decode what was
 * written. Copies out of the image return the original bytes. SPDX-License-Identifier: MIT */
#include "v3dv_device.h"
#include "v3dv_cmd_buffer.h"
#include "v3dv_image.h"
#include "apr_bc.h"

#include <xf86drm.h>
#include <sys/mman.h>
#include "drm-uapi/v3d_drm.h"
#include "common/v3d_tiling.h"
#include "common/v3d_util.h"
#include "pipe/p_state.h"
#include "util/format/u_format_bptc.h"
#include "util/format/u_format_rgtc.h"
#include "util/half_float.h"
#include "util/rgtc.h"
#include "vk_format.h"

VkFormat
apr_bc_storage(VkFormat f)
{
   switch (f) {
   case VK_FORMAT_BC4_UNORM_BLOCK: return VK_FORMAT_R8_UNORM;
   case VK_FORMAT_BC4_SNORM_BLOCK: return VK_FORMAT_R8_SNORM;
   case VK_FORMAT_BC5_UNORM_BLOCK: return VK_FORMAT_R8G8_UNORM;
   case VK_FORMAT_BC5_SNORM_BLOCK: return VK_FORMAT_R8G8_SNORM;
   case VK_FORMAT_BC6H_UFLOAT_BLOCK:
   case VK_FORMAT_BC6H_SFLOAT_BLOCK: return VK_FORMAT_R16G16B16A16_SFLOAT;
   case VK_FORMAT_BC7_UNORM_BLOCK: return VK_FORMAT_R8G8B8A8_UNORM;
   case VK_FORMAT_BC7_SRGB_BLOCK: return VK_FORMAT_R8G8B8A8_SRGB;
   default: return VK_FORMAT_UNDEFINED;
   }
}

static uint32_t
block_bytes(const struct v3dv_image *image)
{
   return vk_format_get_blocksize(image->apr_bc ? image->apr_bc : image->vk.format);
}

/* ---- where the original blocks are ---- */

static uint64_t
level_size(const struct v3dv_image *image, uint32_t level)
{
   return (uint64_t)DIV_ROUND_UP(u_minify(image->vk.extent.width, level), 4) *
          DIV_ROUND_UP(u_minify(image->vk.extent.height, level), 4) *
          u_minify(image->vk.extent.depth, level) * block_bytes(image);
}

static uint64_t
layer_size(const struct v3dv_image *image)
{
   uint64_t n = 0;
   for (uint32_t l = 0; l < image->vk.mip_levels; l++)
      n += level_size(image, l);
   return n;
}

VkResult
apr_bc_add_blocks(struct v3dv_image *image)
{
   image->apr_blocks = align64(image->non_disjoint_size, 64);
   const uint64_t total = image->apr_blocks + layer_size(image) * image->vk.array_layers;
   if (total > UINT32_MAX - 4096)
      return VK_ERROR_OUT_OF_DEVICE_MEMORY;
   image->non_disjoint_size = total;
   return VK_SUCCESS;
}

/* ---- CPU access ---- */

static uint8_t *
bo_ptr(struct v3dv_device *device, struct v3dv_bo *bo)
{
   struct drm_v3d_mmap_bo m = { .handle = bo->handle };
   if (drmIoctl(device->pdevice->render_fd, DRM_IOCTL_V3D_MMAP_BO, &m))
      return NULL;
   void *p = mmap(NULL, bo->size, PROT_READ | PROT_WRITE, MAP_SHARED, device->pdevice->render_fd, m.offset);
   return p == MAP_FAILED ? NULL : p;      /* persistent, ends with the BO */
}

struct rect { uint32_t level, slice, x, y, w, h; };      /* in blocks; slice is a layer or a depth slice */

static uint8_t *
original(const struct v3dv_image *image, uint8_t *mem, const struct rect *r, uint32_t *stride)
{
   uint64_t o = image->planes[0].mem_offset + image->apr_blocks;
   const uint32_t bw = DIV_ROUND_UP(u_minify(image->vk.extent.width, r->level), 4);
   const uint32_t bh = DIV_ROUND_UP(u_minify(image->vk.extent.height, r->level), 4);
   uint32_t z = r->slice;
   if (image->vk.image_type != VK_IMAGE_TYPE_3D) {
      o += layer_size(image) * z;
      z = 0;
   }
   for (uint32_t l = 0; l < r->level; l++)
      o += level_size(image, l);
   *stride = bw * block_bytes(image);
   return mem + o + ((uint64_t)z * bh + r->y) * *stride + r->x * block_bytes(image);
}

/* Blocks or texels of an image that V3D stores natively. */
static void
native(const struct v3dv_image *image, uint8_t *mem, const struct rect *r, uint8_t *cpu, uint32_t stride, bool write)
{
   const struct v3d_resource_slice *s = &image->planes[0].slices[r->level];
   const uint32_t cpp = image->planes[0].cpp;
   uint8_t *gpu = mem + v3dv_layer_offset(image, r->level, r->slice, 0);
   const struct pipe_box box = { .x = r->x, .y = r->y, .width = r->w, .height = r->h, .depth = 1 };
   if (s->tiling == V3D_TILING_RASTER) {
      for (uint32_t y = 0; y < r->h; y++) {
         uint8_t *g = gpu + (r->y + y) * s->stride + r->x * cpp;
         memcpy(write ? g : cpu + y * stride, write ? cpu + y * stride : g, r->w * cpp);
      }
   } else if (write) {
      v3d_store_tiled_image(gpu, s->stride, cpu, stride, s->tiling, cpp, s->padded_height, &box);
   } else {
      v3d_load_tiled_image(cpu, stride, gpu, s->stride, s->tiling, cpp, s->padded_height, &box);
   }
}

static void
decode(const struct v3dv_image *image, uint8_t *mem, const struct rect *r, const uint8_t *blocks, uint32_t stride)
{
   const uint32_t cpp = image->planes[0].cpp, size = block_bytes(image);
   const uint32_t w = MIN2(r->w * 4, u_minify(image->vk.extent.width, r->level) - r->x * 4);
   uint8_t *row = malloc((size_t)r->w * 4 * 4 * 8);
   float *f = image->apr_bc == VK_FORMAT_BC6H_UFLOAT_BLOCK || image->apr_bc == VK_FORMAT_BC6H_SFLOAT_BLOCK ?
      malloc((size_t)r->w * 4 * 4 * 16) : NULL;
   if (!row)
      goto out;
   for (uint32_t by = 0; by < r->h; by++) {
      const uint8_t *src = blocks + by * stride;
      const uint32_t h = MIN2(4, u_minify(image->vk.extent.height, r->level) - (r->y + by) * 4);
      const uint32_t pitch = r->w * 4 * cpp;
      switch (image->apr_bc) {
      case VK_FORMAT_BC7_UNORM_BLOCK:
      case VK_FORMAT_BC7_SRGB_BLOCK:
         util_format_bptc_rgba_unorm_unpack_rgba_8unorm(row, pitch, src, stride, w, h);
         break;
      case VK_FORMAT_BC6H_UFLOAT_BLOCK:
      case VK_FORMAT_BC6H_SFLOAT_BLOCK:
         if (!f)
            goto out;
         (image->apr_bc == VK_FORMAT_BC6H_UFLOAT_BLOCK ? util_format_bptc_rgb_ufloat_unpack_rgba_float
                                                       : util_format_bptc_rgb_float_unpack_rgba_float)(f, r->w * 64, src, stride, w, h);
         for (uint32_t i = 0; i < r->w * 4 * h * 4; i++)
            ((uint16_t *)row)[i] = _mesa_float_to_half(f[i]);
         break;
      default: {
         const bool is_signed = image->apr_bc == VK_FORMAT_BC4_SNORM_BLOCK || image->apr_bc == VK_FORMAT_BC5_SNORM_BLOCK;
         const uint32_t comps = size / 8;
         for (uint32_t y = 0; y < h; y++) {
            for (uint32_t x = 0; x < w; x++) {
               for (uint32_t c = 0; c < comps; c++) {
                  uint8_t *d = row + y * pitch + x * comps + c;
                  const uint8_t *b = src + x / 4 * size + c * 8;
                  if (is_signed)
                     util_format_signed_fetch_texel_rgtc(0, (const signed char *)b, x & 3, y, (signed char *)d, 1);
                  else
                     util_format_unsigned_fetch_texel_rgtc(0, b, x & 3, y, d, 1);
               }
            }
         }
      }
      }
      const struct rect t = { r->level, r->slice, r->x * 4, (r->y + by) * 4, w, h };
      native(image, mem, &t, row, pitch, true);
   }
out:
   free(row);
   free(f);
}

static void
put(struct v3dv_device *device, const struct v3dv_image *image, const struct rect *r, const uint8_t *data, uint32_t stride)
{
   uint8_t *mem = bo_ptr(device, image->planes[0].mem->bo);
   if (!mem)
      return;
   if (!image->apr_bc) {
      native(image, mem, r, (uint8_t *)data, stride, true);
      return;
   }
   uint32_t os;
   uint8_t *o = original(image, mem, r, &os);
   for (uint32_t y = 0; y < r->h; y++)
      memcpy(o + y * os, data + y * stride, r->w * block_bytes(image));
   decode(image, mem, r, data, stride);
}

static void
get(struct v3dv_device *device, const struct v3dv_image *image, const struct rect *r, uint8_t *data, uint32_t stride)
{
   uint8_t *mem = bo_ptr(device, image->planes[0].mem->bo);
   if (!mem)
      return;
   if (!image->apr_bc) {
      native(image, mem, r, data, stride, false);
      return;
   }
   uint32_t os;
   const uint8_t *o = original(image, mem, r, &os);
   for (uint32_t y = 0; y < r->h; y++)
      memcpy(data + y * stride, o + y * os, r->w * block_bytes(image));
}

/* ---- commands ---- */

struct copy {
   struct v3dv_image *src, *dst;      /* one of them may be NULL: then the buffer */
   struct v3dv_buffer *buffer;
   uint64_t offset;
   uint32_t stride, slice_bytes, slices;
   struct rect from, to;
};
struct batch { uint32_t count; struct copy copy[]; };

void
apr_bc_run(struct v3dv_device *device, const void *data)
{
   const struct batch *b = data;
   for (uint32_t i = 0; i < b->count; i++) {
      const struct copy *c = &b->copy[i];
      const uint32_t size = block_bytes(c->src ? c->src : c->dst), tight = c->to.w * size;
      uint8_t *tmp = malloc((size_t)tight * c->to.h);
      uint8_t *buf = c->buffer ? bo_ptr(device, c->buffer->mem->bo) : NULL;
      if (!tmp || (c->buffer && !buf)) {
         mesa_loge("apr: BC copy failed, out of memory");
         free(tmp);
         continue;
      }
      if (buf)
         buf += c->buffer->mem_offset + c->offset;
      for (uint32_t z = 0; z < c->slices; z++) {
         struct rect from = c->from, to = c->to;
         from.slice += z;
         to.slice += z;
         /* Through cached memory: GPU memory is slow to read more than once. */
         if (c->src)
            get(device, c->src, &from, tmp, tight);
         else
            for (uint32_t y = 0; y < to.h; y++)
               memcpy(tmp + y * tight, buf + (uint64_t)z * c->slice_bytes + y * c->stride, tight);
         if (c->dst)
            put(device, c->dst, &to, tmp, tight);
         else
            for (uint32_t y = 0; y < to.h; y++)
               memcpy(buf + (uint64_t)z * c->slice_bytes + y * c->stride, tmp + y * tight, tight);
      }
      free(tmp);
   }
}

static void
free_batch(VkDevice device, uint64_t obj, VkAllocationCallbacks *alloc)
{
   vk_free(alloc, (void *)(uintptr_t)obj);
}

static struct batch *
new_batch(struct v3dv_cmd_buffer *cmd, uint32_t count)
{
   struct batch *b = vk_zalloc(&cmd->device->vk.alloc, sizeof(*b) + count * sizeof(b->copy[0]), 8, VK_SYSTEM_ALLOCATION_SCOPE_COMMAND);
   if (!b) {
      v3dv_flag_oom(cmd, NULL);
      return NULL;
   }
   v3dv_cmd_buffer_add_private_obj(cmd, (uintptr_t)b, free_batch);
   return b;
}

static void
record(struct v3dv_cmd_buffer *cmd, const struct batch *b)
{
   v3dv_cmd_buffer_finish_job(cmd);
   struct v3dv_job *job = v3dv_cmd_buffer_create_cpu_job(cmd->device, V3DV_JOB_TYPE_CPU_APR_BC, cmd, -1);
   if (!job)
      return;
   job->cpu.apr_bc = b;
   list_addtail(&job->list_link, &cmd->jobs);
}

/* Rectangle and slices of a copy, in blocks of the image's own format. */
static struct rect
region_rect(const struct v3dv_image *image, const VkImageSubresourceLayers *s, VkOffset3D o, VkExtent3D e, uint32_t *slices)
{
   const VkFormat f = image->apr_bc ? image->apr_bc : image->vk.format;
   const uint32_t bw = vk_format_get_blockwidth(f), bh = vk_format_get_blockheight(f);
   const bool is_3d = image->vk.image_type == VK_IMAGE_TYPE_3D;
   *slices = is_3d ? e.depth : vk_image_subresource_layer_count(&image->vk, s);
   return (struct rect) { s->mipLevel, is_3d ? o.z : s->baseArrayLayer, o.x / bw, o.y / bh, DIV_ROUND_UP(e.width, bw), DIV_ROUND_UP(e.height, bh) };
}

void
apr_bc_copy_buffer(struct v3dv_cmd_buffer *cmd, struct v3dv_buffer *buffer, struct v3dv_image *image,
                   uint32_t count, const VkBufferImageCopy2 *regions, bool to_image)
{
   struct batch *b = new_batch(cmd, count);
   if (!b)
      return;
   b->count = count;
   for (uint32_t i = 0; i < count; i++) {
      const VkBufferImageCopy2 *r = &regions[i];
      struct copy *c = &b->copy[i];
      c->from = c->to = region_rect(image, &r->imageSubresource, r->imageOffset, r->imageExtent, &c->slices);
      *(to_image ? &c->dst : &c->src) = image;
      c->buffer = buffer;
      c->offset = r->bufferOffset;
      c->stride = DIV_ROUND_UP(r->bufferRowLength ? r->bufferRowLength : r->imageExtent.width, 4) * block_bytes(image);
      c->slice_bytes = DIV_ROUND_UP(r->bufferImageHeight ? r->bufferImageHeight : r->imageExtent.height, 4) * c->stride;
   }
   record(cmd, b);
}

void
apr_bc_copy_image(struct v3dv_cmd_buffer *cmd, struct v3dv_image *dst, struct v3dv_image *src, uint32_t count, const VkImageCopy2 *regions)
{
   struct batch *b = new_batch(cmd, count);
   if (!b)
      return;
   b->count = count;
   for (uint32_t i = 0; i < count; i++) {
      const VkImageCopy2 *r = &regions[i];
      struct copy *c = &b->copy[i];
      uint32_t slices;
      c->src = src;
      c->dst = dst;
      /* The extent is in texels of the source; both sides have the same number of blocks. */
      c->from = region_rect(src, &r->srcSubresource, r->srcOffset, r->extent, &c->slices);
      c->to = region_rect(dst, &r->dstSubresource, r->dstOffset, r->extent, &slices);
      c->slices = MAX2(c->slices, slices);
      c->to.w = c->from.w;
      c->to.h = c->from.h;
   }
   record(cmd, b);
}
