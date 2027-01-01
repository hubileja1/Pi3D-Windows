/* SPDX-License-Identifier: MIT */
#ifndef APR_BC_H
#define APR_BC_H
#include <stdbool.h>
#include <vulkan/vulkan_core.h>
struct v3dv_buffer;
struct v3dv_cmd_buffer;
struct v3dv_device;
struct v3dv_image;
/* The format an emulated block format is stored in, or VK_FORMAT_UNDEFINED. */
VkFormat apr_bc_storage(VkFormat f);
/* Appends room for the original blocks to the image. */
VkResult apr_bc_add_blocks(struct v3dv_image *image);
/* Queue side of the recorded copies. */
void apr_bc_run(struct v3dv_device *device, const void *batch);
void apr_bc_copy_buffer(struct v3dv_cmd_buffer *cmd, struct v3dv_buffer *buffer, struct v3dv_image *image,
                        uint32_t count, const VkBufferImageCopy2 *regions, bool to_image);
void apr_bc_copy_image(struct v3dv_cmd_buffer *cmd, struct v3dv_image *dst, struct v3dv_image *src,
                       uint32_t count, const VkImageCopy2 *regions);
#endif
