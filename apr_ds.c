/* VK_FORMAT_D32_SFLOAT_S8_UINT for V3DV.
 *
 * V3D keeps 32-bit depth and stencil in separate surfaces (Mesa's OpenGL driver does
 * the same). The image holds both: planes[0] is a D32_SFLOAT surface and planes[1] an
 * S8 surface, which has the memory layout of R8_UINT. Tile loads, stores and views
 * pick the plane (mesa_patches.py). Transfers run on a temporary single-aspect image
 * over the same memory, so the existing D32_SFLOAT and R8_UINT paths do the work.
 * SPDX-License-Identifier: MIT */
#include "v3dv_cmd_buffer.h"
#include "v3dv_device.h"
#include "v3dv_entrypoints.h"
#include "v3dv_image.h"
#include "apr_ds.h"

static const VkImageAspectFlagBits both[2] = { VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_ASPECT_STENCIL_BIT };

bool
apr_is_d32s8(const struct v3dv_image *image)
{
   return image->vk.format == VK_FORMAT_D32_SFLOAT_S8_UINT;
}

/* One aspect of the image. Lives as long as the command buffer's recording. */
static struct v3dv_image *
part(struct v3dv_cmd_buffer *cmd, const struct v3dv_image *image, VkImageAspectFlagBits aspect)
{
   const bool stencil = aspect == VK_IMAGE_ASPECT_STENCIL_BIT;
   const VkImageCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .imageType = image->vk.image_type,
      .format = stencil ? VK_FORMAT_R8_UINT : VK_FORMAT_D32_SFLOAT,
      .extent = image->vk.extent,
      .mipLevels = image->vk.mip_levels,
      .arrayLayers = image->vk.array_layers,
      .samples = image->vk.samples,
      .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
               (stencil ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT),
   };
   VkImage handle;
   if (v3dv_CreateImage(v3dv_device_to_handle(cmd->device), &info, &cmd->device->vk.alloc, &handle) != VK_SUCCESS) {
      v3dv_flag_oom(cmd, NULL);
      return NULL;
   }
   v3dv_cmd_buffer_add_private_obj(cmd, (uintptr_t)handle, (v3dv_cmd_buffer_private_obj_destroy_cb)v3dv_DestroyImage);
   struct v3dv_image *r = v3dv_image_from_handle(handle);
   r->planes[0] = image->planes[stencil];
   return r;
}

/* Replaces the image and aspect of one side of a transfer. Other formats stay as they are. */
static bool
select_part(struct v3dv_cmd_buffer *cmd, VkImage *image, VkImageSubresourceLayers *sub, VkImageAspectFlagBits aspect)
{
   const struct v3dv_image *full = v3dv_image_from_handle(*image);
   if (!apr_is_d32s8(full))
      return true;
   struct v3dv_image *p = part(cmd, full, aspect);
   if (!p)
      return false;
   *image = v3dv_image_to_handle(p);
   sub->aspectMask = aspect == VK_IMAGE_ASPECT_STENCIL_BIT ? VK_IMAGE_ASPECT_COLOR_BIT : aspect;
   return true;
}

bool
apr_ds_copy_from_buffer(VkCommandBuffer commandBuffer, const VkCopyBufferToImageInfo2 *info)
{
   V3DV_FROM_HANDLE(v3dv_cmd_buffer, cmd, commandBuffer);
   if (!apr_is_d32s8(v3dv_image_from_handle(info->dstImage)))
      return false;
   for (uint32_t i = 0; i < info->regionCount; i++) {
      VkBufferImageCopy2 r = info->pRegions[i];
      VkCopyBufferToImageInfo2 one = *info;
      one.regionCount = 1;
      one.pRegions = &r;
      if (!select_part(cmd, &one.dstImage, &r.imageSubresource, r.imageSubresource.aspectMask))
         return true;
      v3dv_CmdCopyBufferToImage2(commandBuffer, &one);
   }
   return true;
}

bool
apr_ds_copy_to_buffer(VkCommandBuffer commandBuffer, const VkCopyImageToBufferInfo2 *info)
{
   V3DV_FROM_HANDLE(v3dv_cmd_buffer, cmd, commandBuffer);
   if (!apr_is_d32s8(v3dv_image_from_handle(info->srcImage)))
      return false;
   for (uint32_t i = 0; i < info->regionCount; i++) {
      VkBufferImageCopy2 r = info->pRegions[i];
      VkCopyImageToBufferInfo2 one = *info;
      one.regionCount = 1;
      one.pRegions = &r;
      if (!select_part(cmd, &one.srcImage, &r.imageSubresource, r.imageSubresource.aspectMask))
         return true;
      v3dv_CmdCopyImageToBuffer2(commandBuffer, &one);
   }
   return true;
}

