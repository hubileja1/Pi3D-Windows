"""Every change APR makes to Mesa 26.3.2. Each old text must occur exactly once.

The src/broadcom/vulkan and compiler directories are copied whole to the overlay,
because their files include each other by relative name. SPDX-License-Identifier: MIT
"""
import re, sys

WIN32_WSI = True

V = 'broadcom/vulkan/'
COMP = 'broadcom/compiler/'
CB = V + 'v3dv_cmd_buffer.c'
DEV, CL, CMDH, VX, Q, FMT = (V + n for n in ('v3dv_device.c', 'v3dv_cl.c', 'v3dv_cmd_buffer.h', 'v3dvx_cmd_buffer.c',
                                             'v3dv_queue.c', 'v3dv_formats.c'))
KINDS = (('meta_emit_copy_image_to_buffer_rcl', 'img>buf'), ('meta_emit_resolve_image_rcl', 'resolve'), ('meta_emit_copy_buffer_rcl', 'buf>buf'), ('meta_emit_copy_image_rcl', 'img>img'), ('meta_emit_clear_image_rcl', 'clear'), ('meta_emit_fill_buffer_rcl', 'fill'), ('meta_emit_copy_buffer_to_image_rcl', 'buf>img'))


class Regex(str):
    pass


def kind_patch(name, kind):
    return Regex(r'(\nv3dX\(%s\)\([^{]*\)\n\{\n)' % name), r'\1   job->apr_kind = "%s";\n' % kind


