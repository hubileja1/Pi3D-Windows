/* SPDX-License-Identifier: MIT */
#ifndef APR_DS_H
#define APR_DS_H
#include <stdbool.h>
#include <vulkan/vulkan_core.h>
struct v3dv_cmd_buffer;
struct v3dv_image;
/* VK_FORMAT_D32_SFLOAT_S8_UINT: depth in planes[0], stencil in planes[1].
 * The commands below split their work by aspect. They return false, having done
 * nothing, if no image has that format. */
bool apr_is_d32s8(const struct v3dv_image *image);
bool apr_ds_copy_from_buffer(VkCommandBuffer cmd, const VkCopyBufferToImageInfo2 *info);
bool apr_ds_copy_to_buffer(VkCommandBuffer cmd, const VkCopyImageToBufferInfo2 *info);
bool apr_ds_copy_image(VkCommandBuffer cmd, const VkCopyImageInfo2 *info);
bool apr_ds_blit(VkCommandBuffer cmd, const VkBlitImageInfo2 *info);
bool apr_ds_clear(VkCommandBuffer cmd, VkImage image, VkImageLayout layout, const VkClearDepthStencilValue *value,
                  uint32_t count, const VkImageSubresourceRange *ranges);
bool apr_ds_resolve(struct v3dv_cmd_buffer *cmd, struct v3dv_image *dst, struct v3dv_image *src, const VkImageResolve2 *region);
#endif