bool
apr_ds_copy_image(VkCommandBuffer commandBuffer, const VkCopyImageInfo2 *info)
{
   V3DV_FROM_HANDLE(v3dv_cmd_buffer, cmd, commandBuffer);
   const bool src = apr_is_d32s8(v3dv_image_from_handle(info->srcImage));
   if (!src && !apr_is_d32s8(v3dv_image_from_handle(info->dstImage)))
      return false;
   for (uint32_t i = 0; i < info->regionCount; i++) {
      /* The other side may be a color image (maintenance8), so look at ours. */
      const VkImageAspectFlags mask = src ? info->pRegions[i].srcSubresource.aspectMask : info->pRegions[i].dstSubresource.aspectMask;
      for (int a = 0; a < 2; a++) {
         if (!(mask & both[a]))
            continue;
         VkImageCopy2 r = info->pRegions[i];
         VkCopyImageInfo2 one = *info;
         one.regionCount = 1;
         one.pRegions = &r;
         if (!select_part(cmd, &one.srcImage, &r.srcSubresource, both[a]) ||
             !select_part(cmd, &one.dstImage, &r.dstSubresource, both[a]))
            return true;
         v3dv_CmdCopyImage2(commandBuffer, &one);
      }
   }
   return true;
}

bool
apr_ds_blit(VkCommandBuffer commandBuffer, const VkBlitImageInfo2 *info)
{
   V3DV_FROM_HANDLE(v3dv_cmd_buffer, cmd, commandBuffer);
   /* Depth/stencil blits need equal formats. */
   if (!apr_is_d32s8(v3dv_image_from_handle(info->srcImage)))
      return false;
   for (uint32_t i = 0; i < info->regionCount; i++) {
      for (int a = 0; a < 2; a++) {
         if (!(info->pRegions[i].srcSubresource.aspectMask & both[a]))
            continue;
         VkImageBlit2 r = info->pRegions[i];
         VkBlitImageInfo2 one = *info;
         one.regionCount = 1;
         one.pRegions = &r;
         if (!select_part(cmd, &one.srcImage, &r.srcSubresource, both[a]) ||
             !select_part(cmd, &one.dstImage, &r.dstSubresource, both[a]))
            return true;
         v3dv_CmdBlitImage2(commandBuffer, &one);
      }
   }
   return true;
}

bool
apr_ds_clear(VkCommandBuffer commandBuffer, VkImage image, VkImageLayout layout, const VkClearDepthStencilValue *value,
             uint32_t count, const VkImageSubresourceRange *ranges)
{
   V3DV_FROM_HANDLE(v3dv_cmd_buffer, cmd, commandBuffer);
   const struct v3dv_image *full = v3dv_image_from_handle(image);
   if (!apr_is_d32s8(full))
      return false;
   for (uint32_t i = 0; i < count; i++) {
      for (int a = 0; a < 2; a++) {
         if (!(ranges[i].aspectMask & both[a]))
            continue;
         struct v3dv_image *p = part(cmd, full, both[a]);
         if (!p)
            return true;
         VkImageSubresourceRange r = ranges[i];
         if (both[a] == VK_IMAGE_ASPECT_DEPTH_BIT) {
            r.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            v3dv_CmdClearDepthStencilImage(commandBuffer, v3dv_image_to_handle(p), layout, value, 1, &r);
         } else {
            const VkClearColorValue s = { .uint32 = { value->stencil & 0xff } };
            r.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            v3dv_CmdClearColorImage(commandBuffer, v3dv_image_to_handle(p), layout, &s, 1, &r);
         }
      }
   }
   return true;
}

bool
apr_ds_resolve(struct v3dv_cmd_buffer *cmd, struct v3dv_image *dst, struct v3dv_image *src, const VkImageResolve2 *region)
{
   if (!apr_is_d32s8(src))
      return false;
   for (int a = 0; a < 2; a++) {
      if (!(region->srcSubresource.aspectMask & both[a]))
         continue;
      VkImageResolve2 r = *region;
      VkImage s = v3dv_image_to_handle(src), d = v3dv_image_to_handle(dst);
      if (!select_part(cmd, &s, &r.srcSubresource, both[a]) || !select_part(cmd, &d, &r.dstSubresource, both[a]))
         return true;
      v3dv_cmd_buffer_resolve_image(cmd, v3dv_image_from_handle(d), v3dv_image_from_handle(s),
                                    a ? VK_FORMAT_R8_UINT : VK_FORMAT_D32_SFLOAT, &r);
   }
   return true;
}