P = [
    # --- CL entry header -------------------------------------------------
    # vc7km accepts only BCL ranges that are contiguous, with end > start. V3DV
    # may chain several BOs, so the last one starts with a 5-byte slot where a
    # BRANCH to the first BO is written at submit. Unused slots hold NOPs.
    (CL, '''   uint32_t unusable_space = 0;
''', '''   uint32_t unusable_space = 0;
   const uint32_t header = cl == &cl->job->bcl ? V3DV_CL_ENTRY_BYTES : 0;
'''),
    (CL, 'space = align(space + unusable_space, devinfo->page_size);',
         'space = align(space + unusable_space + header, devinfo->page_size);'),
    (CL, 'branch.address = v3dv_cl_address(bo, 0);', 'branch.address = v3dv_cl_address(bo, header);'),
    (CL, '''   cl->next = cl->base;

   return true;''', '''   memset(cl->base, 1 /* NOP */, header);
   cl->next = cl->base + header;

   return true;'''),
    (CMDH, '   uint32_t suspended_bcl_end;\n',
           '   uint32_t suspended_bcl_end;\n   struct v3dv_bo *suspended_bcl_bo;\n'),
    (CMDH, 'struct v3dv_job {\n', '#define V3DV_CL_ENTRY_BYTES 5\n\nstruct v3dv_job {\n'),
    (VX, 'branch.address = v3dv_cl_address(NULL, resume_bo->offset);',
         'branch.address = v3dv_cl_address(NULL, resume_bo->offset + V3DV_CL_ENTRY_BYTES);'),
    (VX, '''   first_suspend->suspended_bcl_end = resume->bcl.bo->offset +
''', '''   first_suspend->suspended_bcl_bo = resume->bcl.bo;
   first_suspend->suspended_bcl_end = resume->bcl.bo->offset +
'''),
    (VX, '   assert(clone->bcl.base == clone->bcl.next);\n',
         '   assert(v3dv_cl_offset(&clone->bcl) == V3DV_CL_ENTRY_BYTES);\n'),
    # Upstream subtracts the BRANCH length from an offset taken before the BRANCH
    # was emitted, which would drop 5 bytes of the preceding packet.
    (VX, '''         copy_size = v3dv_cl_offset(&job->bcl);
''', '''         copy_size = v3dv_cl_offset(&job->bcl) - V3DV_CL_ENTRY_BYTES;
'''),
    (VX, '         copy_size = bo->cl_branch_offset - cl_packet_length(BRANCH);\n',
         '         copy_size = bo->cl_branch_offset - V3DV_CL_ENTRY_BYTES;\n'),
    (VX, '      memcpy(cl_start(&clone->bcl), bo->map, copy_size);\n',
         '      memcpy(cl_start(&clone->bcl), (uint8_t *)bo->map + V3DV_CL_ENTRY_BYTES, copy_size);\n'),
    (Q, '   submit.rcl_start = job->rcl.bo->offset;\n', '''   struct v3dv_bo *bcl_last_bo = job->suspending ? job->suspended_bcl_bo : job->bcl.bo;
   if (bcl_last_bo != bcl_fist_bo) {
      const uint32_t target = bcl_fist_bo->offset + V3DV_CL_ENTRY_BYTES;
      const uint8_t entry[V3DV_CL_ENTRY_BYTES] = {
         16 /* BRANCH */, target, target >> 8, target >> 16, target >> 24
      };
      assert(bcl_last_bo->map);
      memcpy(bcl_last_bo->map, entry, sizeof(entry));
      submit.bcl_start = bcl_last_bo->offset;
   }
   submit.rcl_start = job->rcl.bo->offset;
'''),

    # --- multiDrawIndirect and shaderDrawParameters ----------------------
    # V3D 7.1.10 can pass the base vertex to vertex shaders (the *_basevertex bits
    # in Mesa's own packet description). gl_DrawID stays a uniform, so an indirect
    # multi-draw whose shader reads it is emitted one record at a time.
    (DEV, '.multiDrawIndirect = false,', '.multiDrawIndirect = true,'),
    (DEV, '.shaderDrawParameters = false,', '.shaderDrawParameters = v3d_device_has_draw_index(&physical_device->devinfo),'),
    (COMP + 'v3d_compiler.h', '        struct qreg biid;\n', '        struct qreg biid;\n\n        /** Base vertex, requested through the shader record (V3D 7.1.10+). */\n        struct qreg base_vertex;\n'),
    (COMP + 'v3d_compiler.h', 'bool uses_iid, uses_biid, uses_vid;', 'bool uses_iid, uses_biid, uses_vid, uses_base_vertex;'),
    (COMP + 'vir.c', '        if (prog_data->uses_vid)\n', '''        prog_data->uses_base_vertex = BITSET_TEST(c->s->info.system_values_read,
                                                  SYSTEM_VALUE_FIRST_VERTEX);
        if (prog_data->uses_base_vertex)
                prog_data->vpm_input_size++;
        if (prog_data->uses_vid)
'''),
    (COMP + 'nir_to_vir.c', '                c->vid = ntq_emit_vpm_read(c, vpm_components++);\n', '''                c->vid = ntq_emit_vpm_read(c, vpm_components++);

        if (BITSET_TEST(c->s->info.system_values_read, SYSTEM_VALUE_FIRST_VERTEX))
                c->base_vertex = ntq_emit_vpm_read(c, vpm_components++);
'''),
    (COMP + 'nir_to_vir.c', '''                               SYSTEM_VALUE_BASE_INSTANCE)) {
                      index++;
               }
''', '''                               SYSTEM_VALUE_BASE_INSTANCE)) {
                      index++;
               }
               if (BITSET_TEST(c->s->info.system_values_read,
                               SYSTEM_VALUE_FIRST_VERTEX)) {
                      index++;
               }
'''),
    (COMP + 'nir_to_vir.c', '        case nir_intrinsic_load_instance_id:\n', '''        case nir_intrinsic_load_first_vertex:
                ntq_store_def(c, &instr->def, 0, vir_MOV(c, c->base_vertex));
                break;

        case nir_intrinsic_load_instance_id:
'''),
    (V + 'v3dvx_pipeline.c', '         shader.instance_id_read_by_vertex_shader = prog_data_vs->uses_iid;\n', '''         shader.instance_id_read_by_vertex_shader = prog_data_vs->uses_iid;
         shader.cs_basevertex = prog_data_vs_bin->uses_base_vertex;
         shader.vs_basevertex = prog_data_vs->uses_base_vertex;
'''),
    (VX, '                                 prog_data_vs_bin->uses_vid;\n', '''                                 prog_data_vs_bin->uses_base_vertex ||
                                 prog_data_vs_bin->uses_vid;
'''),
    (CB, 'static inline void\ncmd_buffer_set_view_index(', '''static inline void
cmd_buffer_set_draw_id(struct v3dv_cmd_buffer *cmd_buffer, uint32_t draw_id)
{
   if (draw_id != cmd_buffer->state.draw_id) {
      cmd_buffer->state.draw_id = draw_id;
      cmd_buffer->state.dirty |= V3DV_CMD_DIRTY_DRAW_ID;
   }
}

static inline void
cmd_buffer_set_view_index('''),
    # Upstream leaves the last multi-draw index in place for later draws.
    (CB, '   info.first_vertex = firstVertex;\n', '   info.first_vertex = firstVertex;\n   cmd_buffer_set_draw_id(cmd_buffer, 0);\n'),
    (CB, '   uint32_t vertex_count = indexCount * instanceCount;\n', '   uint32_t vertex_count = indexCount * instanceCount;\n   cmd_buffer_set_draw_id(cmd_buffer, 0);\n'),
    (CB, 'VKAPI_ATTR void VKAPI_CALL\nv3dv_CmdDrawIndirect(', 'static void\ndraw_indirect('),
    (CB, 'VKAPI_ATTR void VKAPI_CALL\nv3dv_CmdDrawIndexedIndirect(', 'static void\ndraw_indexed_indirect('),
    (CB, 'static void\nhandle_barrier(', '''static bool
pipeline_reads_draw_id(const struct v3dv_pipeline *pipeline)
{
   const enum broadcom_shader_stage stages[] = { BROADCOM_SHADER_VERTEX, BROADCOM_SHADER_VERTEX_BIN };
   for (unsigned s = 0; s < ARRAY_SIZE(stages); s++) {
      const struct v3d_uniform_list *u =
         &pipeline->shared_data->variants[stages[s]]->prog_data.base->uniforms;
      for (uint32_t i = 0; i < u->count; i++) {
         if (u->contents[i] == QUNIFORM_DRAW_ID)
            return true;
      }
   }
   return false;
}

typedef void (*draw_indirect_func)(VkCommandBuffer, VkBuffer, VkDeviceSize, uint32_t, uint32_t);

static void
multi_draw_indirect(VkCommandBuffer commandBuffer, VkBuffer buffer, VkDeviceSize offset,
                    uint32_t drawCount, uint32_t stride, uint32_t record_size, draw_indirect_func draw)
{
   V3DV_FROM_HANDLE(v3dv_cmd_buffer, cmd_buffer, commandBuffer);
   /* The packet holds the stride in 8 bits, in units of 4 bytes. */
   if (drawCount > 1 && (stride > 255 * 4 || pipeline_reads_draw_id(cmd_buffer->state.gfx.pipeline))) {
      for (uint32_t i = 0; i < drawCount; i++) {
         cmd_buffer_set_draw_id(cmd_buffer, i);
         draw(commandBuffer, buffer, offset + (VkDeviceSize)i * stride, 1, record_size);
      }
      return;
   }
   cmd_buffer_set_draw_id(cmd_buffer, 0);
   /* The application's stride is undefined for a single record. */
   draw(commandBuffer, buffer, offset, drawCount, drawCount > 1 ? stride : record_size);
}

VKAPI_ATTR void VKAPI_CALL
v3dv_CmdDrawIndirect(VkCommandBuffer commandBuffer, VkBuffer buffer, VkDeviceSize offset,
                     uint32_t drawCount, uint32_t stride)
{
   multi_draw_indirect(commandBuffer, buffer, offset, drawCount, stride,
                       sizeof(VkDrawIndirectCommand), draw_indirect);
}

VKAPI_ATTR void VKAPI_CALL
v3dv_CmdDrawIndexedIndirect(VkCommandBuffer commandBuffer, VkBuffer buffer, VkDeviceSize offset,
                            uint32_t drawCount, uint32_t stride)
{
   multi_draw_indirect(commandBuffer, buffer, offset, drawCount, stride,
                       sizeof(VkDrawIndexedIndirectCommand), draw_indexed_indirect);
}

static void
handle_barrier('''),

    # --- Names for APR_PROFILE -------------------------------------------
    (V + 'v3dv_pipeline.c', '    * compiler to remove that callback.\n    */\n', '    * compiler to remove that callback.\n    */\n   apr_shader_stats(message);\n'),
    (CMDH, '   struct v3dv_frame_tiling frame_tiling;\n\n   enum v3dv_ez_state ez_state;',
           '   const char *apr_kind;\n   char apr_io[64];      /* attachment loads and stores */\n'
           '   struct v3dv_frame_tiling frame_tiling;\n\n   enum v3dv_ez_state ez_state;'),
    (VX, '   assert((buffer != Z && buffer != STENCIL && buffer != ZSTENCIL) || !clear);\n', '''   assert((buffer != Z && buffer != STENCIL && buffer != ZSTENCIL) || !clear);
   {
      char *io = cmd_buffer->state.job->apr_io;
      const size_t n = strlen(io);
      snprintf(io + n, sizeof(cmd_buffer->state.job->apr_io) - n, " %s%u:%05x", clear ? "CS" : "S", buffer,
               (image->planes[image_plane].mem->bo->offset + layer_offset) >> 12);
   }
'''),
    (VX, '         cmd_buffer_render_pass_emit_load(cmd_buffer, cl, iview,\n                                          layer, RENDER_TARGET_0 + i);\n',
     '''         cmd_buffer_render_pass_emit_load(cmd_buffer, cl, iview,
                                          layer, RENDER_TARGET_0 + i);
         strncat(state->job->apr_io, " Lc", sizeof(state->job->apr_io) - strlen(state->job->apr_io) - 1);
'''),
    (VX, '         cmd_buffer_render_pass_emit_load(cmd_buffer, cl,\n                                          iview, layer, zs_buffer);\n',
     '''         cmd_buffer_render_pass_emit_load(cmd_buffer, cl,
                                          iview, layer, zs_buffer);
         strncat(state->job->apr_io, " Lz", sizeof(state->job->apr_io) - strlen(state->job->apr_io) - 1);
'''),
    (Q, '   v3dv_clif_dump(device, job, &submit);\n   int ret = v3d_ioctl(device->pdevice->render_fd,\n                       DRM_IOCTL_V3D_SUBMIT_CL, &submit);\n',
     '''   v3dv_clif_dump(device, job, &submit);
   apr_job_label("%s %ux%ux%u rt%u bpp%u tile %ux%u%s%s draws %u%s%s ez%u%s", job->apr_kind ? job->apr_kind : job->is_transfer ? "blit" : "draw",
                 job->frame_tiling.width, job->frame_tiling.height, job->frame_tiling.layers,
                 job->frame_tiling.render_target_count, 32u << job->frame_tiling.internal_bpp,
                 job->frame_tiling.tile_width, job->frame_tiling.tile_height,
                 job->frame_tiling.double_buffer ? " db" : "", job->is_subpass_continue ? " split" : "",
                 job->draw_count > 99 ? job->draw_count / 100 * 100 : job->draw_count > 9 ? job->draw_count / 10 * 10 : job->draw_count,
                 job->tmu_dirty_rcl ? " tmuw" : "", job->has_ez_draws ? " hasez" : "", job->first_ez_state, job->apr_io);
   int ret = v3d_ioctl(device->pdevice->render_fd,
                       DRM_IOCTL_V3D_SUBMIT_CL, &submit);
'''),

    # --- Fold image clears into the next render pass ----------------------
    # Minecraft clears whole images with vkCmdClear*Image and then loads them in a
    # render pass. The clear is recorded as usual. If the pass loads all of that image
    # and nothing in between could have read it, the clear job is dropped and the load
    # becomes a tile clear. Jobs run strictly in order here, so no barrier is lost.
    (CMDH, '   const char *apr_kind;\n', """   const char *apr_kind;
   struct {
      const struct v3dv_image *image;      /* set for a clear of a whole single-level image */
      VkClearValue value;
   } apr_clear;
"""),
    (V + 'v3dv_meta_clear.c', '      v3d_X((&job->device->devinfo), meta_emit_clear_image_rcl)\n', """      snprintf(job->apr_io, sizeof(job->apr_io), " aspect%x:%05x", range->aspectMask,
               (image->planes[0].mem->bo->offset + image->planes[0].mem_offset) >> 12);
      if (image->vk.image_type == VK_IMAGE_TYPE_2D && image->vk.mip_levels == 1 && image->vk.array_layers == 1 &&
          image->vk.samples == VK_SAMPLE_COUNT_1_BIT && range->aspectMask == image->vk.aspects) {
         job->apr_clear.image = image;
         job->apr_clear.value = *clear_value;
      }

      v3d_X((&job->device->devinfo), meta_emit_clear_image_rcl)
"""),
    (CB, """static void
cmd_buffer_init_render_pass_attachment_state(""", """/* The latest job clears all of this image and later jobs only copied buffers
 * or cleared other images: returns that job. */
static struct v3dv_job *
find_clear(struct v3dv_cmd_buffer *cmd_buffer, const struct v3dv_image *image)
{
   unsigned steps = 0;
   list_for_each_entry_rev(struct v3dv_job, job, &cmd_buffer->jobs, list_link) {
      if (job->type != V3DV_JOB_TYPE_GPU_CL || ++steps > 16)
         return NULL;
      if (job->apr_clear.image == image)
         return job;
      if (job->apr_clear.image && job->apr_clear.image->planes[0].mem != image->planes[0].mem)
         continue;
      if (job->apr_kind && (!strcmp(job->apr_kind, "buf>buf") || !strcmp(job->apr_kind, "fill")))
         continue;
      return NULL;
   }
   return NULL;
}

static void
destroy_pass_copy(VkDevice device, uint64_t obj, VkAllocationCallbacks *alloc)
{
   vk_free(alloc, (void *)(uintptr_t)obj);
}

static void
fold_clears(struct v3dv_cmd_buffer *cmd_buffer, const VkRect2D *area)
{
   struct v3dv_cmd_buffer_state *state = &cmd_buffer->state;
   const struct v3dv_framebuffer *fb = state->framebuffer;
   struct v3dv_render_pass *copy = NULL;

   if (cmd_buffer->vk.level != VK_COMMAND_BUFFER_LEVEL_PRIMARY || state->job || state->is_transfer ||
       state->suspending || state->resuming || state->pass->multiview_enabled || !fb || fb->layers != 1 ||
       area->offset.x || area->offset.y || area->extent.width != fb->width || area->extent.height != fb->height)
      return;

   for (uint32_t i = 0; i < state->pass->attachment_count; i++) {
      const struct v3dv_render_pass_attachment *att = &state->pass->attachments[i];
      const struct v3dv_image_view *view = state->attachments[i].image_view;
      const VkImageAspectFlags aspects = vk_format_aspects(att->desc.format);
      const bool color = aspects & VK_IMAGE_ASPECT_COLOR_BIT;
      const bool depth = aspects & VK_IMAGE_ASPECT_DEPTH_BIT, stencil = aspects & VK_IMAGE_ASPECT_STENCIL_BIT;

      if (!view || att->first_subpass != 0 || view->vk.view_format != view->vk.image->format ||
          view->vk.image->extent.width != fb->width || view->vk.image->extent.height != fb->height)
         continue;
      /* Only a store or "don't care" makes the old contents irrelevant. */
      if ((color || depth) && (att->desc.loadOp != VK_ATTACHMENT_LOAD_OP_LOAD ||
          (att->desc.storeOp != VK_ATTACHMENT_STORE_OP_STORE && att->desc.storeOp != VK_ATTACHMENT_STORE_OP_DONT_CARE)))
         continue;
      if (stencil && (att->desc.stencilLoadOp != VK_ATTACHMENT_LOAD_OP_LOAD ||
          (att->desc.stencilStoreOp != VK_ATTACHMENT_STORE_OP_STORE && att->desc.stencilStoreOp != VK_ATTACHMENT_STORE_OP_DONT_CARE)))
         continue;

      struct v3dv_job *job = find_clear(cmd_buffer, (const struct v3dv_image *)view->vk.image);
      if (!job)
         continue;

      if (!copy) {
         const size_t size = sizeof(*copy) + state->pass->attachment_count * sizeof(copy->attachments[0]);
         copy = vk_alloc(&cmd_buffer->device->vk.alloc, size, 8, VK_SYSTEM_ALLOCATION_SCOPE_COMMAND);
         if (!copy)
            return;
         *copy = *state->pass;
         copy->attachments = (struct v3dv_render_pass_attachment *)(copy + 1);
         memcpy(copy->attachments, state->pass->attachments, copy->attachment_count * sizeof(copy->attachments[0]));
         v3dv_cmd_buffer_add_private_obj(cmd_buffer, (uintptr_t)copy, destroy_pass_copy);
         state->pass = copy;
      }
      if (color || depth)
         copy->attachments[i].desc.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      if (stencil)
         copy->attachments[i].desc.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      if (color)
         cmd_buffer_state_set_attachment_clear_color(cmd_buffer, i, &job->apr_clear.value.color);
      else
         cmd_buffer_state_set_attachment_clear_depth_stencil(cmd_buffer, i, depth, stencil, &job->apr_clear.value.depthStencil);
      v3dv_job_destroy(job);      /* also takes it off the list */
   }
}

static void
cmd_buffer_init_render_pass_attachment_state("""),
    (CB, '   cmd_buffer_state_set_attachments(cmd_buffer, pRenderPassBegin);\n}\n',
     '   cmd_buffer_state_set_attachments(cmd_buffer, pRenderPassBegin);\n   fold_clears(cmd_buffer, &pRenderPassBegin->renderArea);\n}\n'),

    # --- BC4 to BC7, see apr_bc.c -----------------------------------------
    (DEV, '.textureCompressionBC = false,', '.textureCompressionBC = true,      /* BC1-BC3 in hardware, the rest in apr_bc.c */'),
    (V + 'v3dv_image.h', '   uint32_t non_disjoint_size;\n', '   uint32_t non_disjoint_size;\n\n   VkFormat apr_bc;       /* the real format if the image holds decoded blocks */\n   uint64_t apr_blocks;   /* offset of the original blocks */\n'),
    (V + 'v3dv_image.c', '   const struct v3dv_format *format =\n      v3d_X((&device->devinfo), get_format)(image->vk.format);\n   v3dv_assert(', """   if (apr_bc_storage(image->vk.format)) {
      image->apr_bc = image->vk.format;
      image->vk.format = apr_bc_storage(image->vk.format);
   }

   const struct v3dv_format *format =
      v3d_X((&device->devinfo), get_format)(image->vk.format);
   v3dv_assert("""),
    (V + 'v3dv_image.c', '   return v3dv_update_image_layout(device, image, modifier, disjoint,\n                                   explicit_mod_info);\n', """   const VkResult layout_result =
      v3dv_update_image_layout(device, image, modifier, disjoint,
                               explicit_mod_info);
   return layout_result == VK_SUCCESS && image->apr_bc ? apr_bc_add_blocks(image) : layout_result;
"""),
    (V + 'v3dv_image.c', '   V3DV_FROM_HANDLE(v3dv_image, image, pCreateInfo->image);\n   struct v3dv_image_view *iview;\n', """   V3DV_FROM_HANDLE(v3dv_image, image, pCreateInfo->image);
   struct v3dv_image_view *iview;
   VkImageViewCreateInfo decoded = *pCreateInfo;
   if (image->apr_bc && apr_bc_storage(decoded.format)) {
      decoded.format = apr_bc_storage(decoded.format);
      pCreateInfo = &decoded;
   }
"""),
    (V + 'v3dv_image.c', '#include "v3dv_image.h"\n', '#include "v3dv_image.h"\n#include "apr_bc.h"\n'),
    (FMT, '   if (!v3dv_format || !v3dv_format->plane_count)\n      return 0;\n\n   VkFormatFeatureFlags2 flags = ~0ull;\n', """   const VkFormat decoded = apr_bc_storage(vk_format);
   if (decoded) {
      if (tiling != VK_IMAGE_TILING_OPTIMAL)
         return 0;
      return image_format_features(pdevice, decoded, v3d_X((&pdevice->devinfo), get_format)(decoded), tiling) &
             (VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
              VK_FORMAT_FEATURE_2_BLIT_SRC_BIT | VK_FORMAT_FEATURE_2_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_2_TRANSFER_DST_BIT);
   }

   if (!v3dv_format || !v3dv_format->plane_count)
      return 0;

   VkFormatFeatureFlags2 flags = ~0ull;
"""),
    (FMT, '   const struct v3dv_format *v3dv_format = v3d_X((&physical_device->devinfo), get_format)(info->format);\n   VkFormatFeatureFlags2 format_feature_flags =\n',
     '   const struct v3dv_format *v3dv_format = v3d_X((&physical_device->devinfo), get_format)\n      (apr_bc_storage(info->format) ? apr_bc_storage(info->format) : info->format);\n   VkFormatFeatureFlags2 format_feature_flags =\n'),
    (FMT, Regex(r'(#include "v3dv_device.h"\n)'), r'\1#include "apr_bc.h"\n'),
    (CMDH, '   V3DV_JOB_TYPE_CPU_TIMESTAMP_QUERY,\n', '   V3DV_JOB_TYPE_CPU_TIMESTAMP_QUERY,\n   V3DV_JOB_TYPE_CPU_APR_BC,\n'),
    (CMDH, '      struct v3dv_timestamp_query_cpu_job_info      query_timestamp;\n', '      struct v3dv_timestamp_query_cpu_job_info      query_timestamp;\n      const void                                   *apr_bc;\n'),
    (Q, 'static VkResult\nqueue_handle_job(struct v3dv_queue *queue,', """/* Nothing goes to the kernel: wait for everything before this job, then copy. */
static VkResult
handle_apr_bc_cpu_job(struct v3dv_queue *queue,
                      struct v3dv_job *job,
                      struct v3dv_submit_sync_info *sync_info)
{
   struct v3dv_device *device = queue->device;
   VkResult result = vk_sync_wait_many(&device->vk, sync_info->wait_count, sync_info->waits,
                                       VK_SYNC_WAIT_COMPLETE, UINT64_MAX);
   if (result != VK_SUCCESS)
      return vk_queue_set_lost(&queue->vk, "waiting before a BC copy failed");
   for (uint32_t i = 0; i < V3DV_QUEUE_COUNT; i++) {
      /* Fails at once for a queue that has not been used yet. */
      if (drmSyncobjWait(device->pdevice->render_fd, &queue->last_job_syncs.syncs[i], 1, INT64_MAX,
                         DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL, NULL) && errno != EINVAL)
         return vk_queue_set_lost(&queue->vk, "waiting before a BC copy failed: %m");
   }
   apr_bc_run(device, job->cpu.apr_bc);
   return VK_SUCCESS;
}

static VkResult
queue_handle_job(struct v3dv_queue *queue,"""),
    (Q, '   default:\n      UNREACHABLE("Unhandled job type");\n', '   case V3DV_JOB_TYPE_CPU_APR_BC:\n      return handle_apr_bc_cpu_job(queue, job, sync_info);\n   default:\n      UNREACHABLE("Unhandled job type");\n'),
    (Q, Regex(r'(#include "v3dv_device.h"\n)'), r'\1#include "apr_bc.h"\n'),
    (V + 'v3dv_meta_copy.c', '   assert(image->vk.samples == VK_SAMPLE_COUNT_1_BIT);\n\n   cmd_buffer->state.is_transfer = true;\n\n   for (uint32_t i = 0; i < info->regionCount; i++) {\n      const VkBufferImageCopy2 *region',
     '   assert(image->vk.samples == VK_SAMPLE_COUNT_1_BIT);\n\n   if (image->apr_bc) {\n      apr_bc_copy_buffer(cmd_buffer, buffer, image, info->regionCount, info->pRegions, false);\n      return;\n   }\n\n   cmd_buffer->state.is_transfer = true;\n\n   for (uint32_t i = 0; i < info->regionCount; i++) {\n      const VkBufferImageCopy2 *region'),
    (V + 'v3dv_meta_copy.c', '   cmd_buffer->state.is_transfer = true;\n\n   uint32_t r = 0;\n   while (r < info->regionCount) {\n',
     '   if (image->apr_bc) {\n      apr_bc_copy_buffer(cmd_buffer, buffer, image, info->regionCount, info->pRegions, true);\n      return;\n   }\n\n   cmd_buffer->state.is_transfer = true;\n\n   uint32_t r = 0;\n   while (r < info->regionCount) {\n'),
    (V + 'v3dv_meta_copy.c', '   assert(src->vk.samples == dst->vk.samples);\n\n   cmd_buffer->state.is_transfer = true;\n\n   for (uint32_t i = 0; i < info->regionCount; i++) {\n      const VkImageCopy2 *region = &info->pRegions[i];\n      if (copy_image_tfu(',
     '   assert(src->vk.samples == dst->vk.samples);\n\n   if (src->apr_bc || dst->apr_bc) {\n      apr_bc_copy_image(cmd_buffer, dst, src, info->regionCount, info->pRegions);\n      return;\n   }\n\n   cmd_buffer->state.is_transfer = true;\n\n   for (uint32_t i = 0; i < info->regionCount; i++) {\n      const VkImageCopy2 *region = &info->pRegions[i];\n      if (copy_image_tfu('),
    (V + 'v3dv_meta_copy.c', Regex(r'(#include "v3dv_cmd_buffer.h"\n)'), r'\1#include "apr_bc.h"\n'),

    # Upstream rounds the size of a block-compressed copy up to a power of two and so
    # overwrites neighbouring blocks: 6 rows became 8 (`vk_minecraft bc`, BC1 to BC3).
    (V + 'v3dv_meta_copy.c', '      region_width = util_next_power_of_two(region_width);\n', '      region_width = DIV_ROUND_UP(region->extent.width, src_block_w);\n'),
    (V + 'v3dv_meta_copy.c', '      region_height = util_next_power_of_two(region_height);\n', '      region_height = DIV_ROUND_UP(region->extent.height, src_block_h);\n'),

    # Shows what a program asked for in vain.
    (FMT, 'unsupported:\n   *pImageFormatProperties = (VkImageFormatProperties) {\n', """unsupported:
   if (getenv("APR_DEBUG"))
      fprintf(stderr, "apr: unsupported image: format %d type %d tiling %d usage %x flags %x, features %llx\\n", info->format,
              info->type, tiling, info->usage, info->flags, (unsigned long long)format_feature_flags);
   *pImageFormatProperties = (VkImageFormatProperties) {
"""),

    # --- D32_SFLOAT_S8_UINT, see apr_ds.c ---------------------------------
    # Blender's Vulkan backend needs it. Depth is planes[0], stencil planes[1], while
    # plane_count stays 1 because plane_count > 1 means YCbCr everywhere else.
    (V + 'v3dvx_formats.c', '   FORMAT(D24_UNORM_S8_UINT,       D24S8,        DEPTH24_X8,    SWIZ_X001, 32, false),\n',
     '   FORMAT(D24_UNORM_S8_UINT,       D24S8,        DEPTH24_X8,    SWIZ_X001, 32, false),\n'
     '   FORMAT(D32_SFLOAT_S8_UINT,      D32F,         DEPTH_COMP32F, SWIZ_X001, 32, false),   /* depth plane */\n'),
    (V + 'v3dvx_formats.c', '   case VK_FORMAT_D32_SFLOAT:\n      return V3D_INTERNAL_TYPE_DEPTH_32F;\n',
     '   case VK_FORMAT_D32_SFLOAT:\n   case VK_FORMAT_D32_SFLOAT_S8_UINT:\n      return V3D_INTERNAL_TYPE_DEPTH_32F;\n'),
    (FMT, '   if (!v3dv_format || !v3dv_format->plane_count)\n      return 0;\n\n   VkFormatFeatureFlags2 flags = ~0ull;\n',
     '   if (!v3dv_format || !v3dv_format->plane_count)\n      return 0;\n\n   if (vk_format == VK_FORMAT_D32_SFLOAT_S8_UINT && tiling != VK_IMAGE_TILING_OPTIMAL)\n      return 0;\n\n   VkFormatFeatureFlags2 flags = ~0ull;\n'),
    # 1D images are always linear.
    (FMT, '   if (info->flags & VK_IMAGE_CREATE_BLOCK_TEXEL_VIEW_COMPATIBLE_BIT)\n      goto unsupported;\n',
     '   if (info->flags & VK_IMAGE_CREATE_BLOCK_TEXEL_VIEW_COMPATIBLE_BIT)\n      goto unsupported;\n\n   if (info->format == VK_FORMAT_D32_SFLOAT_S8_UINT && info->type != VK_IMAGE_TYPE_2D)\n      goto unsupported;\n'),
    (V + 'v3dv_image.c', 'VkResult\nv3dv_image_init(struct v3dv_device *device,', """/* Lays out the stencil surface behind the depth surface. */
static void
add_stencil_plane(struct v3dv_device *device, struct v3dv_image *image)
{
   image->planes[1].cpp = 1;
   image->planes[1].vk_format = VK_FORMAT_R8_UINT;
   image->planes[1].width = image->vk.extent.width;
   image->planes[1].height = image->vk.extent.height;
   v3d_setup_plane_slices(device, image, 1, 0, NULL);
   const uint32_t base = align(image->non_disjoint_size, image->planes[1].alignment);
   for (uint32_t i = 0; i < image->vk.mip_levels; i++)
      image->planes[1].slices[i].offset += base;
   image->non_disjoint_size = base + align64(image->planes[1].size, 64);
}

VkResult
v3dv_image_init(struct v3dv_device *device,"""),
    (V + 'v3dv_image.c', '   /* Our meta paths can create image views with compatible formats for any\n', """   if (apr_is_d32s8(image)) {
      image->planes[0].cpp = 4;
      image->planes[0].vk_format = VK_FORMAT_D32_SFLOAT;
   }

   /* Our meta paths can create image views with compatible formats for any
"""),
    (V + 'v3dv_image.c', '   return layout_result == VK_SUCCESS && image->apr_bc ?', '   if (layout_result == VK_SUCCESS && apr_is_d32s8(image))\n      add_stencil_plane(device, image);\n   return layout_result == VK_SUCCESS && image->apr_bc ?'),
    (V + 'v3dv_image.c', """   if (image->vk.format == VK_FORMAT_D24_UNORM_S8_UINT &&
       range->aspectMask == VK_IMAGE_ASPECT_STENCIL_BIT) {
      format = VK_FORMAT_R8G8B8A8_UINT;
""", """   if ((image->vk.format == VK_FORMAT_D24_UNORM_S8_UINT || apr_is_d32s8(image)) &&
       range->aspectMask == VK_IMAGE_ASPECT_STENCIL_BIT) {
      format = VK_FORMAT_R8G8B8A8_UINT;
      if (apr_is_d32s8(image)) {
         format = VK_FORMAT_R8_UINT;
         iview->planes[0].image_plane = 1;
      }
"""),
    (V + 'v3dv_image.c', '#include "apr_bc.h"\n', '#include "apr_bc.h"\n#include "apr_ds.h"\n'),
    (DEV, """         image->planes[plane].mem = mem;
         image->planes[plane].mem_offset = offset;
      }
""", """         image->planes[plane].mem = mem;
         image->planes[plane].mem_offset = offset;
      }
      if (image->vk.format == VK_FORMAT_D32_SFLOAT_S8_UINT) {
         image->planes[1].mem = mem;
         image->planes[1].mem_offset = offset;
      }
"""),
    (VX, """   uint8_t image_plane = v3dv_plane_from_aspect(iview->vk.aspects);
   const struct v3d_resource_slice *slice =
      &image->planes[image_plane].slices[iview->vk.base_mip_level];

""", """   const bool d32s8 = image->vk.format == VK_FORMAT_D32_SFLOAT_S8_UINT;
   if (d32s8 && buffer == ZSTENCIL) {
      cmd_buffer_render_pass_emit_load(cmd_buffer, cl, iview, layer, Z);
      cmd_buffer_render_pass_emit_load(cmd_buffer, cl, iview, layer, STENCIL);
      return;
   }

   uint8_t image_plane = d32s8 ? buffer == STENCIL : v3dv_plane_from_aspect(iview->vk.aspects);
   const struct v3d_resource_slice *slice =
      &image->planes[image_plane].slices[iview->vk.base_mip_level];

"""),
    (VX, """   uint8_t image_plane = v3dv_plane_from_aspect(iview->vk.aspects);
   const struct v3d_resource_slice *slice =
      &image->planes[image_plane].slices[iview->vk.base_mip_level];
   uint32_t layer_offset""", """   const bool d32s8 = image->vk.format == VK_FORMAT_D32_SFLOAT_S8_UINT;
   if (d32s8 && buffer == ZSTENCIL) {
      cmd_buffer_render_pass_emit_store(cmd_buffer, cl, attachment_idx, layer, Z, clear, is_multisample_resolve);
      cmd_buffer_render_pass_emit_store(cmd_buffer, cl, attachment_idx, layer, STENCIL, clear, is_multisample_resolve);
      return;
   }

   uint8_t image_plane = d32s8 ? buffer == STENCIL : v3dv_plane_from_aspect(iview->vk.aspects);
   const struct v3d_resource_slice *slice =
      &image->planes[image_plane].slices[iview->vk.base_mip_level];
   uint32_t layer_offset"""),
    # The view may select one aspect only, which an attachment must ignore.
    (VX, '      load.input_image_format = iview->format->planes[0].rt_type;\n',
     '      load.input_image_format = !d32s8 ? iview->format->planes[0].rt_type :\n         buffer == STENCIL ? V3D_OUTPUT_IMAGE_FORMAT_S8 : V3D_OUTPUT_IMAGE_FORMAT_D32F;\n'),
    (VX, '      store.output_image_format = iview->format->planes[0].rt_type;\n',
     '      store.output_image_format = !d32s8 ? iview->format->planes[0].rt_type :\n         buffer == STENCIL ? V3D_OUTPUT_IMAGE_FORMAT_S8 : V3D_OUTPUT_IMAGE_FORMAT_D32F;\n'),
    (V + 'v3dv_meta_copy.c', '   if (image->apr_bc) {\n      apr_bc_copy_buffer(cmd_buffer, buffer, image, info->regionCount, info->pRegions, false);\n',
     '   if (apr_ds_copy_to_buffer(commandBuffer, info))\n      return;\n\n   if (image->apr_bc) {\n      apr_bc_copy_buffer(cmd_buffer, buffer, image, info->regionCount, info->pRegions, false);\n'),
    (V + 'v3dv_meta_copy.c', '   if (image->apr_bc) {\n      apr_bc_copy_buffer(cmd_buffer, buffer, image, info->regionCount, info->pRegions, true);\n',
     '   if (apr_ds_copy_from_buffer(commandBuffer, info))\n      return;\n\n   if (image->apr_bc) {\n      apr_bc_copy_buffer(cmd_buffer, buffer, image, info->regionCount, info->pRegions, true);\n'),
    (V + 'v3dv_meta_copy.c', '   if (src->apr_bc || dst->apr_bc) {\n', '   if (apr_ds_copy_image(commandBuffer, info))\n      return;\n\n   if (src->apr_bc || dst->apr_bc) {\n'),
    (V + 'v3dv_meta_copy.c', "   /* We don't export VK_FORMAT_FEATURE_BLIT_DST_BIT on compressed formats */\n",
     "   if (apr_ds_blit(commandBuffer, pBlitImageInfo))\n      return;\n\n   /* We don't export VK_FORMAT_FEATURE_BLIT_DST_BIT on compressed formats */\n"),
    (V + 'v3dv_meta_copy.c', '   bool save_is_transfer = cmd_buffer->state.is_transfer;\n',
     '   if (apr_ds_resolve(cmd_buffer, dst, src, region))\n      return;\n\n   bool save_is_transfer = cmd_buffer->state.is_transfer;\n'),
    (V + 'v3dv_meta_copy.c', '#include "apr_bc.h"\n', '#include "apr_bc.h"\n#include "apr_ds.h"\n'),
    (V + 'v3dv_meta_clear.c', '   const VkClearValue clear_value = {\n      .depthStencil = *pDepthStencil,\n',
     '   if (apr_ds_clear(commandBuffer, _image, imageLayout, pDepthStencil, rangeCount, pRanges))\n      return;\n\n   const VkClearValue clear_value = {\n      .depthStencil = *pDepthStencil,\n'),
    (V + 'v3dv_meta_clear.c', Regex(r'\A([\s\S]*?\n)(#include )'), r'\1#include "apr_ds.h"\n\2'),

    # Blender splits an offset into its text texture with "& (width - 1)" and ">> log2(width)",
    # where width is the larger of the 1D and 2D limits. That only works for powers of two and the hardware limit is
    # 7680, so wrong letters appear. Report a smaller limit, which is always allowed.
    (DEV, '   const uint32_t max_image_2d_dim = webgpu ? 8192u : max_fb_size;\n', """   const char *app = device->vk.instance->app_info.app_name;
   const bool blender = app && !strcmp(app, "Blender");
   const uint32_t max_image_2d_dim = webgpu ? 8192u : blender ? 4096u : max_fb_size;
"""),
    (DEV, '.maxImageDimension1D = max_image_dim,', '.maxImageDimension1D = blender ? 4096u : max_image_dim,'),

    # --- Keep four threads -----------------------------------------------
    # Mesa goes to two threads as soon as pipelined texture lookups need too many
    # registers. Try four threads without pipelining first: a shader with a big
    # branch that rarely runs (Minecraft's RGSS filter) otherwise pays everywhere.
    (COMP + 'vir.c', '        /*2*/ { "lower thread count", ', '        /*2*/ { "disable TMU pipelining (4t)",   4, 4, true,  true,  true,  true,  true,  true,   0 },\n        /*3*/ { "lower thread count", '),
    (COMP + 'vir.c', '        /*3*/ { "disable 2t pressure opts"', '        /*4*/ { "disable 2t pressure opts"'),
    (COMP + 'vir.c', '        /*4*/ { "disable TMU pipelining (2t)"', '        /*5*/ { "disable TMU pipelining (2t)"'),
    (COMP + 'vir.c', '        /*5*/ { "fallback scheduler"', '        /*6*/ { "fallback scheduler"'),
    (COMP + 'vir.c', '   case 3:\n          assert(c->threads < 4);', '   case 4:\n          assert(c->threads < 4);'),
    (COMP + 'vir.c', '   case 4:\n           return !c->pipelined_any_tmu;', '   case 5:\n           return !c->pipelined_any_tmu;'),

    # --- Early depth test for shaders with discard ------------------------
    # Mesa turns the early test off because a discarded pixel must not update
    # depth early. The record also says that the shader writes depth itself, and
    # then V3D 7.1.10 only tests early: see `vk_minecraft cutout`. Hidden grass and
    # leaves become 25 times cheaper. Only the 7.1.10 record is changed.
    (COMP + 'nir_to_vir.c', """                        !c->s->info.fs.uses_discard ||
                        c->fs_key->can_earlyz_with_discard;
""", """                        !c->s->info.fs.uses_discard ||
                        c->fs_key->can_earlyz_with_discard;
                c->apr_ez_discard = !c->s->info.fs.early_fragment_tests;
"""),
    (COMP + 'v3d_compiler.h', '        bool writes_z_from_fep;\n        bool disable_ez;\n', '        bool writes_z_from_fep;\n        bool disable_ez;\n        bool apr_ez_discard;     /* disable_ez only because of discard */\n'),
    (COMP + 'v3d_compiler.h', '        bool tmu_dirty_rcl;\n        bool has_global_address;\n', '        bool tmu_dirty_rcl;\n        bool apr_ez_discard;\n        bool has_global_address;\n'),
    (COMP + 'vir.c', '        prog_data->disable_ez = !c->s->info.fs.early_fragment_tests;\n', '        prog_data->disable_ez = !c->s->info.fs.early_fragment_tests;\n        prog_data->apr_ez_discard = c->apr_ez_discard;\n'),
    (V + 'v3dvx_pipeline.c', '         shader.fragment_shader_does_z_writes = prog_data_fs->writes_z;\n         shader.turn_off_early_z_test = prog_data_fs->disable_ez;\n',
     '         shader.fragment_shader_does_z_writes = prog_data_fs->writes_z;\n         shader.turn_off_early_z_test = prog_data_fs->disable_ez && !prog_data_fs->apr_ez_discard;\n'),

    # --- Arrays of descriptors with a dynamic index -----------------------
    (V + 'v3dv_pipeline.c', '/* This flips gl_PointCoord.y to match Vulkan requirements */\n', """static unsigned
apr_array_size(const void *data, unsigned set, unsigned binding)
{
   const struct v3dv_pipeline_layout *layout = data;
   return layout->set[set].layout->binding[binding].array_size;
}

/* This flips gl_PointCoord.y to match Vulkan requirements */
"""),
    (V + 'v3dv_pipeline.c', '   NIR_PASS(_, p_stage->nir, nir_vk_lower_ycbcr_tex,\n', """   /* Before the YCbCr pass, which expects constant indices. */
   const struct apr_descriptor_arrays arrays = { apr_array_size, layout };
   NIR_PASS(_, p_stage->nir, apr_nir_lower_descriptor_arrays, &arrays);

   NIR_PASS(_, p_stage->nir, nir_vk_lower_ycbcr_tex,
"""),
    (V + 'v3dv_pipeline.c', '#include "v3dv_device.h"\n', '#include "v3dv_device.h"\n#include "apr_nir.h"\n'),
] + [(V + 'v3dv_device.c', '      .%s = webgpu,\n' % f, '      .%s = true,   /* apr_nir.c */\n' % f) for f in (
    'shaderUniformBufferArrayDynamicIndexing', 'shaderSampledImageArrayDynamicIndexing',
    'shaderStorageBufferArrayDynamicIndexing', 'shaderStorageImageArrayDynamicIndexing')] + [
    # --- Render straight into the presentation buffer --------------------
    # wsi_apr_win32.c asks for linear images when the swapchain is only drawn or
    # copied to, which saves a full-screen copy per frame.
    ('vulkan/wsi/wsi_common.c', '   if (wsi->wants_linear)\n      return false;\n', '   extern __thread bool apr_linear_swapchain;\n   if (wsi->wants_linear || apr_linear_swapchain)\n      return false;\n'),
    ('vulkan/wsi/wsi_common.c', '''   const VkMemoryDedicatedAllocateInfo memory_dedicated_info = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
      .image = image->image,
''', '''   /* Marks the memory as CPU-cached, see v3dv_AllocateMemory. */
   const struct wsi_memory_allocate_info memory_wsi_info = {
      .sType = VK_STRUCTURE_TYPE_WSI_MEMORY_ALLOCATE_INFO_MESA,
   };
   const VkMemoryDedicatedAllocateInfo memory_dedicated_info = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
      .pNext = &memory_wsi_info,
      .image = image->image,
'''),

    # The presentation thread in wsi_apr_win32.c waits for the GPU instead, so the
    # application can prepare its next frame meanwhile.
    ('vulkan/wsi/wsi_common.c', '''      if (wsi->sw) {
         wsi->WaitForFences(vk_device_to_handle(dev),
                            1, &swapchain->fences[image_index], true, ~0ull);
      }

''', ''),
    # --- Blending on 32-bit float targets --------------------------------
    # The blend unit cannot do it, so use Mesa's own shader path, which reads the
    # tile buffer on the GPU. Minecraft's transparency needs MAX on RGBA32F.
    (V + 'v3dvx_formats.c', '      return bpp == V3D_INTERNAL_BPP_32 || bpp == V3D_INTERNAL_BPP_64;\n   default:\n',
     '      return bpp == V3D_INTERNAL_BPP_32 || bpp == V3D_INTERNAL_BPP_64;\n   case V3D_INTERNAL_TYPE_32F:\n      return true;   /* lowered in NIR, see pack_blend() */\n   default:\n'),
    (V + 'v3dvx_pipeline.c', '      uint8_t rt_mask = 1 << i;\n', '''      uint32_t rt_type, rt_bpp;
      v3dX(get_internal_type_bpp_for_output_format)(format->planes[0].rt_type, &rt_type, &rt_bpp);
      if (rt_type == V3D_INTERNAL_TYPE_32F)
         needs_software_blend = true;

      uint8_t rt_mask = 1 << i;
'''),

    # --- Device ----------------------------------------------------------
    (DEV, '#include "util/build_id.h"\n', '#include "apr_build_id.h"\n#include "common/v3d_debug.h"\n'),
    # vc7km cannot express UIF-source TFU jobs: its pitch check assumes raster.
    (DEV, '''   return v3d_has_feature(device, DRM_V3D_PARAM_SUPPORTS_TFU) &&
          v3d_has_feature(device, DRM_V3D_PARAM_SUPPORTS_CSD) &&''',
          '''   if (!v3d_has_feature(device, DRM_V3D_PARAM_SUPPORTS_TFU))
      v3d_mesa_debug |= V3D_DEBUG_DISABLE_TFU;
   return v3d_has_feature(device, DRM_V3D_PARAM_SUPPORTS_CSD) &&'''),
    (DEV, '''   const struct build_id_note *note =
      build_id_find_nhdr_for_addr(init_uuids);
   if (!note) {
      return vk_errorf(device->vk.instance,
                       VK_ERROR_INITIALIZATION_FAILED,
                       "Failed to find build-id");
   }

   unsigned build_id_len = build_id_length(note);
   if (build_id_len < BUILD_ID_EXPECTED_HASH_LENGTH) {
      return vk_errorf(device->vk.instance,
                       VK_ERROR_INITIALIZATION_FAILED,
                       "build-id too short.  It needs to be a SHA");
   }

   copy_build_id_to_sha1(device->driver_build_sha1, note);
''', '''   const unsigned build_id_len = sizeof(apr_build_id);
   memcpy(device->driver_build_sha1, apr_build_id, build_id_len);
'''),
    (DEV, 'build_id_data(note), build_id_len)', 'apr_build_id, build_id_len)'),
    (DEV, 'memcpy(device->driver_uuid, build_id_data(note), VK_UUID_SIZE);',
          'memcpy(device->driver_uuid, apr_build_id, VK_UUID_SIZE);'),
    # DeviceWaitIdle still submits and locks utrace.process_mutex, which the first
    # call destroys. Harmless with pthreads, an access violation on Windows.
    (DEV, '''   v3dv_utrace_context_fini(device);
   device->vk.dispatch_table.DeviceWaitIdle(_device);
''', '''   device->vk.dispatch_table.DeviceWaitIdle(_device);
   v3dv_utrace_context_fini(device);
'''),
    # vc7km gives a process 0x10000..0x7e000000; keep some of it for the driver.
    (DEV, 'const uint64_t MAX_HEAP_SIZE = 4ull * 1024ull * 1024ull * 1024ull;',
          'const uint64_t MAX_HEAP_SIZE = 1792ull * 1024ull * 1024ull;'),
    # This port has not passed the Vulkan CTS, so it must not claim it.
    (DEV, '''         .major = 1,
         .minor = 4,
         .subminor = 6,
         .patch = 2,
''', '''         .major = 0,
         .minor = 0,
         .subminor = 0,
         .patch = 0,
'''),
    (DEV, '"Mesa " PACKAGE_VERSION MESA_GIT_SHA1);',
          '"Mesa " PACKAGE_VERSION MESA_GIT_SHA1 " APR D3DKMT port, not conformant");'),
] + [(DEV, f'.{n}= true,', f'.{n}= false,') for n in (
    # No POSIX descriptors or DRM nodes exist on Windows.
    'KHR_external_fence_fd                ', 'KHR_external_memory_fd               ',
    'KHR_external_semaphore_fd            ', 'EXT_external_memory_dma_buf          ',
    'EXT_image_drm_format_modifier        ', 'EXT_physical_device_drm              ',
    'EXT_queue_family_foreign             ')] + [
    # No separate display device: window buffers are ordinary V3D memory.
    (DEV, 'result = device_alloc_for_wsi(device, pAllocator, mem, alloc_size);', '''/* Only the presentation buffer carries wsi_info. */
      mem->bo = v3dv_bo_alloc(device, alloc_size, "apr_wsi", false, VK_OBJECT_TYPE_DEVICE_MEMORY,
                              vk_object_to_u64_handle(&mem->vk.base));
      result = mem->bo ? VK_SUCCESS : VK_ERROR_OUT_OF_DEVICE_MEMORY;'''),
    # Flag 1 asks apr_drm.c for CPU-cached memory.
    (V + 'v3dv_bo.c', '      .size = size\n   };', '      .size = size,\n      .flags = strcmp(name, "apr_wsi") == 0,\n   };'),
    # vk_image has this member only on Linux and BSD.
    (V + 'v3dv_image.c', '   image->vk.drm_format_mod = modifier;\n', ''),
    (FMT, '''         if (external_props)
            external_props->externalMemoryProperties = prime_fd_props;
''', '''         result = VK_ERROR_FORMAT_NOT_SUPPORTED;
'''),
    (FMT, '      pExternalBufferProperties->externalMemoryProperties = prime_fd_props;\n      return;\n',
          '''      pExternalBufferProperties->externalMemoryProperties = (VkExternalMemoryProperties) {
         .compatibleHandleTypes = pExternalBufferInfo->handleType,
      };
      return;
'''),
] + [(V + 'v3dvx_meta_common.c', *kind_patch(n, k)) for n, k in KINDS] + ([
    (DEV, '   .KHR_get_surface_capabilities2       = true,\n',
          '   .KHR_get_surface_capabilities2       = true,\n   .KHR_win32_surface                   = true,\n'),
    # "sw" only selects CPU-side presentation (see wsi_apr_win32.c); rendering stays on V3D.
    (V + 'v3dv_wsi.c', '(struct wsi_device_options){.sw_device = false}', '(struct wsi_device_options){.sw_device = true}'),
    (V + 'v3dv_wsi.c', 'wsi_device.supports_modifiers = true;', 'wsi_device.supports_modifiers = false;'),
] if WIN32_WSI else [])


def apply(src, overlay, write):
    todo = {}
    for d in (V, COMP):
        for f in (src / d).iterdir():
            if f.suffix in ('.c', '.h'):
                todo[d + f.name] = f.read_text(encoding='utf-8')
    for rel, old, new in P:
        if rel not in todo:
            todo[rel] = (src / rel).read_text(encoding='utf-8')
        n = len(re.findall(old, todo[rel])) if isinstance(old, Regex) else todo[rel].count(old)
        if n != 1:
            sys.exit(f'patch does not apply ({n} matches) to {rel}:\n{old}')
        todo[rel] = re.sub(old, new, todo[rel]) if isinstance(old, Regex) else todo[rel].replace(old, new)
    for rel, text in todo.items():
        write(overlay / rel, text)