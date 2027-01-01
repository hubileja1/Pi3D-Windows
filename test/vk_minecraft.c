/* What Minecraft Java 26.4.1 asks of a Vulkan driver, checked on real hardware.
 * The list comes from the game's own renderer (com.mojang.renderpearl.backend.vulkan):
 * required extensions and features, formats, and the commands it records.
 *   vk_minecraft --apr-manifest FILE [caps|params|texel|mip|transfer|oit|cutout|clears|bc|ds|rows|vertex|sync|threads|resize ...]
 * SPDX-License-Identifier: MIT */
#define EXTRA_FUNCS(X) X(EnumerateDeviceExtensionProperties) X(GetPhysicalDeviceFeatures2) X(GetPhysicalDeviceFormatProperties) \
 X(GetPhysicalDeviceQueueFamilyProperties) X(CreateBufferView) X(DestroyBufferView) X(CreateRenderPass2) X(DestroyRenderPass) \
 X(CreateFramebuffer) X(DestroyFramebuffer) X(CmdBeginRenderPass2) X(CmdNextSubpass2) X(CmdEndRenderPass2) X(CmdDraw) \
 X(CmdDrawIndirect) X(CmdDrawIndexedIndirect) X(CmdDrawMultiIndexedEXT) X(CmdDrawMultiEXT) X(CmdClearColorImage) \
 X(CmdClearDepthStencilImage) X(CmdBlitImage) X(CmdCopyImage) X(CmdCopyBuffer) X(CreateQueryPool) X(DestroyQueryPool) \
 X(ResetQueryPool) X(GetQueryPoolResults) X(CmdWriteTimestamp2KHR) X(QueueSubmit2KHR) X(WaitSemaphores) X(SignalSemaphore) \
 X(GetSemaphoreCounterValue) X(CmdPipelineBarrier2KHR)
#include "vk_common.h"
#include <math.h>
#include "mc_spv.h"

#define COLOR VK_IMAGE_ASPECT_COLOR_BIT
#define DEPTH VK_IMAGE_ASPECT_DEPTH_BIT
#define SRC VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
#define DST VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL
#define READ VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
#define N_OF(a) (sizeof(a) / sizeof((a)[0]))

static int result(const char *name, unsigned bad)
{
    printf("%s %s", bad ? "FAIL" : "PASS", name);
    if (bad) printf(" (%u wrong)", bad);
    putchar('\n');
    return bad != 0;
}

/* ---- requirements ---- */
static VkPhysicalDeviceSynchronization2Features f_sync = { S(PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES) };
static VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT f_div = { S(PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT), .pNext = &f_sync };
static VkPhysicalDeviceVulkan12Features f_12 = { S(PHYSICAL_DEVICE_VULKAN_1_2_FEATURES), .pNext = &f_div };
static VkPhysicalDeviceVulkan11Features f_11 = { S(PHYSICAL_DEVICE_VULKAN_1_1_FEATURES), .pNext = &f_12 };
static VkPhysicalDeviceMultiDrawFeaturesEXT f_multi = { S(PHYSICAL_DEVICE_MULTI_DRAW_FEATURES_EXT), .pNext = &f_11 };
static VkPhysicalDeviceFeatures2 f_10 = { S(PHYSICAL_DEVICE_FEATURES_2), .pNext = &f_multi };
static const char *exts[] = { "VK_KHR_swapchain", "VK_KHR_synchronization2", "VK_EXT_vertex_attribute_divisor", "VK_EXT_multi_draw" };

static int t_caps(void)
{
    unsigned bad = 0;
    static VkExtensionProperties e[512];
    uint32_t n = 512;
    CK(vkEnumerateDeviceExtensionProperties(gpu, NULL, &n, e));
    for (unsigned i = 0; i < N_OF(exts); i++) {
        int have = 0;
        for (uint32_t k = 0; k < n; k++) have |= !strcmp(e[k].extensionName, exts[i]);
        printf("     %-36s %s%s\n", exts[i], have ? "yes" : "NO", i == 3 ? " (optional)" : "");
        bad += !have && i < 3;
    }
#define FEAT(s, m) printf("     %-36s %s\n", #m, s.m ? "yes" : "NO"); bad += !s.m;
    FEAT(f_10.features, multiDrawIndirect) FEAT(f_10.features, drawIndirectFirstInstance) FEAT(f_10.features, samplerAnisotropy)
    FEAT(f_11, shaderDrawParameters) FEAT(f_12, timelineSemaphore) FEAT(f_12, hostQueryReset)
    FEAT(f_sync, synchronization2) FEAT(f_div, vertexAttributeInstanceRateDivisor)
    VkQueueFamilyProperties q[4];
    n = 4;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, q);
    bad += !n || (q[0].queueFlags & 3) != 3;
    enum { T = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT,
           R = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT, B = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT,
           L = VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT,
           D = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT, V = VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT, U = VK_FORMAT_FEATURE_UNIFORM_TEXEL_BUFFER_BIT };
    static const struct { const char *name; VkFormat f; uint32_t image, buffer; } fmt[] = {
        { "RGBA8_UNORM", VK_FORMAT_R8G8B8A8_UNORM, T | R | B | L, V }, { "D32_FLOAT", VK_FORMAT_D32_SFLOAT, T | D, 0 },
        { "R32_FLOAT", VK_FORMAT_R32_SFLOAT, T | R, V }, { "RGBA16_FLOAT", VK_FORMAT_R16G16B16A16_SFLOAT, T | R | B, 0 },
        { "RGBA32_FLOAT target + blend", VK_FORMAT_R32G32B32A32_SFLOAT, T | R | B, V }, { "RGBA32_UINT texels", VK_FORMAT_R32G32B32A32_UINT, 0, U },
        { "R8_SINT texels", VK_FORMAT_R8_SINT, 0, U }, { "RG16_SINT", VK_FORMAT_R16G16_SINT, 0, V }, { "RG32_FLOAT", VK_FORMAT_R32G32_SFLOAT, 0, V },
        { "RG32_SINT", VK_FORMAT_R32G32_SINT, 0, V }, { "RGB32_FLOAT", VK_FORMAT_R32G32B32_SFLOAT, 0, V },
        { "RGB32_SINT", VK_FORMAT_R32G32B32_SINT, 0, V }, { "RGBA8_SNORM", VK_FORMAT_R8G8B8A8_SNORM, 0, V } };
    for (unsigned i = 0; i < N_OF(fmt); i++) {
        VkFormatProperties p;
        vkGetPhysicalDeviceFormatProperties(gpu, fmt[i].f, &p);
        const uint32_t m = (fmt[i].image & ~p.optimalTilingFeatures) | (fmt[i].buffer & ~p.bufferFeatures);
        if (m) printf("     %-36s missing feature bits %x\n", fmt[i].name, m);
        bad += m != 0;
    }
    VkPhysicalDeviceProperties2 pr = { S(PHYSICAL_DEVICE_PROPERTIES_2) };
    vkGetPhysicalDeviceProperties2(gpu, &pr);
    const VkPhysicalDeviceLimits *l = &pr.properties.limits;
    printf("     limits: image %u, texel buffer %u, indirect draws %u, anisotropy %.0f, timestamp %.3f ns\n", l->maxImageDimension2D,
           l->maxTexelBufferElements, l->maxDrawIndirectCount, l->maxSamplerAnisotropy, l->timestampPeriod);
    return result("caps: every extension, feature and format the game requires", bad);
}

/* ---- helpers ---- */
static VkDescriptorSetLayout sl;
static VkPipelineLayout pl;
static VkDescriptorPool dp;

static void layouts_init(void)
{
    const VkShaderStageFlags fs = VK_SHADER_STAGE_FRAGMENT_BIT;
    const VkDescriptorSetLayoutBinding b[6] = { { 0, VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1, fs, NULL },
        { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, fs, NULL }, { 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, fs, NULL },
        { 3, VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1, fs, NULL }, { 4, VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1, fs, NULL },
        { 5, VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1, fs, NULL } };
    CK(vkCreateDescriptorSetLayout(dev, &(VkDescriptorSetLayoutCreateInfo){ S(DESCRIPTOR_SET_LAYOUT_CREATE_INFO), .bindingCount = 6, .pBindings = b }, NULL, &sl));
    const VkPushConstantRange pc = { VK_SHADER_STAGE_VERTEX_BIT | fs, 0, 32 };
    CK(vkCreatePipelineLayout(dev, &(VkPipelineLayoutCreateInfo){ S(PIPELINE_LAYOUT_CREATE_INFO), .setLayoutCount = 1, .pSetLayouts = &sl,
        .pushConstantRangeCount = 1, .pPushConstantRanges = &pc }, NULL, &pl));
    const VkDescriptorPoolSize ps[3] = { { VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 64 }, { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64 },
        { VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 64 } };
    CK(vkCreateDescriptorPool(dev, &(VkDescriptorPoolCreateInfo){ S(DESCRIPTOR_POOL_CREATE_INFO), .maxSets = 32, .poolSizeCount = 3, .pPoolSizes = ps }, NULL, &dp));
}
static void layouts_fini(void)
{
    vkDestroyDescriptorPool(dev, dp, NULL); vkDestroyPipelineLayout(dev, pl, NULL); vkDestroyDescriptorSetLayout(dev, sl, NULL);
}
static VkDescriptorSet set_new(void)
{
    VkDescriptorSet d;
    CK(vkAllocateDescriptorSets(dev, &(VkDescriptorSetAllocateInfo){ S(DESCRIPTOR_SET_ALLOCATE_INFO), .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &sl }, &d));
    return d;
}
static void set_image(VkDescriptorSet d, uint32_t b, VkSampler s, VkImageView v)
{
    vkUpdateDescriptorSets(dev, 1, &(VkWriteDescriptorSet){ S(WRITE_DESCRIPTOR_SET), .dstSet = d, .dstBinding = b, .descriptorCount = 1,
        .descriptorType = s ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT,
        .pImageInfo = &(VkDescriptorImageInfo){ s, v, READ } }, 0, NULL);
}
static void set_texels(VkDescriptorSet d, uint32_t b, const VkBufferView *v)
{
    vkUpdateDescriptorSets(dev, 1, &(VkWriteDescriptorSet){ S(WRITE_DESCRIPTOR_SET), .dstSet = d, .dstBinding = b, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, .pTexelBufferView = v }, 0, NULL);
}

/* One subpass, colour attachments of one format, cleared. Ends in TRANSFER_SRC. */
static VkRenderPass simple_pass(VkFormat f, uint32_t count)
{
    VkAttachmentDescription2 a[2]; VkAttachmentReference2 r[2];
    for (uint32_t i = 0; i < count; i++) {
        a[i] = (VkAttachmentDescription2){ S(ATTACHMENT_DESCRIPTION_2), .format = f, .samples = 1, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .finalLayout = SRC };
        r[i] = (VkAttachmentReference2){ S(ATTACHMENT_REFERENCE_2), .attachment = i, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .aspectMask = COLOR };
    }
    const VkSubpassDescription2 s = { S(SUBPASS_DESCRIPTION_2), .colorAttachmentCount = count, .pColorAttachments = r };
    const VkSubpassDependency2 d = { S(SUBPASS_DEPENDENCY_2), .srcSubpass = 0, .dstSubpass = VK_SUBPASS_EXTERNAL,
        .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, .dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT,
        .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT };
    VkRenderPass p;
    CK(vkCreateRenderPass2(dev, &(VkRenderPassCreateInfo2){ S(RENDER_PASS_CREATE_INFO_2), .attachmentCount = count, .pAttachments = a,
        .subpassCount = 1, .pSubpasses = &s, .dependencyCount = 1, .pDependencies = &d }, NULL, &p));
    return p;
}
static VkFramebuffer framebuffer(VkRenderPass rp, uint32_t n, const VkImageView *v, uint32_t w, uint32_t h)
{
    VkFramebuffer f;
    CK(vkCreateFramebuffer(dev, &(VkFramebufferCreateInfo){ S(FRAMEBUFFER_CREATE_INFO), .renderPass = rp, .attachmentCount = n, .pAttachments = v,
        .width = w, .height = h, .layers = 1 }, NULL, &f));
    return f;
}
static void rp_begin(VkCommandBuffer c, VkRenderPass rp, VkFramebuffer fb, uint32_t w, uint32_t h, uint32_t n, const VkClearValue *cv)
{
    vkCmdBeginRenderPass2(c, &(VkRenderPassBeginInfo){ S(RENDER_PASS_BEGIN_INFO), .renderPass = rp, .framebuffer = fb,
        .renderArea = { { 0, 0 }, { w, h } }, .clearValueCount = n, .pClearValues = cv }, &(VkSubpassBeginInfo){ S(SUBPASS_BEGIN_INFO) });
    vkCmdSetViewport(c, 0, 1, &(VkViewport){ 0, 0, w, h, 0, 1 });
    vkCmdSetScissor(c, 0, 1, &(VkRect2D){ { 0, 0 }, { w, h } });
}
static void rp_end(VkCommandBuffer c) { vkCmdEndRenderPass2(c, &(VkSubpassEndInfo){ S(SUBPASS_END_INFO) }); }

typedef struct {
    const uint32_t *vs, *fs; size_t vn, fn;
    const VkPipelineVertexInputStateCreateInfo *vi;
    VkPrimitiveTopology topo;
    VkRenderPass rp; uint32_t subpass, colors;
    VkPipelineColorBlendAttachmentState blend;      /* used for every attachment; zero = plain write */
    VkBool32 ztest, zwrite; VkCompareOp zop;
    VkBool32 stest; VkStencilOpState sop;
    VkSampleCountFlagBits samples;                  /* zero = 1 */
} Pipe;
#define VSFS(v, f) .vs = vs_##v, .vn = sizeof(vs_##v), .fs = fs_##f, .fn = sizeof(fs_##f)

static VkPipeline pipe_new(const Pipe *p)
{
    VkShaderModule m[2] = { module(p->vs, p->vn), module(p->fs, p->fn) };
    const VkPipelineShaderStageCreateInfo st[2] = {
        { S(PIPELINE_SHADER_STAGE_CREATE_INFO), .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = m[0], .pName = "main" },
        { S(PIPELINE_SHADER_STAGE_CREATE_INFO), .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = m[1], .pName = "main" } };
    const VkPipelineVertexInputStateCreateInfo none = { S(PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO) };
    VkPipelineColorBlendAttachmentState b[4];
    for (int i = 0; i < 4; i++) { b[i] = p->blend; b[i].colorWriteMask = 15; }
    const VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipeline r;
    CK(vkCreateGraphicsPipelines(dev, NULL, 1, &(VkGraphicsPipelineCreateInfo){ S(GRAPHICS_PIPELINE_CREATE_INFO), .stageCount = 2, .pStages = st,
        .pVertexInputState = p->vi ? p->vi : &none,
        .pInputAssemblyState = &(VkPipelineInputAssemblyStateCreateInfo){ S(PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO), .topology = p->topo },
        .pViewportState = &(VkPipelineViewportStateCreateInfo){ S(PIPELINE_VIEWPORT_STATE_CREATE_INFO), .viewportCount = 1, .scissorCount = 1 },
        .pRasterizationState = &(VkPipelineRasterizationStateCreateInfo){ S(PIPELINE_RASTERIZATION_STATE_CREATE_INFO), .lineWidth = 1 },
        .pMultisampleState = &(VkPipelineMultisampleStateCreateInfo){ S(PIPELINE_MULTISAMPLE_STATE_CREATE_INFO), .rasterizationSamples = p->samples ? p->samples : 1 },
        .pDepthStencilState = &(VkPipelineDepthStencilStateCreateInfo){ S(PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO), .depthTestEnable = p->ztest,
            .depthWriteEnable = p->zwrite, .depthCompareOp = p->zop,
            .stencilTestEnable = p->stest, .front = p->sop, .back = p->sop },
        .pColorBlendState = &(VkPipelineColorBlendStateCreateInfo){ S(PIPELINE_COLOR_BLEND_STATE_CREATE_INFO), .attachmentCount = p->colors, .pAttachments = b },
        .pDynamicState = &(VkPipelineDynamicStateCreateInfo){ S(PIPELINE_DYNAMIC_STATE_CREATE_INFO), .dynamicStateCount = 2, .pDynamicStates = dyn },
        .layout = pl, .renderPass = p->rp, .subpass = p->subpass }, NULL, &r));
    vkDestroyShaderModule(dev, m[0], NULL); vkDestroyShaderModule(dev, m[1], NULL);
    return r;
}
static void push(VkCommandBuffer c, const float v[8])
{
    vkCmdPushConstants(c, pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 32, v);
}
static void bind(VkCommandBuffer c, VkPipeline p, VkDescriptorSet d)
{
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
    if (d) vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &d, 0, NULL);
}
static VkBufferImageCopy copy_region(VkImageAspectFlags asp, uint32_t level, uint32_t layer, uint32_t w, uint32_t h)
{
    return (VkBufferImageCopy){ .imageSubresource = { asp, level, layer, 1 }, .imageExtent = { w, h, 1 } };
}
static void img_to_buf(VkCommandBuffer c, VkImage i, VkImageAspectFlags asp, uint32_t w, uint32_t h, Buf b)
{
    const VkBufferImageCopy r = copy_region(asp, 0, 0, w, h);
    vkCmdCopyImageToBuffer(c, i, SRC, b.b, 1, &r);
}
/* Image with mips or cube layers. */
static Img img_ex(uint32_t w, uint32_t h, VkFormat f, VkImageUsageFlags u, uint32_t mips, uint32_t layers)
{
    Img i = { 0 };
    CK(vkCreateImage(dev, &(VkImageCreateInfo){ S(IMAGE_CREATE_INFO), .flags = layers == 6 ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0,
        .imageType = VK_IMAGE_TYPE_2D, .format = f, .extent = { w, h, 1 }, .mipLevels = mips, .arrayLayers = layers, .samples = 1, .usage = u }, NULL, &i.i));
    VkMemoryRequirements r;
    vkGetImageMemoryRequirements(dev, i.i, &r);
    i.m = alloc(r, 0);
    CK(vkBindImageMemory(dev, i.i, i.m, 0));
    CK(vkCreateImageView(dev, &(VkImageViewCreateInfo){ S(IMAGE_VIEW_CREATE_INFO), .image = i.i, .format = f,
        .viewType = layers == 6 ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D, .subresourceRange = { COLOR, 0, mips, 0, layers } }, NULL, &i.v));
    return i;
}
static void barrier_ex(VkImage i, uint32_t level, uint32_t levels, uint32_t layers, VkImageLayout a, VkImageLayout b)
{
    const VkImageMemoryBarrier2 m = { S(IMAGE_MEMORY_BARRIER_2), .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
        .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT, .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
        .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, .oldLayout = a, .newLayout = b,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = i,
        .subresourceRange = { COLOR, level, levels, 0, layers } };
    vkCmdPipelineBarrier2KHR(cmd, &(VkDependencyInfo){ S(DEPENDENCY_INFO), .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &m });
}

/* ---- gl_DrawID, gl_BaseVertex, gl_BaseInstance and multi-draws ---- */
typedef struct { uint32_t id, base_vertex, base_instance, first, count, instances; } Draw;     /* first = first gl_VertexIndex */
enum { PW = 64, PH = 16 };

static unsigned params_check(const char *name, const uint32_t *p, const Draw *d, int n, int noid)
{
    static uint32_t want[PW * PH][4];
    unsigned bad = 0;
    memset(want, 0xff, sizeof(want));
    for (int i = 0; i < n; i++)
        for (uint32_t k = 0; k < d[i].instances; k++)
            for (uint32_t v = d[i].first; v < d[i].first + d[i].count; v++) {
                const uint32_t y = d[i].base_instance + k;
                uint32_t *w = want[y * PW + v];
                w[0] = (noid ? 0xabc : d[i].id) | y << 16; w[1] = d[i].base_vertex; w[2] = d[i].base_instance; w[3] = v;
            }
    for (int i = 0; i < PW * PH; i++)
        if (memcmp(p + 4 * i, want[i], 16) && bad++ < 3)
            printf("     %s at vertex %d instance %d: got id|inst %x basevertex %d baseinstance %d index %d, want %x %d %d %d\n", name, i % PW, i / PW,
                   p[4 * i], p[4 * i + 1], p[4 * i + 2], p[4 * i + 3], want[i][0], want[i][1], want[i][2], want[i][3]);
    return bad;
}
static int t_params(void)
{
    const VkVertexInputBindingDescription vb[2] = { { 0, 4, VK_VERTEX_INPUT_RATE_VERTEX }, { 1, 4, VK_VERTEX_INPUT_RATE_INSTANCE } };
    const VkVertexInputAttributeDescription va[2] = { { 0, 0, VK_FORMAT_R32_UINT, 0 }, { 1, 1, VK_FORMAT_R32_UINT, 0 } };
    const VkPipelineVertexInputStateCreateInfo vi = { S(PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO), .vertexBindingDescriptionCount = 2,
        .pVertexBindingDescriptions = vb, .vertexAttributeDescriptionCount = 2, .pVertexAttributeDescriptions = va };
    VkRenderPass rp = simple_pass(VK_FORMAT_R32G32B32A32_UINT, 1);
    Img t = img(PW, PH, VK_FORMAT_R32G32B32A32_UINT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, COLOR);
    VkFramebuffer fb = framebuffer(rp, 1, &t.v, PW, PH);
    VkPipeline p[2] = { pipe_new(&(Pipe){ VSFS(params, params), .vi = &vi, .rp = rp, .colors = 1 }),
                        pipe_new(&(Pipe){ VSFS(params_noid, params), .vi = &vi, .rp = rp, .colors = 1 }) };
    Buf b = buf(65536, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
    Buf out = buf(PW * PH * 16, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    uint32_t *u = b.p;
    for (uint32_t i = 0; i < 256; i++) u[i] = u[i + 256] = i;      /* attribute values at 0, indices at 1024 */
    /* Records at 4096 (tight arrays), 8192 (tight indexed), 16384 (indexed, 1024 bytes apart). */
    static const Draw arr[4] = { { 0, 2, 0, 2, 3, 1 }, { 1, 10, 3, 10, 4, 2 }, { 2, 20, 6, 20, 1, 3 }, { 3, 40, 1, 40, 5, 1 } };
    static const Draw idx[4] = { { 0, 0, 0, 4, 3, 2 }, { 1, 7, 2, 12, 3, 1 }, { 2, 30, 5, 30, 6, 4 }, { 3, 50, 9, 52, 2, 1 } };
    for (int i = 0; i < 4; i++) {
        memcpy((char *)b.p + 4096 + 16 * i, &(VkDrawIndirectCommand){ arr[i].count, arr[i].instances, arr[i].first, arr[i].base_instance }, 16);
        const VkDrawIndexedIndirectCommand x = { idx[i].count, idx[i].instances, idx[i].first - idx[i].base_vertex, idx[i].base_vertex, idx[i].base_instance };
        memcpy((char *)b.p + 8192 + 20 * i, &x, 20);
        memcpy((char *)b.p + 16384 + 1024 * i, &x, 20);
    }
    static const char *names[] = { "vkCmdDraw", "vkCmdDrawIndexed", "vkCmdDrawIndirect x4", "vkCmdDrawIndexedIndirect x4",
        "vkCmdDrawIndexedIndirect x4 stride 1024", "vkCmdDrawMultiIndexedEXT x3 + draw", "vkCmdDrawMultiEXT x3" };
    int fail = 0;
    for (int test = 0; test < 7; test++) for (int noid = 0; noid < 2; noid++) {
        Draw d[4]; int n = 0;
        begin();
        rp_begin(cmd, rp, fb, PW, PH, 1, &(VkClearValue){ .color.uint32 = { ~0u, ~0u, ~0u, ~0u } });
        bind(cmd, p[noid], 0);
        vkCmdBindVertexBuffers(cmd, 0, 2, (VkBuffer[]){ b.b, b.b }, (VkDeviceSize[]){ 0, 0 });
        vkCmdBindIndexBuffer(cmd, b.b, 1024, VK_INDEX_TYPE_UINT32);
        const VkMultiDrawIndexedInfoEXT mi[3] = { { 1, 2, 4 }, { 0, 3, 20 }, { 5, 1, 30 } };
        const VkMultiDrawInfoEXT ma[3] = { { 1, 2 }, { 9, 3 }, { 33, 4 } };
        switch (test) {
        case 0: vkCmdDraw(cmd, 3, 2, 5, 3); d[n++] = (Draw){ 0, 5, 3, 5, 3, 2 }; break;
        case 1: vkCmdDrawIndexed(cmd, 4, 2, 6, 11, 7); d[n++] = (Draw){ 0, 11, 7, 17, 4, 2 }; break;
        case 2: vkCmdDrawIndirect(cmd, b.b, 4096, 4, 16); memcpy(d, arr, sizeof(d)); n = 4; break;
        case 3: vkCmdDrawIndexedIndirect(cmd, b.b, 8192, 4, 20); memcpy(d, idx, sizeof(d)); n = 4; break;
        case 4: vkCmdDrawIndexedIndirect(cmd, b.b, 16384, 4, 1024); memcpy(d, idx, sizeof(d)); n = 4; break;
        case 5:
            vkCmdDrawMultiIndexedEXT(cmd, 3, mi, 2, 1, sizeof(mi[0]), NULL);
            for (; n < 3; n++) d[n] = (Draw){ n, mi[n].vertexOffset, 1, mi[n].firstIndex + mi[n].vertexOffset, mi[n].indexCount, 2 };
            vkCmdDraw(cmd, 2, 1, 50, 0); d[n++] = (Draw){ 0, 50, 0, 50, 2, 1 };      /* the index must be 0 again */
            break;
        case 6:
            vkCmdDrawMultiEXT(cmd, 3, ma, 1, 4, sizeof(ma[0]));
            for (; n < 3; n++) d[n] = (Draw){ n, ma[n].firstVertex, 4, ma[n].firstVertex, ma[n].vertexCount, 1 };
            break;
        }
        rp_end(cmd);
        img_to_buf(cmd, t.i, COLOR, PW, PH, out);
        host_barrier();
        submit();
        const unsigned bad = params_check(names[test], out.p, d, n, noid);
        char s[128];
        snprintf(s, sizeof(s), "params: %s%s", names[test], noid ? ", shader without gl_DrawID" : "");
        fail |= result(s, bad);
    }
    for (int i = 0; i < 2; i++) vkDestroyPipeline(dev, p[i], NULL);
    vkDestroyFramebuffer(dev, fb, NULL); vkDestroyRenderPass(dev, rp, NULL); unimg(t); unbuf(b); unbuf(out);
    return fail;
}

/* ---- texel buffers (terrain vertices, cloud faces) ---- */
static int t_texel(void)
{
    enum { Z = 256 };
    VkPhysicalDeviceProperties2 pr = { S(PHYSICAL_DEVICE_PROPERTIES_2) };
    vkGetPhysicalDeviceProperties2(gpu, &pr);
    uint32_t max = pr.properties.limits.maxTexelBufferElements;
    if (max > 4u << 20) max = 4u << 20;                         /* 64 MB of RGBA32_UINT */
    const uint32_t shift = 256;                                 /* view offset */
    Buf a = buf((VkDeviceSize)max * 16 + shift, VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT), s = buf(max + shift, VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT);
    uint32_t *pa = (uint32_t *)((char *)a.p + shift); int8_t *ps = (int8_t *)s.p + shift;
    for (uint32_t i = 0; i < max; i++) { pa[4 * i] = i; pa[4 * i + 1] = ~i; pa[4 * i + 2] = i * 2654435761u; pa[4 * i + 3] = 7; ps[i] = (int8_t)(i * 37 >> 3); }
    VkBufferView v[2];
    CK(vkCreateBufferView(dev, &(VkBufferViewCreateInfo){ S(BUFFER_VIEW_CREATE_INFO), .buffer = a.b, .format = VK_FORMAT_R32G32B32A32_UINT, .offset = shift, .range = (VkDeviceSize)max * 16 }, NULL, &v[0]));
    CK(vkCreateBufferView(dev, &(VkBufferViewCreateInfo){ S(BUFFER_VIEW_CREATE_INFO), .buffer = s.b, .format = VK_FORMAT_R8_SINT, .offset = shift, .range = max }, NULL, &v[1]));
    VkDescriptorSet d = set_new();
    set_texels(d, 0, &v[0]); set_texels(d, 5, &v[1]);
    VkRenderPass rp = simple_pass(VK_FORMAT_R32G32B32A32_UINT, 1);
    Img t = img(Z, Z, VK_FORMAT_R32G32B32A32_UINT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, COLOR);
    VkFramebuffer fb = framebuffer(rp, 1, &t.v, Z, Z);
    VkPipeline p = pipe_new(&(Pipe){ VSFS(full, texel), .topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, .rp = rp, .colors = 1 });
    Buf out = buf(Z * Z * 16, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    const uint32_t step = max / (Z * Z), first = max - 1 - (Z * Z - 1) * step;      /* ends at the last element */
    int fail = 0;
    for (int mode = 0; mode < 2; mode++) {
        begin();
        rp_begin(cmd, rp, fb, Z, Z, 1, &(VkClearValue){ 0 });
        bind(cmd, p, d);
        push(cmd, (float[8]){ 0, step, first, mode });
        vkCmdDraw(cmd, 3, 1, 0, 0);
        rp_end(cmd);
        img_to_buf(cmd, t.i, COLOR, Z, Z, out);
        host_barrier();
        submit();
        const uint32_t *o = out.p;
        unsigned bad = 0;
        for (uint32_t i = 0; i < Z * Z; i++) {
            const uint32_t k = first + i * step;
            bad += mode ? o[4 * i] != (uint32_t)(int32_t)ps[k] : memcmp(o + 4 * i, pa + 4 * k, 16) != 0;
        }
        char n[96];
        snprintf(n, sizeof(n), "texel: %s, %u elements", mode ? "R8_SINT" : "RGBA32_UINT", max);
        fail |= result(n, bad);
    }
    vkDestroyPipeline(dev, p, NULL); vkDestroyFramebuffer(dev, fb, NULL); vkDestroyRenderPass(dev, rp, NULL); unimg(t);
    vkDestroyBufferView(dev, v[0], NULL); vkDestroyBufferView(dev, v[1], NULL); unbuf(a); unbuf(s); unbuf(out);
    return fail;
}

/* ---- mip levels, blits, cube maps ---- */
static int t_mip(void)
{
    enum { Z = 64, LV = 5 };
    const VkImageUsageFlags use = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    Img m = img_ex(Z, Z, VK_FORMAT_R8G8B8A8_UNORM, use, LV, 1), cube = img_ex(16, 16, VK_FORMAT_R8G8B8A8_UNORM, use, 1, 6);
    Buf up = buf(Z * Z * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT), cu = buf(16 * 16 * 4 * 6, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    Buf out = buf(Z * Z * 8, VK_BUFFER_USAGE_TRANSFER_DST_BIT), draw = buf(Z * Z * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    static uint8_t ref[LV][Z * Z * 4];
    for (int y = 0; y < Z; y++) for (int x = 0; x < Z; x++) {
        uint8_t *q = ref[0] + 4 * (y * Z + x);
        q[0] = x * 4; q[1] = y * 4; q[2] = (x / 16 + y / 16) % 2 * 255; q[3] = 255;
    }
    for (int l = 1; l < LV; l++) for (int y = 0; y < Z >> l; y++) for (int x = 0; x < Z >> l; x++) for (int c = 0; c < 4; c++) {
        const uint8_t *s = ref[l - 1]; const int w = Z >> (l - 1);
        ref[l][4 * (y * (Z >> l) + x) + c] = (s[4 * (2 * y * w + 2 * x) + c] + s[4 * (2 * y * w + 2 * x + 1) + c] +
            s[4 * ((2 * y + 1) * w + 2 * x) + c] + s[4 * ((2 * y + 1) * w + 2 * x + 1) + c] + 2) / 4;
    }
    memcpy(up.p, ref[0], Z * Z * 4);
    for (int f = 0; f < 6; f++) for (int i = 0; i < 256; i++) ((uint32_t *)cu.p)[f * 256 + i] = 0xff000000u | (uint32_t)(f * 40 + 10) * 0x010101u;
    begin();
    barrier_ex(m.i, 0, LV, 1, VK_IMAGE_LAYOUT_UNDEFINED, DST);
    VkBufferImageCopy r = copy_region(COLOR, 0, 0, Z, Z);
    vkCmdCopyBufferToImage(cmd, up.b, m.i, DST, 1, &r);
    VkDeviceSize off = 0;
    for (uint32_t l = 0; l < LV; l++) {
        if (l) {
            const VkImageBlit bl = { { COLOR, l - 1, 0, 1 }, { { 0 }, { Z >> (l - 1), Z >> (l - 1), 1 } }, { COLOR, l, 0, 1 }, { { 0 }, { Z >> l, Z >> l, 1 } } };
            vkCmdBlitImage(cmd, m.i, SRC, m.i, DST, 1, &bl, VK_FILTER_LINEAR);
        }
        barrier_ex(m.i, l, 1, 1, DST, SRC);
        r = copy_region(COLOR, l, 0, Z >> l, Z >> l);
        r.bufferOffset = off;
        vkCmdCopyImageToBuffer(cmd, m.i, SRC, out.b, 1, &r);
        off += (Z >> l) * (Z >> l) * 4;
    }
    barrier_ex(m.i, 0, LV, 1, SRC, READ);
    barrier_ex(cube.i, 0, 1, 6, VK_IMAGE_LAYOUT_UNDEFINED, DST);
    r = copy_region(COLOR, 0, 0, 16, 16);
    r.imageSubresource.layerCount = 6;
    vkCmdCopyBufferToImage(cmd, cu.b, cube.i, DST, 1, &r);
    barrier_ex(cube.i, 0, 1, 6, DST, READ);
    host_barrier();
    submit();
    unsigned bad = 0;
    const uint8_t *o = out.p;
    for (int l = 0; l < LV; l++) { const int n = (Z >> l) * (Z >> l) * 4; for (int i = 0; i < n; i++) bad += abs(o[i] - ref[l][i]) > 2; o += n; }
    int fail = result("mip: 4 levels made with linear vkCmdBlitImage", bad);

    VkSampler nearest, aniso;
    CK(vkCreateSampler(dev, &(VkSamplerCreateInfo){ S(SAMPLER_CREATE_INFO), .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST, .maxLod = 1000 }, NULL, &nearest));
    CK(vkCreateSampler(dev, &(VkSamplerCreateInfo){ S(SAMPLER_CREATE_INFO), .magFilter = 1, .minFilter = 1, .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
        .maxLod = 1000, .anisotropyEnable = 1, .maxAnisotropy = 16 }, NULL, &aniso));
    VkDescriptorSet d[2] = { set_new(), set_new() };
    set_image(d[0], 1, nearest, m.v); set_image(d[0], 2, nearest, cube.v); set_image(d[1], 1, aniso, m.v);
    VkRenderPass rp = simple_pass(VK_FORMAT_R8G8B8A8_UNORM, 1);
    Img t = img(Z, Z, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, COLOR);
    VkFramebuffer fb = framebuffer(rp, 1, &t.v, Z, Z);
    VkPipeline p[3] = { pipe_new(&(Pipe){ VSFS(full, mip), .topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, .rp = rp, .colors = 1 }),
        pipe_new(&(Pipe){ VSFS(full, grad), .topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, .rp = rp, .colors = 1 }),
        pipe_new(&(Pipe){ VSFS(full, cube), .topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, .rp = rp, .colors = 1 }) };
    unsigned wrong[4] = { 0 };
    for (int k = 0; k < 2 * LV + 2; k++) {                       /* explicit levels, implicit levels, anisotropic, cube */
        const int l = k % LV, kind = k < LV ? 0 : k < 2 * LV ? 1 : k == 2 * LV ? 2 : 3;
        begin();
        rp_begin(cmd, rp, fb, Z, Z, 1, &(VkClearValue){ 0 });
        bind(cmd, p[kind == 0 ? 0 : kind == 3 ? 2 : 1], d[kind == 2]);
        push(cmd, (float[8]){ 0, kind == 0 ? l : kind == 1 ? 1 << l : 1 });
        vkCmdDraw(cmd, 3, 1, 0, 0);
        rp_end(cmd);
        img_to_buf(cmd, t.i, COLOR, Z, Z, draw);
        host_barrier();
        submit();
        const uint8_t *q = draw.p;
        for (int y = 0; y < Z; y++) for (int x = 0; x < Z; x++) for (int c = 0; c < 3; c++) {
            const int w = Z >> l, tx = kind == 1 ? x % w : x >> l, ty = kind == 1 ? y % w : y >> l;
            const int e = kind == 3 ? x % 6 * 40 + 10 : kind == 2 ? ref[0][4 * (y * Z + x) + c] : ref[l][4 * (ty * w + tx) + c];
            wrong[kind] += abs(q[4 * (y * Z + x) + c] - e) > 2;
        }
    }
    fail |= result("mip: textureLod on each level", wrong[0]);
    fail |= result("mip: level chosen from derivatives", wrong[1]);
    fail |= result("mip: 16x anisotropic sampler at 1:1", wrong[2]);
    fail |= result("mip: cube map faces", wrong[3]);
    for (int i = 0; i < 3; i++) vkDestroyPipeline(dev, p[i], NULL);
    vkDestroySampler(dev, nearest, NULL); vkDestroySampler(dev, aniso, NULL);
    vkDestroyFramebuffer(dev, fb, NULL); vkDestroyRenderPass(dev, rp, NULL);
    unimg(m); unimg(cube); unimg(t); unbuf(up); unbuf(cu); unbuf(out); unbuf(draw);
    return fail;
}

/* ---- clears and partial copies ---- */
static int t_transfer(void)
{
    enum { AW = 256, AH = 128 };
    const VkImageUsageFlags use = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    Img a = img(AW, AH, VK_FORMAT_R8G8B8A8_UNORM, use, COLOR), b = img(AW, AH, VK_FORMAT_R8G8B8A8_UNORM, use, COLOR);
    Img z = img(AW, AH, VK_FORMAT_D32_SFLOAT, use | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, DEPTH);
    Buf up = buf(65536, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT), out = buf(AW * AH * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    Buf dep = buf(AW * AH * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT), cb = buf(8192, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    uint32_t *u = up.p;
    for (int i = 0; i < 16384; i++) u[i] = 0x01000193u * (i + 1);
    memset(cb.p, 0xee, 8192);
    const VkImageSubresourceRange cr = { COLOR, 0, 1, 0, 1 }, dr = { DEPTH, 0, 1, 0, 1 };
    begin();
    barrier(a.i, COLOR, VK_IMAGE_LAYOUT_UNDEFINED, DST); barrier(b.i, COLOR, VK_IMAGE_LAYOUT_UNDEFINED, DST); barrier(z.i, DEPTH, VK_IMAGE_LAYOUT_UNDEFINED, DST);
    vkCmdClearColorImage(cmd, a.i, DST, &(VkClearColorValue){ .float32 = { 1, 0, 1, 1 } }, 1, &cr);
    vkCmdClearColorImage(cmd, b.i, DST, &(VkClearColorValue){ .float32 = { 0, 1, 0, 1 } }, 1, &cr);
    vkCmdClearDepthStencilImage(cmd, z.i, DST, &(VkClearDepthStencilValue){ .375f, 0 }, 1, &dr);
    barrier(a.i, COLOR, DST, DST);
    /* Two sprites into an atlas: odd offsets, source row longer than the copy. */
    VkBufferImageCopy r[2] = { copy_region(COLOR, 0, 0, 16, 16), copy_region(COLOR, 0, 0, 21, 9) };
    r[0].bufferOffset = 64; r[0].bufferRowLength = 40; r[0].imageOffset = (VkOffset3D){ 33, 17, 0 };
    r[1].bufferOffset = 8004; r[1].bufferRowLength = 23; r[1].imageOffset = (VkOffset3D){ 201, 101, 0 };
    vkCmdCopyBufferToImage(cmd, up.b, a.i, DST, 2, r);
    barrier(a.i, COLOR, DST, SRC); barrier(b.i, COLOR, DST, DST);
    vkCmdCopyImage(cmd, a.i, SRC, b.i, DST, 1, &(VkImageCopy){ { COLOR, 0, 0, 1 }, { 30, 10, 0 }, { COLOR, 0, 0, 1 }, { 5, 3, 0 }, { 50, 40, 1 } });
    barrier(b.i, COLOR, DST, SRC); barrier(z.i, DEPTH, DST, SRC);
    img_to_buf(cmd, b.i, COLOR, AW, AH, out);
    img_to_buf(cmd, z.i, DEPTH, AW, AH, dep);
    const VkBufferCopy bc[2] = { { 4, 100, 1000 }, { 2004, 3000, 4 } };
    vkCmdCopyBuffer(cmd, up.b, cb.b, 2, bc);
    host_barrier();
    submit();
    unsigned bad = 0, dbad = 0, cbad = 0;
    const uint32_t *o = out.p;
    for (int y = 0; y < AH; y++) for (int x = 0; x < AW; x++) {
        uint32_t e = 0xff00ff00u;
        if (x >= 5 && x < 55 && y >= 3 && y < 43) {
            const int ax = x - 5 + 30, ay = y - 3 + 10;
            e = ax >= 33 && ax < 49 && ay >= 17 && ay < 33 ? u[16 + (ay - 17) * 40 + ax - 33] : 0xffff00ffu;
        }
        bad += o[y * AW + x] != e;
        dbad += ((float *)dep.p)[y * AW + x] != .375f;
    }
    for (int i = 0; i < 8192; i++) {
        const uint8_t e = i >= 100 && i < 1100 ? ((uint8_t *)up.p)[i - 96] : i >= 3000 && i < 3004 ? ((uint8_t *)up.p)[i - 996] : 0xee;
        cbad += ((uint8_t *)cb.p)[i] != e;
    }
    begin();
    img_to_buf(cmd, a.i, COLOR, AW, AH, out);
    host_barrier();
    submit();
    for (int y = 0; y < 9; y++) for (int x = 0; x < 21; x++) bad += o[(y + 101) * AW + x + 201] != u[2001 + y * 23 + x];
    int fail = result("transfer: clears, atlas uploads, vkCmdCopyImage", bad);
    fail |= result("transfer: depth clear and readback", dbad);
    fail |= result("transfer: vkCmdCopyBuffer regions", cbad);
    unimg(a); unimg(b); unimg(z); unbuf(up); unbuf(out); unbuf(dep); unbuf(cb);
    return fail;
}

/* ---- order-independent transparency: 3 subpasses, float targets, input attachments ---- */
static int t_oit(void)
{
    enum { Z = 128 };
    enum { A_COLOR, A_DEPTH, A_BOUNDS, A_BIN0, A_BIN1, A_BIN2, A_COUNT };
    static const VkFormat f[A_COUNT] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_D32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT,
        VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT };
    VkAttachmentDescription2 ad[A_COUNT]; Img im[A_COUNT]; VkImageView v[A_COUNT];
    for (int i = 0; i < A_COUNT; i++) {
        const int keep = i == A_COLOR || i == A_DEPTH;
        ad[i] = (VkAttachmentDescription2){ S(ATTACHMENT_DESCRIPTION_2), .format = f[i], .samples = 1, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = keep ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, .finalLayout = keep ? SRC : READ };
        im[i] = img(Z, Z, f[i], (i == A_DEPTH ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) |
            (keep ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT), i == A_DEPTH ? DEPTH : COLOR);
        v[i] = im[i].v;
    }
#define REF(a, l, asp) { S(ATTACHMENT_REFERENCE_2), .attachment = a, .layout = l, .aspectMask = asp }
    const VkImageLayout co = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    const VkAttachmentReference2 bounds_out = REF(A_BOUNDS, co, COLOR), color_out = REF(A_COLOR, co, COLOR),
        depth = REF(A_DEPTH, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, DEPTH),
        bins[3] = { REF(A_BIN0, co, COLOR), REF(A_BIN1, co, COLOR), REF(A_BIN2, co, COLOR) },
        in[2] = { REF(A_BOUNDS, READ, COLOR), REF(A_BIN2, READ, COLOR) };
    const VkSubpassDescription2 sp[3] = {
        { S(SUBPASS_DESCRIPTION_2), .colorAttachmentCount = 1, .pColorAttachments = &bounds_out, .pDepthStencilAttachment = &depth },
        { S(SUBPASS_DESCRIPTION_2), .inputAttachmentCount = 1, .pInputAttachments = in, .colorAttachmentCount = 3, .pColorAttachments = bins, .pDepthStencilAttachment = &depth },
        { S(SUBPASS_DESCRIPTION_2), .inputAttachmentCount = 2, .pInputAttachments = in, .colorAttachmentCount = 1, .pColorAttachments = &color_out, .pDepthStencilAttachment = &depth } };
    VkSubpassDependency2 dep[3];
    for (uint32_t i = 0; i < 3; i++)
        dep[i] = (VkSubpassDependency2){ S(SUBPASS_DEPENDENCY_2), .srcSubpass = i == 2 ? 2 : i, .dstSubpass = i == 2 ? VK_SUBPASS_EXTERNAL : i + 1,
            .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
            .dstStageMask = i == 2 ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            .dstAccessMask = i == 2 ? VK_ACCESS_TRANSFER_READ_BIT : VK_ACCESS_INPUT_ATTACHMENT_READ_BIT, .dependencyFlags = i == 2 ? 0 : VK_DEPENDENCY_BY_REGION_BIT };
    VkRenderPass rp;
    CK(vkCreateRenderPass2(dev, &(VkRenderPassCreateInfo2){ S(RENDER_PASS_CREATE_INFO_2), .attachmentCount = A_COUNT, .pAttachments = ad,
        .subpassCount = 3, .pSubpasses = sp, .dependencyCount = 3, .pDependencies = dep }, NULL, &rp));
    VkFramebuffer fb = framebuffer(rp, A_COUNT, v, Z, Z);
    const VkPipelineColorBlendAttachmentState max = { 1, 1, 1, VK_BLEND_OP_MAX, 1, 1, VK_BLEND_OP_MAX, 0 }, add = { 1, 1, 1, 0, 1, 1, 0, 0 },
        alpha = { 1, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, 0, 1, 0, 0, 0 };
    const VkPrimitiveTopology tri = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipeline p[3] = { pipe_new(&(Pipe){ VSFS(full, solid), .topo = tri, .rp = rp, .colors = 1, .blend = max, .ztest = 1, .zop = VK_COMPARE_OP_LESS }),
        pipe_new(&(Pipe){ VSFS(full, oit_bins), .topo = tri, .rp = rp, .subpass = 1, .colors = 3, .blend = add }),
        pipe_new(&(Pipe){ VSFS(full, oit_composite), .topo = tri, .rp = rp, .subpass = 2, .colors = 1, .blend = alpha, .ztest = 1, .zwrite = 1, .zop = VK_COMPARE_OP_ALWAYS }) };
    VkDescriptorSet d = set_new();
    set_image(d, 3, 0, v[A_BOUNDS]); set_image(d, 4, 0, v[A_BIN2]);
    Buf out = buf(Z * Z * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT), zo = buf(Z * Z * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    VkClearValue cv[A_COUNT] = { { .color.float32 = { 0, 0, 1, 1 } }, { .depthStencil = { .8f, 0 } } };
    cv[A_BOUNDS].color.float32[0] = -100;
    const VkSubpassBeginInfo sb = { S(SUBPASS_BEGIN_INFO) }; const VkSubpassEndInfo se = { S(SUBPASS_END_INFO) };
    begin();
    rp_begin(cmd, rp, fb, Z, Z, A_COUNT, cv);
    /* Bounds: MAX blending of two draws. Left half only. The third draw fails the depth test. */
    vkCmdSetScissor(cmd, 0, 1, &(VkRect2D){ { 0, 0 }, { Z / 2, Z } });
    bind(cmd, p[0], d);
    push(cmd, (float[8]){ .5f, 0, 0, 0, .25f, -3, .125f, 1 }); vkCmdDraw(cmd, 3, 1, 0, 0);
    push(cmd, (float[8]){ .4f, 0, 0, 0, -2, .5f, .0625f, 0 }); vkCmdDraw(cmd, 3, 1, 0, 0);
    push(cmd, (float[8]){ .9f, 0, 0, 0, 50, 50, 50, 50 }); vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdSetScissor(cmd, 0, 1, &(VkRect2D){ { 0, 0 }, { Z, Z } });
    vkCmdNextSubpass2(cmd, &sb, &se);
    bind(cmd, p[1], d); vkCmdDraw(cmd, 3, 1, 0, 0); vkCmdDraw(cmd, 3, 1, 0, 0);                /* adds up: c = (.25, 2000, -7, 2) */
    vkCmdNextSubpass2(cmd, &sb, &se);
    bind(cmd, p[2], d); vkCmdDraw(cmd, 3, 1, 0, 0);
    rp_end(cmd);
    img_to_buf(cmd, im[A_COLOR].i, COLOR, Z, Z, out);
    img_to_buf(cmd, im[A_DEPTH].i, DEPTH, Z, Z, zo);
    host_barrier();
    submit();
    unsigned bad = 0;
    for (int i = 0; i < Z * Z; i++) {
        const uint8_t *q = (uint8_t *)out.p + 4 * i; const float dz = ((float *)zo.p)[i];
        const int left = i % Z < Z / 2;                          /* (.25, 1, .5) at half alpha over blue */
        const int ok = left ? abs(q[0] - 32) <= 2 && abs(q[1] - 128) <= 2 && abs(q[2] - 191) <= 2 && dz == .125f
                            : q[0] == 0 && q[1] == 0 && q[2] == 255 && dz == .8f;
        if (!ok && bad++ < 3) printf("     pixel %d,%d: %d %d %d depth %f\n", i % Z, i / Z, q[0], q[1], q[2], dz);
    }
    int fail = result("oit: 3 subpasses, RGBA32F MAX blend, 3x RGBA16F, input attachments, gl_FragDepth", bad);
    for (int i = 0; i < 3; i++) vkDestroyPipeline(dev, p[i], NULL);
    for (int i = 0; i < A_COUNT; i++) unimg(im[i]);
    vkDestroyFramebuffer(dev, fb, NULL); vkDestroyRenderPass(dev, rp, NULL); unbuf(out); unbuf(zo);
    return fail;
}

/* ---- vertex formats and instance divisor ---- */
static int t_vertex(void)
{
    enum { VN = 64, INST = 16, STRIDE = 52 };
    const VkVertexInputBindingDescription vb[2] = { { 0, STRIDE, VK_VERTEX_INPUT_RATE_VERTEX }, { 1, 4, VK_VERTEX_INPUT_RATE_INSTANCE } };
    const VkVertexInputAttributeDescription va[7] = { { 0, 0, VK_FORMAT_R16G16_SINT, 0 }, { 1, 0, VK_FORMAT_R32G32B32_SINT, 4 },
        { 2, 0, VK_FORMAT_R8G8B8A8_SNORM, 16 }, { 3, 0, VK_FORMAT_R8G8B8A8_UNORM, 20 }, { 4, 0, VK_FORMAT_R32G32_SFLOAT, 24 },
        { 5, 0, VK_FORMAT_R32G32B32_SFLOAT, 32 }, { 6, 1, VK_FORMAT_R32_UINT, 0 } };
    const VkVertexInputBindingDivisorDescriptionEXT div = { 1, 3 };
    const VkPipelineVertexInputDivisorStateCreateInfoEXT ds = { S(PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT), .vertexBindingDivisorCount = 1, .pVertexBindingDivisors = &div };
    const VkPipelineVertexInputStateCreateInfo vi = { S(PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO), .pNext = &ds, .vertexBindingDescriptionCount = 2,
        .pVertexBindingDescriptions = vb, .vertexAttributeDescriptionCount = 7, .pVertexAttributeDescriptions = va };
    Buf b = buf(VN * STRIDE, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT), ib = buf(INST * 4, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    Buf out[2] = { buf(VN * INST * 16, VK_BUFFER_USAGE_TRANSFER_DST_BIT), buf(VN * INST * 16, VK_BUFFER_USAGE_TRANSFER_DST_BIT) };
    for (int i = 0; i < VN; i++) {
        char *q = (char *)b.p + i * STRIDE;
        memcpy(q, (int16_t[2]){ i * 500 - 16000, -i }, 4); memcpy(q + 4, (int32_t[3]){ i - 40, -2000000000 + i, 77 * i }, 12);
        memcpy(q + 16, (int8_t[4]){ 127, -127, i, -i }, 4); memcpy(q + 20, (uint8_t[4]){ i * 4, 255, 0, 17 }, 4);
        memcpy(q + 24, (float[5]){ i * .5f, -1, 1024, .25f, -2 }, 20);
    }
    for (int i = 0; i < INST; i++) ((uint32_t *)ib.p)[i] = 100000u * i;
    VkRenderPass rp = simple_pass(VK_FORMAT_R32G32B32A32_UINT, 2);
    Img t[2]; VkImageView v[2];
    for (int i = 0; i < 2; i++) { t[i] = img(VN, INST, VK_FORMAT_R32G32B32A32_UINT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, COLOR); v[i] = t[i].v; }
    VkFramebuffer fb = framebuffer(rp, 2, v, VN, INST);
    VkPipeline p = pipe_new(&(Pipe){ VSFS(vfmt, vfmt), .vi = &vi, .rp = rp, .colors = 2 });
    begin();
    rp_begin(cmd, rp, fb, VN, INST, 2, (VkClearValue[2]){ 0 });
    bind(cmd, p, 0);
    vkCmdBindVertexBuffers(cmd, 0, 2, (VkBuffer[]){ b.b, ib.b }, (VkDeviceSize[]){ 0, 0 });
    vkCmdDraw(cmd, VN, INST, 0, 0);
    rp_end(cmd);
    for (int i = 0; i < 2; i++) img_to_buf(cmd, t[i].i, COLOR, VN, INST, out[i]);
    host_barrier();
    submit();
    unsigned bad = 0;
    for (int y = 0; y < INST; y++) for (int i = 0; i < VN; i++) {
        const uint32_t *o0 = (uint32_t *)out[0].p + 4 * (y * VN + i), *o1 = (uint32_t *)out[1].p + 4 * (y * VN + i);
        uint32_t sn, un, fl;
        memcpy(&sn, (int8_t[4]){ 127, -127, i, -i }, 4); memcpy(&un, (uint8_t[4]){ i * 4, 255, 0, 17 }, 4); memcpy(&fl, &(float){ i * .5f - 1 + 1024 + .25f - 2 }, 4);
        const uint32_t w0[4] = { i * 500 - 16000, -i, i - 40, -2000000000 + i }, w1[4] = { 77 * i + 100000 * (y / 3), sn, un, fl };
        if ((memcmp(o0, w0, 16) || memcmp(o1, w1, 16)) && bad++ < 3)
            printf("     vertex %d instance %d: %x %x %x %x / %x %x %x %x, want %x %x %x %x / %x %x %x %x\n", i, y, o0[0], o0[1], o0[2], o0[3],
                   o1[0], o1[1], o1[2], o1[3], w0[0], w0[1], w0[2], w0[3], w1[0], w1[1], w1[2], w1[3]);
    }
    int fail = result("vertex: 7 attribute formats, instance divisor 3", bad);
    vkDestroyPipeline(dev, p, NULL); vkDestroyFramebuffer(dev, fb, NULL); vkDestroyRenderPass(dev, rp, NULL);
    for (int i = 0; i < 2; i++) { unimg(t[i]); unbuf(out[i]); }
    unbuf(b); unbuf(ib);
    return fail;
}

/* ---- timeline semaphores, vkQueueSubmit2KHR, timestamps ---- */
static int t_sync(void)
{
    enum { N = 64 };
    const VkSemaphoreTypeCreateInfo ty = { S(SEMAPHORE_TYPE_CREATE_INFO), .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE, .initialValue = 5 };
    VkSemaphore s, host; VkQueryPool q; VkCommandBuffer c[N];
    CK(vkCreateSemaphore(dev, &(VkSemaphoreCreateInfo){ S(SEMAPHORE_CREATE_INFO), .pNext = &ty }, NULL, &s));
    CK(vkCreateSemaphore(dev, &(VkSemaphoreCreateInfo){ S(SEMAPHORE_CREATE_INFO), .pNext = &ty }, NULL, &host));
    CK(vkCreateQueryPool(dev, &(VkQueryPoolCreateInfo){ S(QUERY_POOL_CREATE_INFO), .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = N * 2 }, NULL, &q));
    vkResetQueryPool(dev, q, 0, N * 2);
    CK(vkAllocateCommandBuffers(dev, &(VkCommandBufferAllocateInfo){ S(COMMAND_BUFFER_ALLOCATE_INFO), .commandPool = pool, .commandBufferCount = N }, c));
    Buf b = buf(4096 * (N + 1), VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    for (int i = 0; i < 1024; i++) ((uint32_t *)b.p)[i] = i * 31 + 7;
    unsigned bad = 0;
    uint64_t val;
    /* Each submission copies the previous one's output, so order matters. The first waits for the host. */
    for (int i = 0; i < N; i++) {
        CK(vkBeginCommandBuffer(c[i], &(VkCommandBufferBeginInfo){ S(COMMAND_BUFFER_BEGIN_INFO) }));
        vkCmdWriteTimestamp2KHR(c[i], VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, q, 2 * i);
        vkCmdCopyBuffer(c[i], b.b, b.b, 1, &(VkBufferCopy){ 4096 * i, 4096 * (i + 1), 4096 });
        vkCmdWriteTimestamp2KHR(c[i], VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, q, 2 * i + 1);
        CK(vkEndCommandBuffer(c[i]));
        const VkSemaphoreSubmitInfo w = { S(SEMAPHORE_SUBMIT_INFO), .semaphore = i ? s : host, .value = i ? 5 + i : 6, .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT };
        const VkSemaphoreSubmitInfo g = { S(SEMAPHORE_SUBMIT_INFO), .semaphore = s, .value = 6 + i, .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT };
        const VkCommandBufferSubmitInfo cs = { S(COMMAND_BUFFER_SUBMIT_INFO), .commandBuffer = c[i] };
        CK(vkQueueSubmit2KHR(queue, 1, &(VkSubmitInfo2){ S(SUBMIT_INFO_2), .waitSemaphoreInfoCount = 1, .pWaitSemaphoreInfos = &w,
            .commandBufferInfoCount = 1, .pCommandBufferInfos = &cs, .signalSemaphoreInfoCount = 1, .pSignalSemaphoreInfos = &g }, VK_NULL_HANDLE));
    }
    const uint64_t last = 5 + N;
    const VkSemaphoreWaitInfo wi = { S(SEMAPHORE_WAIT_INFO), .semaphoreCount = 1, .pSemaphores = &s, .pValues = &last };
    CK(vkGetSemaphoreCounterValue(dev, s, &val));
    bad += val != 5;                                             /* nothing may run before the host signal */
    bad += vkWaitSemaphores(dev, &wi, 20000000) != VK_TIMEOUT;
    CK(vkSignalSemaphore(dev, &(VkSemaphoreSignalInfo){ S(SEMAPHORE_SIGNAL_INFO), .semaphore = host, .value = 6 }));
    bad += vkWaitSemaphores(dev, &wi, 5000000000ull) != VK_SUCCESS;
    CK(vkGetSemaphoreCounterValue(dev, s, &val));
    bad += val != last;
    bad += memcmp(b.p, (char *)b.p + 4096 * N, 4096) != 0;
    int fail = result("sync: 64 chained vkQueueSubmit2KHR, timeline waits, host signal", bad);
    uint64_t ts[N * 2][2];
    bad = 0;
    CK(vkGetQueryPoolResults(dev, q, 0, N * 2, sizeof(ts), ts, 16, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT));
    for (int i = 0; i < N * 2; i++) bad += !ts[i][1] || !ts[i][0] || (i && ts[i][0] < ts[i - 1][0]);
    printf("     timestamps span %.3f ms\n", (ts[N * 2 - 1][0] - ts[0][0]) / 1e6);
    vkResetQueryPool(dev, q, 0, 1);
    bad += vkGetQueryPoolResults(dev, q, 0, 1, 8, &val, 8, VK_QUERY_RESULT_64_BIT) != VK_NOT_READY;
    fail |= result("sync: timestamps in order, host reset", bad);
    CK(vkQueueWaitIdle(queue));
    CK(vkResetCommandPool(dev, pool, 0));
    vkDestroyQueryPool(dev, q, NULL); vkDestroySemaphore(dev, s, NULL); vkDestroySemaphore(dev, host, NULL); unbuf(b);
    return fail;
}

/* ---- pipelines compiled and work recorded on several threads ---- */
static SRWLOCK qlock = SRWLOCK_INIT;
static VkRenderPass th_rp;
static DWORD WINAPI th_main(void *arg)
{
    enum { Z = 64, LOOPS = 25 };
    const uint32_t id = (uint32_t)(uintptr_t)arg;
    unsigned bad = 0;
    VkCommandPool cp; VkCommandBuffer c; VkFence f;
    CK(vkCreateCommandPool(dev, &(VkCommandPoolCreateInfo){ S(COMMAND_POOL_CREATE_INFO) }, NULL, &cp));
    CK(vkAllocateCommandBuffers(dev, &(VkCommandBufferAllocateInfo){ S(COMMAND_BUFFER_ALLOCATE_INFO), .commandPool = cp, .commandBufferCount = 1 }, &c));
    CK(vkCreateFence(dev, &(VkFenceCreateInfo){ S(FENCE_CREATE_INFO) }, NULL, &f));
    for (uint32_t k = 0; k < LOOPS; k++) {
        Img t = img(Z, Z, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, COLOR);
        VkFramebuffer fb = framebuffer(th_rp, 1, &t.v, Z, Z);
        VkPipeline p = pipe_new(&(Pipe){ VSFS(full, solid), .topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, .rp = th_rp, .colors = 1 });
        Buf out = buf(Z * Z * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        CK(vkBeginCommandBuffer(c, &(VkCommandBufferBeginInfo){ S(COMMAND_BUFFER_BEGIN_INFO) }));
        rp_begin(c, th_rp, fb, Z, Z, 1, &(VkClearValue){ 0 });
        bind(c, p, 0);
        push(c, (float[8]){ 0, 0, 0, 0, id / 255.f, k / 255.f, 1, 1 });
        vkCmdDraw(c, 3, 1, 0, 0);
        rp_end(c);
        img_to_buf(c, t.i, COLOR, Z, Z, out);
        CK(vkEndCommandBuffer(c));
        AcquireSRWLockExclusive(&qlock);
        CK(vkQueueSubmit(queue, 1, &(VkSubmitInfo){ S(SUBMIT_INFO), .commandBufferCount = 1, .pCommandBuffers = &c }, f));
        ReleaseSRWLockExclusive(&qlock);
        CK(vkWaitForFences(dev, 1, &f, 1, UINT64_MAX));
        CK(vkResetFences(dev, 1, &f));
        for (int i = 0; i < Z * Z; i++) bad += ((uint32_t *)out.p)[i] != (0xffff0000u | k << 8 | id);
        CK(vkResetCommandPool(dev, cp, 0));
        vkDestroyPipeline(dev, p, NULL); vkDestroyFramebuffer(dev, fb, NULL); unimg(t); unbuf(out);
    }
    vkDestroyFence(dev, f, NULL); vkDestroyCommandPool(dev, cp, NULL);
    return bad;
}
static int t_threads(void)
{
    HANDLE h[4];
    unsigned bad = 0;
    th_rp = simple_pass(VK_FORMAT_R8G8B8A8_UNORM, 1);
    for (uintptr_t i = 0; i < 4; i++) h[i] = CreateThread(NULL, 0, th_main, (void *)(i + 1), 0, NULL);
    WaitForMultipleObjects(4, h, TRUE, INFINITE);
    for (int i = 0; i < 4; i++) { DWORD r; GetExitCodeThread(h[i], &r); bad += r; CloseHandle(h[i]); }
    vkDestroyRenderPass(dev, th_rp, NULL);
    return result("threads: 4 threads, 100 pipelines and frames", bad);
}

/* ---- window: resize, minimize, blit to the swapchain like the game ---- */
static int t_resize(void)
{
    static const int size[][2] = { { 1280, 720 }, { 1920, 1080 }, { 801, 603 }, { 320, 240 }, { 1920, 1080 } };
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc = { .lpfnWndProc = DefWindowProcW, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"apr_vk_resize" };
    RegisterClassW(&wc);
    HWND wnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, wc.lpszClassName, L"APR V3DV", WS_POPUP, 0, 0, 640, 480, NULL, NULL, wc.hInstance, NULL);
    ShowWindow(wnd, SW_SHOWNOACTIVATE);
    VkSurfaceKHR surf;
    CK(vkCreateWin32SurfaceKHR(inst, &(VkWin32SurfaceCreateInfoKHR){ S(WIN32_SURFACE_CREATE_INFO_KHR), .hinstance = wc.hInstance, .hwnd = wnd }, NULL, &surf));
    Img src = img(64, 64, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, COLOR);
    VkSemaphore acq, done[8]; const VkSemaphoreCreateInfo si = { S(SEMAPHORE_CREATE_INFO) };
    CK(vkCreateSemaphore(dev, &si, NULL, &acq));
    for (int i = 0; i < 8; i++) CK(vkCreateSemaphore(dev, &si, NULL, &done[i]));
    VkSwapchainKHR sc = VK_NULL_HANDLE; VkImage im[8];
    unsigned bad = 0;
    for (unsigned k = 0; k < N_OF(size); k++) {
        const int w = size[k][0], h = size[k][1];
        uint32_t i, n = 8;
        SetWindowPos(wnd, NULL, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        if (sc) {                                                /* the old swapchain must report the change */
            CK(vkQueueWaitIdle(queue));
            VkFence f; CK(vkCreateFence(dev, &(VkFenceCreateInfo){ S(FENCE_CREATE_INFO) }, NULL, &f));
            const VkResult r = vkAcquireNextImageKHR(dev, sc, 5000000000ull, VK_NULL_HANDLE, f, &i);
            if (r != VK_SUBOPTIMAL_KHR && r != VK_ERROR_OUT_OF_DATE_KHR) { printf("     acquire after resize: %d\n", r); bad++; }
            if (r >= 0) CK(vkWaitForFences(dev, 1, &f, 1, UINT64_MAX));
            vkDestroyFence(dev, f, NULL);
            vkDestroySwapchainKHR(dev, sc, NULL);
        }
        VkSurfaceCapabilitiesKHR cap;
        CK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, surf, &cap));
        bad += cap.currentExtent.width != (uint32_t)w || cap.currentExtent.height != (uint32_t)h;
        CK(vkCreateSwapchainKHR(dev, &(VkSwapchainCreateInfoKHR){ S(SWAPCHAIN_CREATE_INFO_KHR), .surface = surf, .minImageCount = 3,
            .imageFormat = VK_FORMAT_B8G8R8A8_UNORM, .imageExtent = { w, h }, .imageArrayLayers = 1, .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT,
            .preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR, .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, .presentMode = VK_PRESENT_MODE_FIFO_KHR }, NULL, &sc));
        CK(vkGetSwapchainImagesKHR(dev, sc, &n, im));
        const uint32_t col = 40 * (k + 1);
        for (int fr = 0; fr < 8; fr++) {
            if (fr == 6 && k == 1) ShowWindow(wnd, SW_SHOWMINNOACTIVE);
            VkResult r = vkAcquireNextImageKHR(dev, sc, 5000000000ull, acq, VK_NULL_HANDLE, &i);
            if (r < 0) { printf("     acquire: %d\n", r); bad++; break; }
            begin();
            barrier(src.i, COLOR, VK_IMAGE_LAYOUT_UNDEFINED, DST);
            vkCmdClearColorImage(cmd, src.i, DST, &(VkClearColorValue){ .float32 = { col / 255.f, 0, 1, 1 } }, 1, &(VkImageSubresourceRange){ COLOR, 0, 1, 0, 1 });
            barrier(src.i, COLOR, DST, SRC);
            barrier(im[i], COLOR, VK_IMAGE_LAYOUT_UNDEFINED, DST);
            const VkImageBlit bl = { { COLOR, 0, 0, 1 }, { { 0, 64, 0 }, { 64, 0, 1 } }, { COLOR, 0, 0, 1 }, { { 0 }, { w, h, 1 } } };      /* flipped, as in the game */
            vkCmdBlitImage(cmd, src.i, SRC, im[i], DST, 1, &bl, VK_FILTER_NEAREST);
            barrier(im[i], COLOR, DST, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
            CK(vkEndCommandBuffer(cmd));
            CK(vkQueueSubmit(queue, 1, &(VkSubmitInfo){ S(SUBMIT_INFO), .waitSemaphoreCount = 1, .pWaitSemaphores = &acq,
                .pWaitDstStageMask = &(VkPipelineStageFlags){ VK_PIPELINE_STAGE_TRANSFER_BIT }, .commandBufferCount = 1, .pCommandBuffers = &cmd,
                .signalSemaphoreCount = 1, .pSignalSemaphores = &done[i] }, VK_NULL_HANDLE));
            r = vkQueuePresentKHR(queue, &(VkPresentInfoKHR){ S(PRESENT_INFO_KHR), .waitSemaphoreCount = 1, .pWaitSemaphores = &done[i], .swapchainCount = 1, .pSwapchains = &sc, .pImageIndices = &i });
            if (r < 0) { printf("     present: %d\n", r); bad++; }
            CK(vkQueueWaitIdle(queue));
            CK(vkResetCommandPool(dev, pool, 0));
            MSG m;
            while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        }
        if (k == 1) { ShowWindow(wnd, SW_SHOWNOACTIVATE); continue; }
        Sleep(120);
        HDC dc = GetDC(wnd);
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
            const COLORREF c = GetPixel(dc, x * (w - 1) / 7, y * (h - 1) / 7);
            if (c != RGB(col, 0, 255) && bad++ < 3) printf("     %dx%d pixel %d,%d is %06lx\n", w, h, x * (w - 1) / 7, y * (h - 1) / 7, c);
        }
        ReleaseDC(wnd, dc);
    }
    CK(vkDeviceWaitIdle(dev));
    vkDestroySwapchainKHR(dev, sc, NULL);
    vkDestroySemaphore(dev, acq, NULL);
    for (int i = 0; i < 8; i++) vkDestroySemaphore(dev, done[i], NULL);
    vkDestroySurfaceKHR(inst, surf, NULL); DestroyWindow(wnd); unimg(src);
    return result("resize: 5 window sizes, minimize, blit to the swapchain", bad);
}

/* ---- cutouts: discard with depth writes, in random order, against a CPU reference ---- */
enum { CUT_W = 512, CUT_H = 256, CUT_DRAWS = 800 };
static uint32_t rnd_state;
static uint32_t rnd(uint32_t n) { rnd_state = rnd_state * 1664525 + 1013904223; return (uint32_t)((uint64_t)(rnd_state >> 4) * n >> 28); }
static int t_cutout(void)
{
    VkAttachmentDescription2 a[2] = {
        { S(ATTACHMENT_DESCRIPTION_2), .format = VK_FORMAT_R8G8B8A8_UNORM, .samples = 1, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
          .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .finalLayout = SRC },
        { S(ATTACHMENT_DESCRIPTION_2), .format = VK_FORMAT_D32_SFLOAT, .samples = 1, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
          .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL } };
    const VkAttachmentReference2 rc = { S(ATTACHMENT_REFERENCE_2), .attachment = 0, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .aspectMask = COLOR };
    const VkAttachmentReference2 rz = { S(ATTACHMENT_REFERENCE_2), .attachment = 1, .layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, .aspectMask = DEPTH };
    const VkSubpassDescription2 s = { S(SUBPASS_DESCRIPTION_2), .colorAttachmentCount = 1, .pColorAttachments = &rc, .pDepthStencilAttachment = &rz };
    VkRenderPass rp;
    CK(vkCreateRenderPass2(dev, &(VkRenderPassCreateInfo2){ S(RENDER_PASS_CREATE_INFO_2), .attachmentCount = 2, .pAttachments = a, .subpassCount = 1, .pSubpasses = &s }, NULL, &rp));
    Img col = img(CUT_W, CUT_H, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, COLOR);
    Img dep = img(CUT_W, CUT_H, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, DEPTH);
    VkFramebuffer fb = framebuffer(rp, 2, (VkImageView[]){ col.v, dep.v }, CUT_W, CUT_H);
    Buf out = buf(CUT_W * CUT_H * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    float *z = malloc(CUT_W * CUT_H * 4);
    uint32_t *ref = malloc(CUT_W * CUT_H * 4), *got = malloc(CUT_W * CUT_H * 4);
    unsigned bad = 0, skipped = 0;
    for (int rev = 0; rev < 2; rev++) {
        Pipe p = { VSFS(slope, solid), .topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, .rp = rp, .colors = 1, .ztest = 1, .zwrite = 1,
            .zop = rev ? VK_COMPARE_OP_GREATER_OR_EQUAL : VK_COMPARE_OP_LESS_OR_EQUAL };
        VkPipeline solid = pipe_new(&p);
        p.fs = fs_cutout; p.fn = sizeof(fs_cutout);
        VkPipeline cut = pipe_new(&p);
        for (uint32_t seed = 1; seed <= 6; seed++) {
            rnd_state = seed * 7919;
            for (int i = 0; i < CUT_W * CUT_H; i++) { z[i] = !rev; ref[i] = 0; }
            begin();
            rp_begin(cmd, rp, fb, CUT_W, CUT_H, 2, (VkClearValue[]){ { .color = { { 0 } } }, { .depthStencil = { !rev, 0 } } });
            for (int i = 1; i <= CUT_DRAWS; i++) {
                const int holes = rnd(4) != 0, big = rnd(8) == 0, cell = 1 << rnd(5), odd = rnd(2);
                const int w = 1 + rnd(big ? CUT_W : 90), h = 1 + rnd(big ? CUT_H : 90), x0 = rnd(CUT_W - w + 1), y0 = rnd(CUT_H - h + 1);
                const float z0 = .1f + rnd(8000) / 10000.f, sl = rnd(2) ? (rnd(2000) - 1000.f) / 12000.f : 0;
                const float v[8] = { z0, cell, odd, sl, (i & 255) / 255.f, (i >> 8) / 255.f, 1, 1 };
                bind(cmd, holes ? cut : solid, 0);
                push(cmd, v);
                vkCmdSetScissor(cmd, 0, 1, &(VkRect2D){ { x0, y0 }, { w, h } });
                vkCmdDraw(cmd, 3, 1, 0, 0);
                for (int y = y0; y < y0 + h; y++) for (int x = x0; x < x0 + w; x++) {
                    if (holes && (((x / cell) ^ (y / cell)) & 1) == odd) continue;
                    const float n = z0 + sl * (x + .5f) / CUT_W;
                    const int k = y * CUT_W + x;
                    if (fabsf(n - z[k]) < 1e-5f) ref[k] |= 1u << 31;      /* too close to call */
                    if (rev ? n >= z[k] : n <= z[k]) { z[k] = n; ref[k] = (ref[k] & 1u << 31) | 0xff0000u | i; }
                }
            }
            rp_end(cmd);
            barrier(col.i, COLOR, SRC, SRC);
            img_to_buf(cmd, col.i, COLOR, CUT_W, CUT_H, out);
            host_barrier();
            submit();
            memcpy(got, out.p, CUT_W * CUT_H * 4);
            for (int i = 0; i < CUT_W * CUT_H; i++)
                if (ref[i] >> 31) skipped++; else bad += (got[i] & 0xffffff) != ref[i];
        }
        /* Cutouts behind a wall and in front of it: the first should be much cheaper. */
        double ms[2];
        for (int front = 0; front < 2; front++) {
            begin();
            rp_begin(cmd, rp, fb, CUT_W, CUT_H, 2, (VkClearValue[]){ { .color = { { 0 } } }, { .depthStencil = { !rev, 0 } } });
            bind(cmd, solid, 0);
            push(cmd, (float[8]){ .5f, 1, 0, 0, 1, 1, 1, 1 });
            vkCmdDraw(cmd, 3, 1, 0, 0);
            bind(cmd, cut, 0);
            for (int i = 0; i < 2000; i++) {
                const float d = .1f + .2f * i / 2000;
                push(cmd, (float[8]){ front == rev ? .5f + d : .5f - d, 4, 0, 0, 0, 1, 0, 1 });
                vkCmdDraw(cmd, 3, 1, 0, 0);
            }
            rp_end(cmd);
            ms[front] = submit();
        }
        printf("     2000 full-screen cutouts: hidden %.2f ms, visible %.2f ms\n", ms[0], ms[1]);
        vkDestroyPipeline(dev, solid, NULL); vkDestroyPipeline(dev, cut, NULL);
    }
    free(z); free(ref); free(got); unbuf(out);
    vkDestroyFramebuffer(dev, fb, NULL); vkDestroyRenderPass(dev, rp, NULL); unimg(col); unimg(dep);
    if (skipped > CUT_W * CUT_H / 10) bad++;       /* the reference must decide nearly everything */
    return result("cutouts: 12 scenes of 800 overlapping draws with discard and depth writes", bad);
}
/* ---- vkCmdClear*Image followed by a pass that loads the image ---- */
static int t_clears(void)
{
    enum { CW = 200, CH = 120 };
    const VkAttachmentDescription2 a[2] = {
        { S(ATTACHMENT_DESCRIPTION_2), .format = VK_FORMAT_R8G8B8A8_UNORM, .samples = 1, .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
          .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .initialLayout = VK_IMAGE_LAYOUT_GENERAL, .finalLayout = VK_IMAGE_LAYOUT_GENERAL },
        { S(ATTACHMENT_DESCRIPTION_2), .format = VK_FORMAT_D32_SFLOAT, .samples = 1, .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
          .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .initialLayout = VK_IMAGE_LAYOUT_GENERAL, .finalLayout = VK_IMAGE_LAYOUT_GENERAL } };
    const VkAttachmentReference2 rc = { S(ATTACHMENT_REFERENCE_2), .attachment = 0, .layout = VK_IMAGE_LAYOUT_GENERAL, .aspectMask = COLOR };
    const VkAttachmentReference2 rz = { S(ATTACHMENT_REFERENCE_2), .attachment = 1, .layout = VK_IMAGE_LAYOUT_GENERAL, .aspectMask = DEPTH };
    VkRenderPass rp[2];
    for (int k = 0; k < 2; k++)
        CK(vkCreateRenderPass2(dev, &(VkRenderPassCreateInfo2){ S(RENDER_PASS_CREATE_INFO_2), .attachmentCount = 1 + k, .pAttachments = a, .subpassCount = 1,
            .pSubpasses = &(VkSubpassDescription2){ S(SUBPASS_DESCRIPTION_2), .colorAttachmentCount = 1, .pColorAttachments = &rc,
                .pDepthStencilAttachment = k ? &rz : NULL } }, NULL, &rp[k]));
    Img col = img(CW, CH, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, COLOR);
    Img dep = img(CW, CH, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, DEPTH);
    VkFramebuffer fb[2] = { framebuffer(rp[0], 1, &col.v, CW, CH), framebuffer(rp[1], 2, (VkImageView[]){ col.v, dep.v }, CW, CH) };
    Pipe pi = { VSFS(slope, solid), .topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, .colors = 1, .rp = rp[1], .ztest = 1, .zwrite = 1, .zop = VK_COMPARE_OP_LESS };
    VkPipeline p = pipe_new(&pi);
    Buf out = buf(CW * CH * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT), mid = buf(CW * CH * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    const VkImageLayout G = VK_IMAGE_LAYOUT_GENERAL;
    const VkImageSubresourceRange rco = { COLOR, 0, 1, 0, 1 }, rde = { DEPTH, 0, 1, 0, 1 };
    const VkMemoryBarrier all = { S(MEMORY_BARRIER), .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT };
#define SYNC() vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &all, 0, NULL, 0, NULL)
#define CLEARC(r, g, b) vkCmdClearColorImage(cmd, col.i, G, &(VkClearColorValue){ { r, g, b, 1 } }, 1, &rco)
#define CLEARZ(z) vkCmdClearDepthStencilImage(cmd, dep.i, G, &(VkClearDepthStencilValue){ z, 0 }, 1, &rde)
    /* Cases: plain | buffer copy between | image copied between | pass over the left half | cleared twice |
     * depth loaded by the second pass | depth cleared after it was drawn */
    unsigned bad = 0;
    for (int k = 0; k < 7; k++) {
        memset(out.p, 0x55, CW * CH * 4); memset(mid.p, 0x55, CW * CH * 4);
        begin();
        barrier(col.i, COLOR, VK_IMAGE_LAYOUT_UNDEFINED, G); barrier(dep.i, DEPTH, VK_IMAGE_LAYOUT_UNDEFINED, G);
        if (k == 4) { CLEARC(0, 1, 0); SYNC(); }
        CLEARC(1, 0, 0); CLEARZ(.5f);
        SYNC();
        if (k == 1) { vkCmdCopyBuffer(cmd, mid.b, out.b, 1, &(VkBufferCopy){ 0, 0, 1024 }); SYNC(); }
        if (k == 2) { const VkBufferImageCopy r = copy_region(COLOR, 0, 0, CW, CH); vkCmdCopyImageToBuffer(cmd, col.i, G, mid.b, 1, &r); SYNC(); }
        if (k == 5) { rp_begin(cmd, rp[0], fb[0], CW, CH, 0, NULL); rp_end(cmd); SYNC(); }
        if (k == 6) {
            rp_begin(cmd, rp[1], fb[1], CW, CH, 0, NULL);
            bind(cmd, p, 0); push(cmd, (float[8]){ .1f, 1, 0, 0, 1, 0, 1, 1 }); vkCmdDraw(cmd, 3, 1, 0, 0);
            rp_end(cmd); SYNC();
            CLEARZ(.5f); SYNC();
        }
        rp_begin(cmd, rp[1], fb[1], k == 3 ? CW / 2 : CW, CH, 0, NULL);
        bind(cmd, p, 0);
        push(cmd, (float[8]){ .7f, 1, 0, 0, 0, 1, 1, 1 }); vkCmdDraw(cmd, 3, 1, 0, 0);                 /* behind the clear value: hidden */
        vkCmdSetScissor(cmd, 0, 1, &(VkRect2D){ { 0, 0 }, { 50, CH } });
        push(cmd, (float[8]){ .3f, 1, 0, 0, 0, 0, 1, 1 }); vkCmdDraw(cmd, 3, 1, 0, 0);                 /* blue in the left quarter */
        rp_end(cmd);
        SYNC();
        { const VkBufferImageCopy r = copy_region(COLOR, 0, 0, CW, CH); vkCmdCopyImageToBuffer(cmd, col.i, G, out.b, 1, &r); }
        host_barrier();
        submit();
        unsigned wrong = 0;
        for (int i = 0; i < CW * CH; i++) {
            const uint32_t rest = k == 6 ? 0xffff00ff : 0xff0000ff;
            wrong += ((uint32_t *)out.p)[i] != (i % CW < 50 ? 0xffff0000 : rest);
            if (k == 2) wrong += ((uint32_t *)mid.p)[i] != 0xff0000ff;
        }
        if (wrong) printf("     clear case %d: %u wrong\n", k, wrong);
        bad += wrong;
    }
#undef SYNC
#undef CLEARC
#undef CLEARZ
    vkDestroyPipeline(dev, p, NULL); unbuf(out); unbuf(mid);
    for (int k = 0; k < 2; k++) { vkDestroyFramebuffer(dev, fb[k], NULL); vkDestroyRenderPass(dev, rp[k], NULL); }
    unimg(col); unimg(dep);
    return result("clears: image clears before passes that load, 7 cases", bad);
}

/* ---- BC4 to BC7: decoded values against an independent decoder, and raw copies ---- */
static const int bc_w4[16] = { 0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64 };
static unsigned bits(const uint8_t *b, int at, int n)
{
    unsigned v = 0;
    for (int i = 0; i < n; i++) v |= (unsigned)(b[(at + i) / 8] >> ((at + i) % 8) & 1) << i;
    return v;
}
static float half(unsigned h)
{
    const int e = h >> 10 & 31, m = h & 1023;
    const float v = e ? ldexpf(1024 + m, e - 25) : ldexpf(m, -24);
    return h & 0x8000 ? -v : v;
}
static float bc4_ref(const uint8_t *b, int texel, int is_signed)
{
    const int k = bits(b, 16 + texel * 3, 3);
    float a, c, lo = is_signed ? -1 : 0;
    if (is_signed) { a = (int8_t)b[0] < -127 ? -127 : (int8_t)b[0]; c = (int8_t)b[1] < -127 ? -127 : (int8_t)b[1]; a /= 127; c /= 127; }
    else { a = b[0] / 255.f; c = b[1] / 255.f; }
    const int six = is_signed ? (int8_t)b[0] > (int8_t)b[1] : b[0] > b[1];
    if (k == 0) return a;
    if (k == 1) return c;
    if (six) return ((8 - k) * a + (k - 1) * c) / 7;
    return k == 6 ? lo : k == 7 ? 1 : ((6 - k) * a + (k - 1) * c) / 5;
}
/* Only BC7 mode 6 and BC6H mode 11: one subset, 4-bit indices that start at bit 65. */
static void bc67_ref(const uint8_t *b, int texel, VkFormat f, float out[4])
{
    const int k = texel ? bits(b, 64 + texel * 4, 4) : bits(b, 65, 3), w = bc_w4[k];
    if (f == VK_FORMAT_BC7_UNORM_BLOCK || f == VK_FORMAT_BC7_SRGB_BLOCK) {
        for (int c = 0; c < 4; c++) {
            const int e0 = bits(b, 7 + c * 14, 7) << 1 | bits(b, 63, 1), e1 = bits(b, 14 + c * 14, 7) << 1 | bits(b, 64, 1);
            float v = (((64 - w) * e0 + w * e1 + 32) >> 6) / 255.f;
            if (f == VK_FORMAT_BC7_SRGB_BLOCK && c < 3) v = v <= .04045f ? v / 12.92f : powf((v + .055f) / 1.055f, 2.4f);
            out[c] = v;
        }
        return;
    }
    for (int c = 0; c < 3; c++) {
        int e[2] = { bits(b, 5 + c * 10, 10), bits(b, 35 + c * 10, 10) };
        for (int i = 0; i < 2; i++) {
            if (f == VK_FORMAT_BC6H_UFLOAT_BLOCK) e[i] = e[i] == 0 ? 0 : e[i] == 1023 ? 0xffff : ((e[i] << 16) + 0x8000) >> 10;
            else {
                const int s = e[i] & 512 ? e[i] - 1024 : e[i], a = abs(s), q = a == 0 ? 0 : a >= 511 ? 0x7fff : ((a << 15) + 0x4000) >> 9;
                e[i] = s < 0 ? -q : q;
            }
        }
        const int v = ((64 - w) * e[0] + w * e[1] + 32) >> 6;
        if (f == VK_FORMAT_BC6H_UFLOAT_BLOCK) out[c] = half(v * 31 >> 6);
        else out[c] = v < 0 ? -half(-v * 31 >> 5) : half(v * 31 >> 5);
    }
    out[3] = 1;
}
/* BC1 to BC3, which V3D decodes itself. */
static void bc123_ref(const uint8_t *b, int texel, int kind, float out[4])
{
    const uint8_t *c = kind == 1 ? b : b + 8;
    const unsigned q[2] = { c[0] | c[1] << 8, c[2] | c[3] << 8 }, k = bits(c, 32 + texel * 2, 2);
    float e[4][4] = { { 0 } };
    for (int i = 0; i < 2; i++) { e[i][0] = (q[i] >> 11) / 31.f; e[i][1] = (q[i] >> 5 & 63) / 63.f; e[i][2] = (q[i] & 31) / 31.f; }
    const int four = kind != 1 || q[0] > q[1];
    for (int i = 0; i < 3; i++) { e[2][i] = four ? (2 * e[0][i] + e[1][i]) / 3 : (e[0][i] + e[1][i]) / 2; e[3][i] = four ? (e[0][i] + 2 * e[1][i]) / 3 : 0; }
    for (int i = 0; i < 3; i++) out[i] = e[k][i];
    out[3] = kind == 1 ? (four || k != 3) : kind == 2 ? bits(b, texel * 4, 4) / 15.f : bc4_ref(b, texel, 0);
}
static void bc_image_copy(Img i, Buf b, uint32_t level, uint32_t layer, uint32_t w, uint32_t h, uint32_t row, VkDeviceSize off, int to_image)
{
    VkBufferImageCopy r = copy_region(COLOR, level, layer, w, h);
    r.bufferOffset = off; r.bufferRowLength = row;
    if (to_image) vkCmdCopyBufferToImage(cmd, b.b, i.i, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
    else vkCmdCopyImageToBuffer(cmd, i.i, VK_IMAGE_LAYOUT_GENERAL, b.b, 1, &r);
}
static int t_bc(void)
{
    static const struct { VkFormat f; const char *n; } fm[] = { { VK_FORMAT_BC4_UNORM_BLOCK, "BC4 unorm" }, { VK_FORMAT_BC4_SNORM_BLOCK, "BC4 snorm" },
        { VK_FORMAT_BC5_UNORM_BLOCK, "BC5 unorm" }, { VK_FORMAT_BC5_SNORM_BLOCK, "BC5 snorm" }, { VK_FORMAT_BC6H_UFLOAT_BLOCK, "BC6H ufloat" },
        { VK_FORMAT_BC6H_SFLOAT_BLOCK, "BC6H sfloat" }, { VK_FORMAT_BC7_UNORM_BLOCK, "BC7 unorm" }, { VK_FORMAT_BC7_SRGB_BLOCK, "BC7 srgb" },
        { VK_FORMAT_BC1_RGBA_UNORM_BLOCK, "BC1" }, { VK_FORMAT_BC2_UNORM_BLOCK, "BC2" }, { VK_FORMAT_BC3_UNORM_BLOCK, "BC3" } };
    const VkImageUsageFlags u = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    enum { SZ = 64, N0 = 256, N1 = 64, CAP = 65536 };
    VkPhysicalDeviceFeatures2 q = { S(PHYSICAL_DEVICE_FEATURES_2) };
    vkGetPhysicalDeviceFeatures2(gpu, &q);
    if (!q.features.textureCompressionBC) { puts("SKIP bc: textureCompressionBC not reported"); return 0; }
    for (int f = VK_FORMAT_BC1_RGB_UNORM_BLOCK; f <= VK_FORMAT_BC7_SRGB_BLOCK; f++) {
        const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
            VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
        VkFormatProperties p;
        vkGetPhysicalDeviceFormatProperties(gpu, f, &p);
        if ((p.optimalTilingFeatures & need) != need) { printf("FAIL bc: format %d lacks features\n", f); return 1; }
    }
    int fail = 0;
    Buf src = buf(CAP, VK_BUFFER_USAGE_TRANSFER_SRC_BIT), back = buf(CAP, VK_BUFFER_USAGE_TRANSFER_DST_BIT), out = buf(SZ * SZ * 16, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    Img rt = img(SZ, SZ, VK_FORMAT_R32G32B32A32_SFLOAT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, COLOR);
    VkRenderPass rp = simple_pass(VK_FORMAT_R32G32B32A32_SFLOAT, 1);
    VkFramebuffer fb = framebuffer(rp, 1, &rt.v, SZ, SZ);
    Pipe pi = { VSFS(full, mip), .topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, .rp = rp, .colors = 1 };
    VkPipeline p = pipe_new(&pi);
    VkSampler smp;
    CK(vkCreateSampler(dev, &(VkSamplerCreateInfo){ S(SAMPLER_CREATE_INFO), .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST, .maxLod = 8 }, NULL, &smp));
    uint8_t *data = src.p;
    for (unsigned k = 0; k < N_OF(fm); k++) {
        const int size = k < 2 || k == 8 ? 8 : 16;
        unsigned bad = 0, raw = 0;
        rnd_state = 77 + k;
        for (int i = 0; i < CAP; i++) data[i] = rnd(256);
        for (int i = 0; k >= 4 && k < 8 && i < CAP; i += 16) {
            if (k >= 6) data[i] = (data[i] & 0x80) | 0x40; else data[i] = (data[i] & 0xe0) | 3;
        }
        Img t = img_ex(SZ, SZ, fm[k].f, u, 2, 1);
        const VkDescriptorSet d = set_new();
        set_image(d, 1, smp, t.v);
        begin();
        barrier_ex(t.i, 0, 2, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        bc_image_copy(t, src, 0, 0, SZ, SZ, 0, 0, 1);
        bc_image_copy(t, src, 1, 0, SZ / 2, SZ / 2, 0, N0 * size, 1);
        barrier_ex(t.i, 0, 2, 1, VK_IMAGE_LAYOUT_GENERAL, READ);
        submit();
        for (int level = 0; level < 2; level++) {
            begin();
            rp_begin(cmd, rp, fb, SZ, SZ, 1, &(VkClearValue){ 0 });
            bind(cmd, p, d);
            push(cmd, (float[8]){ 0, level });
            vkCmdDraw(cmd, 3, 1, 0, 0);
            rp_end(cmd);
            img_to_buf(cmd, rt.i, COLOR, SZ, SZ, out);
            host_barrier();
            submit();
            const float *o = out.p;
            for (int y = 0; y < SZ; y++) for (int x = 0; x < SZ; x++, o += 4) {
                const int tx = x >> level, ty = y >> level, in = (ty & 3) * 4 + (tx & 3);
                const uint8_t *b = data + (level ? N0 * size : 0) + ((ty / 4) * (SZ >> level) / 4 + tx / 4) * size;
                float w[4] = { 0, 0, 0, 1 };
                if (k < 4) { w[0] = bc4_ref(b, in, k & 1); if (k >= 2) w[1] = bc4_ref(b + 8, in, k & 1); }
                else if (k < 8) bc67_ref(b, in, fm[k].f, w);
                else bc123_ref(b, in, k - 7, w);
                for (int c = 0; c < 4; c++) {
                    const float tol = k == 4 || k == 5 ? .002f * fabsf(w[c]) + 1e-6f : k >= 8 ? .02f : .0085f;      /* BC1-BC3 interpolation is not exactly defined */
                    if (!(fabsf(o[c] - w[c]) <= tol) && ++bad <= 3) printf("     %s level %d %d,%d.%d is %g, expected %g\n", fm[k].n, level, x, y, c, o[c], w[c]);
                }
            }
        }
        /* Raw blocks: back from both levels, then a part through a second image. */
        Img t2 = img_ex(SZ, SZ, fm[k].f, u, 1, 1);
        memset(back.p, 0, CAP);
        begin();
        barrier_ex(t.i, 0, 2, 1, READ, VK_IMAGE_LAYOUT_GENERAL);
        barrier_ex(t2.i, 0, 1, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        bc_image_copy(t, back, 0, 0, SZ, SZ, 0, 0, 0);
        bc_image_copy(t, back, 1, 0, SZ / 2, SZ / 2, 0, N0 * size, 0);
        bc_image_copy(t2, src, 0, 0, SZ, SZ, 0, 8192, 1);
        barrier_ex(t2.i, 0, 1, 1, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
        vkCmdCopyImage(cmd, t.i, VK_IMAGE_LAYOUT_GENERAL, t2.i, VK_IMAGE_LAYOUT_GENERAL, 1, &(VkImageCopy){ .srcSubresource = { COLOR, 0, 0, 1 }, .srcOffset = { 16, 8, 0 },
            .dstSubresource = { COLOR, 0, 0, 1 }, .dstOffset = { 4, 32, 0 }, .extent = { 32, 24, 1 } });
        barrier_ex(t2.i, 0, 1, 1, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
        bc_image_copy(t2, back, 0, 0, SZ, SZ, 0, 16384, 0);
        host_barrier();
        submit();
        raw += memcmp(back.p, data, (N0 + N1) * size) != 0;
        for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) {
            const int in = x >= 1 && x < 9 && y >= 8 && y < 14;
            const uint8_t *w = in ? data + ((y - 8 + 2) * 16 + x - 1 + 4) * size : data + 8192 + (y * 16 + x) * size;
            if (memcmp((uint8_t *)back.p + 16384 + (y * 16 + x) * size, w, size) && ++raw <= 4) printf("     %s image copy: block %d,%d is wrong\n", fm[k].n, x, y);
        }
        unimg(t2);
        /* A size that is not a multiple of 4, two layers, three levels, a padded buffer row. */
        Img n = img(4, 4, VK_FORMAT_R8_UNORM, VK_IMAGE_USAGE_TRANSFER_DST_BIT, COLOR);
        unimg(n);
        VkImage ni; VkDeviceMemory nm; VkMemoryRequirements mr;
        CK(vkCreateImage(dev, &(VkImageCreateInfo){ S(IMAGE_CREATE_INFO), .imageType = VK_IMAGE_TYPE_2D, .format = fm[k].f, .extent = { 37, 29, 1 }, .mipLevels = 3,
            .arrayLayers = 2, .samples = 1, .usage = u }, NULL, &ni));
        vkGetImageMemoryRequirements(dev, ni, &mr);
        nm = alloc(mr, 0);
        CK(vkBindImageMemory(dev, ni, nm, 0));
        memset(back.p, 0, CAP);
        begin();
        barrier_ex(ni, 0, 3, 2, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        for (int pass = 0; pass < 2; pass++) for (int a = 0; a < 2; a++) for (int l = 0; l < 3; l++)
            bc_image_copy((Img){ .i = ni }, pass ? back : src, l, a, 37 >> l, 29 >> l, 48, (a * 3 + l) * 4096, !pass);
        host_barrier();
        submit();
        for (int a = 0; a < 2; a++) for (int l = 0; l < 3; l++) for (int y = 0; y < ((29 >> l) + 3) / 4; y++) {
            const size_t at = (a * 3 + l) * 4096 + y * 12 * size;
            raw += memcmp((uint8_t *)back.p + at, data + at, ((37 >> l) + 3) / 4 * size) != 0;
        }
        vkDestroyImage(dev, ni, NULL); vkFreeMemory(dev, nm, NULL);
        unimg(t);
        printf("%s %s: %u wrong values, %u wrong raw copies\n", bad + raw ? "FAIL" : "PASS", fm[k].n, bad, raw);
        fail |= bad + raw != 0;
    }
    /* Copies between formats with equal blocks: BC3 is native, BC7 is not. */
    Img a = img_ex(SZ, SZ, VK_FORMAT_BC3_UNORM_BLOCK, u, 1, 1), b = img_ex(SZ, SZ, VK_FORMAT_BC7_UNORM_BLOCK, u, 1, 1), c = img_ex(SZ, SZ, VK_FORMAT_BC3_UNORM_BLOCK, u, 1, 1);
    const VkImageCopy whole = { .srcSubresource = { COLOR, 0, 0, 1 }, .dstSubresource = { COLOR, 0, 0, 1 }, .extent = { SZ, SZ, 1 } };
    memset(back.p, 0, CAP);
    begin();
    barrier_ex(a.i, 0, 1, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL); barrier_ex(b.i, 0, 1, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    barrier_ex(c.i, 0, 1, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    bc_image_copy(a, src, 0, 0, SZ, SZ, 0, 0, 1);
    barrier_ex(a.i, 0, 1, 1, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
    vkCmdCopyImage(cmd, a.i, VK_IMAGE_LAYOUT_GENERAL, b.i, VK_IMAGE_LAYOUT_GENERAL, 1, &whole);
    vkCmdCopyImage(cmd, b.i, VK_IMAGE_LAYOUT_GENERAL, c.i, VK_IMAGE_LAYOUT_GENERAL, 1, &whole);
    barrier_ex(c.i, 0, 1, 1, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
    bc_image_copy(c, back, 0, 0, SZ, SZ, 0, 0, 0);
    host_barrier();
    submit();
    fail |= result("BC3 to BC7 to BC3 image copies", memcmp(back.p, data, N0 * 16) != 0);
    unimg(a); unimg(b); unimg(c);
    /* Speed of a large upload. */
    Buf big = buf(2048 * 2048, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    for (int i = 0; i < 2048 * 2048; i++) ((uint8_t *)big.p)[i] = i & 15 ? rnd(256) : 0x40;
    Img l = img_ex(2048, 2048, VK_FORMAT_BC7_UNORM_BLOCK, u, 1, 1);
    begin();
    barrier_ex(l.i, 0, 1, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    bc_image_copy(l, big, 0, 0, 2048, 2048, 0, 0, 1);
    printf("     BC7 2048x2048 upload: %.0f ms\n", submit());
    unimg(l); unbuf(big);
    vkDestroySampler(dev, smp, NULL); vkDestroyPipeline(dev, p, NULL); vkDestroyFramebuffer(dev, fb, NULL); vkDestroyRenderPass(dev, rp, NULL);
    unimg(rt); unbuf(src); unbuf(back); unbuf(out);
    return fail;
}

/* ---- D24_UNORM_S8_UINT and D32_SFLOAT_S8_UINT against a model on the CPU ---- */
#define STENCIL VK_IMAGE_ASPECT_STENCIL_BIT
#define GEN VK_IMAGE_LAYOUT_GENERAL
typedef struct { VkFormat f; uint32_t w, h; Buf z, s, zr, sr; uint32_t *ez; uint8_t *es; } Ds;   /* uploads, read backs, expected values */

static uint32_t ds_z(VkFormat f, float z)
{
    union { float f; uint32_t u; } c = { z };
    return f == VK_FORMAT_D32_SFLOAT_S8_UINT ? c.u : (uint32_t)(z * 16777215.0 + .5);
}
static int ds_zbad(VkFormat f, uint32_t got, uint32_t want_)
{
    return f == VK_FORMAT_D32_SFLOAT_S8_UINT ? got != want_ : abs((int)(got & 0xffffff) - (int)want_) > 1;
}
static Img ds_img(VkFormat f, uint32_t w, uint32_t h, uint32_t mips, uint32_t layers, VkSampleCountFlagBits samples)
{
    Img i = { 0 };
    CK(vkCreateImage(dev, &(VkImageCreateInfo){ S(IMAGE_CREATE_INFO), .imageType = VK_IMAGE_TYPE_2D, .format = f, .extent = { w, h, 1 }, .mipLevels = mips,
        .arrayLayers = layers, .samples = samples, .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT }, NULL, &i.i));
    VkMemoryRequirements r;
    vkGetImageMemoryRequirements(dev, i.i, &r);
    i.m = alloc(r, 0);
    CK(vkBindImageMemory(dev, i.i, i.m, 0));
    CK(vkCreateImageView(dev, &(VkImageViewCreateInfo){ S(IMAGE_VIEW_CREATE_INFO), .image = i.i, .format = f, .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .subresourceRange = { DEPTH | STENCIL, 0, 1, 0, 1 } }, NULL, &i.v));
    return i;
}
static VkImageView ds_view(Img i, VkFormat f, VkImageAspectFlags asp)
{
    VkImageView v;
    CK(vkCreateImageView(dev, &(VkImageViewCreateInfo){ S(IMAGE_VIEW_CREATE_INFO), .image = i.i, .format = f, .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .subresourceRange = { asp, 0, 1, 0, 1 } }, NULL, &v));
    return v;
}
static void ds_sync(void)
{
    const VkMemoryBarrier all = { S(MEMORY_BARRIER), .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &all, 0, NULL, 0, NULL);
}
static void ds_random(Ds *d)
{
    for (uint32_t i = 0; i < d->w * d->h; i++) {
        ((uint32_t *)d->z.p)[i] = ds_z(d->f, rnd(65536) / 65536.f);
        ((uint8_t *)d->s.p)[i] = rnd(2) ? 5 | rnd(16) << 4 : rnd(256);
    }
}
/* Uploads a rectangle of both aspects and updates the expected values. */
static void ds_upload(Ds *d, Img i, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    VkBufferImageCopy r = { .bufferOffset = (y * d->w + x) * 4, .bufferRowLength = d->w, .bufferImageHeight = d->h, .imageSubresource = { DEPTH, 0, 0, 1 },
        .imageOffset = { x, y, 0 }, .imageExtent = { w, h, 1 } };
    vkCmdCopyBufferToImage(cmd, d->z.b, i.i, GEN, 1, &r);
    r.bufferOffset /= 4; r.imageSubresource.aspectMask = STENCIL;
    vkCmdCopyBufferToImage(cmd, d->s.b, i.i, GEN, 1, &r);
    ds_sync();
    for (uint32_t b = y; b < y + h; b++) for (uint32_t a = x; a < x + w; a++) {
        d->ez[b * d->w + a] = ((uint32_t *)d->z.p)[b * d->w + a];
        d->es[b * d->w + a] = ((uint8_t *)d->s.p)[b * d->w + a];
    }
}
/* Reads the image back, as a whole or from an offset, and submits. */
static unsigned ds_check(Ds *d, Img i, uint32_t x, uint32_t y, const char *what)
{
    const uint32_t n = d->w * d->h;
    memset(d->zr.p, 0x5a, n * 4); memset(d->sr.p, 0x5a, n);
    VkBufferImageCopy r = { .bufferRowLength = d->w, .bufferImageHeight = d->h, .bufferOffset = (y * d->w + x) * 4, .imageSubresource = { DEPTH, 0, 0, 1 },
        .imageOffset = { x, y, 0 }, .imageExtent = { d->w - x, d->h - y, 1 } };
    ds_sync();
    vkCmdCopyImageToBuffer(cmd, i.i, GEN, d->zr.b, 1, &r);
    r.bufferOffset /= 4; r.imageSubresource.aspectMask = STENCIL;
    vkCmdCopyImageToBuffer(cmd, i.i, GEN, d->sr.b, 1, &r);
    host_barrier();
    submit();
    unsigned zb = 0, sb = 0;
    for (uint32_t b = y; b < d->h; b++) for (uint32_t a = x; a < d->w; a++) {
        const uint32_t k = b * d->w + a;
        zb += ds_zbad(d->f, ((uint32_t *)d->zr.p)[k], d->ez[k]);
        sb += ((uint8_t *)d->sr.p)[k] != d->es[k];
    }
    if (zb + sb) printf("     %s %ux%u: %u depth and %u stencil values wrong\n", what, d->w, d->h, zb, sb);
    return zb + sb;
}
/* Attachments: 0 colour, 1 depth/stencil; with MSAA also 2 and 3, their resolves. */
static VkRenderPass ds_pass(VkFormat cf, VkFormat f, VkAttachmentLoadOp zl, VkAttachmentLoadOp sl, VkSampleCountFlagBits samples, int resolve)
{
    const VkAttachmentDescription2 a[4] = {
        { S(ATTACHMENT_DESCRIPTION_2), .format = cf, .samples = samples, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .finalLayout = GEN },
        { S(ATTACHMENT_DESCRIPTION_2), .format = f, .samples = samples, .loadOp = zl, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .stencilLoadOp = sl,
          .stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE, .initialLayout = GEN, .finalLayout = GEN },
        { S(ATTACHMENT_DESCRIPTION_2), .format = cf, .samples = 1, .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .finalLayout = GEN },
        { S(ATTACHMENT_DESCRIPTION_2), .format = f, .samples = 1, .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
          .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE, .finalLayout = GEN } };
    VkAttachmentReference2 r[4];
    for (int i = 0; i < 4; i++) r[i] = (VkAttachmentReference2){ S(ATTACHMENT_REFERENCE_2), .attachment = i, .layout = GEN, .aspectMask = i & 1 ? DEPTH | STENCIL : COLOR };
    const VkSubpassDescriptionDepthStencilResolve dr = { S(SUBPASS_DESCRIPTION_DEPTH_STENCIL_RESOLVE), .depthResolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT,
        .stencilResolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT, .pDepthStencilResolveAttachment = &r[3] };
    VkRenderPass p;
    CK(vkCreateRenderPass2(dev, &(VkRenderPassCreateInfo2){ S(RENDER_PASS_CREATE_INFO_2), .attachmentCount = resolve ? 4 : 2, .pAttachments = a, .subpassCount = 1,
        .pSubpasses = &(VkSubpassDescription2){ S(SUBPASS_DESCRIPTION_2), .pNext = resolve ? &dr : NULL, .colorAttachmentCount = 1, .pColorAttachments = &r[0],
            .pResolveAttachments = resolve ? &r[2] : NULL, .pDepthStencilAttachment = &r[1] } }, NULL, &p));
    return p;
}

static unsigned ds_transfers(Ds *d)
{
    unsigned bad = 0;
    const uint32_t w = d->w, h = d->h, n = w * h;
    const VkImageAspectFlags both = DEPTH | STENCIL;
    Img a = ds_img(d->f, w, h, 1, 1, 1), b = ds_img(d->f, w, h, 1, 1, 1);
    ds_random(d);
    begin(); barrier(a.i, both, VK_IMAGE_LAYOUT_UNDEFINED, GEN); barrier(b.i, both, VK_IMAGE_LAYOUT_UNDEFINED, GEN);
    ds_upload(d, a, 0, 0, w, h);
    bad += ds_check(d, a, 0, 0, "full upload");
    begin();
    vkCmdCopyImage(cmd, a.i, GEN, b.i, GEN, 1, &(VkImageCopy){ .srcSubresource = { both, 0, 0, 1 }, .dstSubresource = { both, 0, 0, 1 }, .extent = { w, h, 1 } });
    bad += ds_check(d, b, 0, 0, "image copy");
    ds_random(d);
    begin(); ds_upload(d, b, 5, 7, w - 9, h - 11);
    bad += ds_check(d, b, 0, 0, "partial upload");
    begin(); bad += ds_check(d, b, 8, 3, "partial read back");
    /* A piece of b over a moved place in b's copy. */
    begin();
    vkCmdCopyImage(cmd, b.i, GEN, a.i, GEN, 1, &(VkImageCopy){ .srcSubresource = { both, 0, 0, 1 }, .dstSubresource = { both, 0, 0, 1 }, .extent = { w, h, 1 } });
    ds_sync();
    vkCmdCopyImage(cmd, b.i, GEN, a.i, GEN, 1, &(VkImageCopy){ .srcSubresource = { both, 0, 0, 1 }, .srcOffset = { 3, 2, 0 }, .dstSubresource = { both, 0, 0, 1 },
        .dstOffset = { 1, 4, 0 }, .extent = { w - 6, h - 8, 1 } });
    uint32_t *z = malloc(n * 4); uint8_t *s = malloc(n);
    memcpy(z, d->ez, n * 4); memcpy(s, d->es, n);
    for (uint32_t y = 0; y < h - 8; y++) for (uint32_t x = 0; x < w - 6; x++) {
        d->ez[(y + 4) * w + x + 1] = z[(y + 2) * w + x + 3]; d->es[(y + 4) * w + x + 1] = s[(y + 2) * w + x + 3];
    }
    bad += ds_check(d, a, 0, 0, "moved copy");
    /* Mirrored blit of both aspects. */
    memcpy(z, d->ez, n * 4); memcpy(s, d->es, n);
    begin();
    vkCmdBlitImage(cmd, a.i, GEN, b.i, GEN, 1, &(VkImageBlit){ .srcSubresource = { both, 0, 0, 1 }, .srcOffsets = { { 0, 0, 0 }, { w, h, 1 } },
        .dstSubresource = { both, 0, 0, 1 }, .dstOffsets = { { w, 0, 0 }, { 0, h, 1 } } }, VK_FILTER_NEAREST);
    for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0; x < w; x++) { d->ez[y * w + x] = z[y * w + w - 1 - x]; d->es[y * w + x] = s[y * w + w - 1 - x]; }
    bad += ds_check(d, b, 0, 0, "mirrored blit");
    /* Clears of one aspect keep the other one. */
    for (int k = 0; k < 3; k++) {
        const VkImageAspectFlags asp = k == 0 ? DEPTH : k == 1 ? STENCIL : both;
        ds_random(d);
        begin(); ds_upload(d, a, 0, 0, w, h);
        vkCmdClearDepthStencilImage(cmd, a.i, GEN, &(VkClearDepthStencilValue){ .375f, 0xa7 }, 1, &(VkImageSubresourceRange){ asp, 0, 1, 0, 1 });
        for (uint32_t i = 0; i < n; i++) { if (asp & DEPTH) d->ez[i] = ds_z(d->f, .375f); if (asp & STENCIL) d->es[i] = 0xa7; }
        bad += ds_check(d, a, 0, 0, k == 0 ? "depth clear" : k == 1 ? "stencil clear" : "full clear");
    }
    free(z); free(s); unimg(a); unimg(b);
    return bad;
}

/* Every level and layer gets its own data, then all are read back. */
static unsigned ds_levels(VkFormat f)
{
    enum { LW = 130, LH = 70, LEVELS = 5, LAYERS = 3 };
    Img a = ds_img(f, LW, LH, LEVELS, LAYERS, 1);
    Buf src = buf(1 << 20, VK_BUFFER_USAGE_TRANSFER_SRC_BIT), dst = buf(1 << 20, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    VkBufferImageCopy r[LEVELS * LAYERS * 2]; uint32_t n = 0, at = 0;
    for (uint32_t l = 0; l < LEVELS; l++) for (uint32_t y = 0; y < LAYERS; y++) for (int k = 0; k < 2; k++) {
        const uint32_t w = LW >> l, h = LH >> l;
        r[n] = copy_region(k ? STENCIL : DEPTH, l, y, w, h); r[n++].bufferOffset = at;
        for (uint32_t i = 0; i < w * h; i++) if (k) ((uint8_t *)src.p)[at + i] = rnd(256); else ((uint32_t *)((char *)src.p + at))[i] = ds_z(f, rnd(65536) / 65536.f);
        at += (w * h * (k ? 1 : 4) + 3) & ~3u;
    }
    begin();
    const VkImageMemoryBarrier m = { S(IMAGE_MEMORY_BARRIER), .dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .newLayout = GEN, .image = a.i, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .subresourceRange = { DEPTH | STENCIL, 0, LEVELS, 0, LAYERS } };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &m);
    vkCmdCopyBufferToImage(cmd, src.b, a.i, GEN, n, r);
    ds_sync();
    vkCmdCopyImageToBuffer(cmd, a.i, GEN, dst.b, n, r);
    host_barrier(); submit();
    unsigned bad = 0;
    for (uint32_t k = 0; k < n; k++) for (uint32_t i = 0; i < r[k].imageExtent.width * r[k].imageExtent.height; i++) {
        const char *g = (char *)dst.p + r[k].bufferOffset, *e = (char *)src.p + r[k].bufferOffset;
        bad += r[k].imageSubresource.aspectMask == STENCIL ? g[i] != e[i] : ds_zbad(f, ((uint32_t *)g)[i], ((uint32_t *)e)[i]);
    }
    unimg(a); unbuf(src); unbuf(dst);
    return bad;
}

/* Loaded or cleared aspects, stencil and depth tests, all stencil operations' results stored. */
static unsigned ds_render(Ds *d)
{
    unsigned bad = 0;
    const uint32_t w = d->w, h = d->h, n = w * h;
    Img a = ds_img(d->f, w, h, 1, 1, 1), c = img(w, h, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, COLOR);
    VkImageView sv = ds_view(a, d->f, STENCIL);
    Buf out = buf(n * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    const float dz = .5f + 1.f / 262144;
    for (int k = 0; k < 4; k++) {
        const int zl = k & 1, sl = k >> 1;
        VkRenderPass rp = ds_pass(VK_FORMAT_R8G8B8A8_UNORM, d->f, zl ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR,
                                  sl ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR, 1, 0);
        /* An attachment ignores the view's aspects: once use the stencil-only view. */
        VkFramebuffer fb = framebuffer(rp, 2, (VkImageView[]){ c.v, k == 3 ? sv : a.v }, w, h);
        const Pipe pi = { VSFS(full, solid), .topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, .colors = 1, .rp = rp, .ztest = 1, .zwrite = 1, .zop = VK_COMPARE_OP_LESS,
            .stest = 1, .sop = { .failOp = VK_STENCIL_OP_KEEP, .passOp = VK_STENCIL_OP_INVERT, .depthFailOp = VK_STENCIL_OP_ZERO, .compareOp = VK_COMPARE_OP_EQUAL,
                                 .compareMask = 15, .writeMask = 255, .reference = 5 } };
        VkPipeline p = pipe_new(&pi);
        ds_random(d);
        begin(); barrier(a.i, DEPTH | STENCIL, VK_IMAGE_LAYOUT_UNDEFINED, GEN);
        ds_upload(d, a, 0, 0, w, h);
        rp_begin(cmd, rp, fb, w, h, 2, (VkClearValue[]){ { .color = { { 0, 0, 0, 1 } } }, { .depthStencil = { .75f, 0x25 } } });
        bind(cmd, p, 0); push(cmd, (float[8]){ dz, 0, 0, 0, 1, 0, 0, 1 });
        vkCmdDraw(cmd, 3, 1, 0, 0);
        rp_end(cmd); ds_sync();
        { const VkBufferImageCopy r = copy_region(COLOR, 0, 0, w, h); vkCmdCopyImageToBuffer(cmd, c.i, GEN, out.b, 1, &r); }
        uint32_t *ec = malloc(n * 4);
        for (uint32_t i = 0; i < n; i++) {
            const int nearer = !zl || d->ez[i] > ds_z(d->f, .5f);          /* stored values are multiples of 1/65536 */
            if (!zl) d->ez[i] = ds_z(d->f, .75f);
            if (!sl) d->es[i] = 0x25;
            ec[i] = 0xff000000;
            if ((d->es[i] & 15) != 5) continue;
            d->es[i] = nearer ? ~d->es[i] : 0;
            if (nearer) { d->ez[i] = ds_z(d->f, dz); ec[i] = 0xff0000ff; }
        }
        bad += ds_check(d, a, 0, 0, k == 0 ? "pass, both cleared" : k == 1 ? "pass, depth loaded" : k == 2 ? "pass, stencil loaded" : "pass, both loaded");
        unsigned cb = 0;
        for (uint32_t i = 0; i < n; i++) cb += ((uint32_t *)out.p)[i] != ec[i];
        if (cb) printf("     pass %d %ux%u: %u pixels wrong\n", k, w, h, cb);
        bad += cb;
        free(ec);
        vkDestroyPipeline(dev, p, NULL); vkDestroyFramebuffer(dev, fb, NULL); vkDestroyRenderPass(dev, rp, NULL);
    }
    /* Both aspects read in a shader. */
    Img t = img(w, h, VK_FORMAT_R32G32B32A32_UINT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, COLOR);
    Buf tb = buf(n * 16, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    VkImageView zv = ds_view(a, d->f, DEPTH);
    VkRenderPass rp = simple_pass(VK_FORMAT_R32G32B32A32_UINT, 1);
    VkFramebuffer fb = framebuffer(rp, 1, &t.v, w, h);
    const Pipe pi = { VSFS(full, dstex), .topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, .colors = 1, .rp = rp };
    VkPipeline p = pipe_new(&pi);
    VkSampler smp;
    CK(vkCreateSampler(dev, &(VkSamplerCreateInfo){ S(SAMPLER_CREATE_INFO) }, NULL, &smp));
    VkDescriptorSet ds = set_new();
    set_image(ds, 1, smp, sv); set_image(ds, 2, smp, zv);
    begin(); barrier(a.i, DEPTH | STENCIL, GEN, READ);
    rp_begin(cmd, rp, fb, w, h, 1, &(VkClearValue){ 0 });
    bind(cmd, p, ds); push(cmd, (float[8]){ 0 }); vkCmdDraw(cmd, 3, 1, 0, 0);
    rp_end(cmd);
    img_to_buf(cmd, t.i, COLOR, w, h, tb);
    host_barrier(); submit();
    unsigned zb = 0, sb = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t *g = (uint32_t *)tb.p + i * 4;
        union { uint32_t u; float f; } v = { g[0] };
        zb += ds_zbad(d->f, ds_z(d->f, v.f), d->ez[i]); sb += g[1] != d->es[i];
    }
    if (zb + sb) printf("     sampling %ux%u: %u depth and %u stencil values wrong\n", w, h, zb, sb);
    bad += zb + sb;
    vkDestroySampler(dev, smp, NULL); vkDestroyPipeline(dev, p, NULL); vkDestroyFramebuffer(dev, fb, NULL); vkDestroyRenderPass(dev, rp, NULL);
    vkDestroyImageView(dev, sv, NULL); vkDestroyImageView(dev, zv, NULL);
    unimg(a); unimg(c); unimg(t); unbuf(out); unbuf(tb);
    return bad;
}

/* 4 samples: stored by one pass, loaded by the next, resolved at its end. */
static unsigned ds_msaa(Ds *d)
{
    const uint32_t w = d->w, h = d->h, n = w * h;
    const VkFormat cf = VK_FORMAT_R8G8B8A8_UNORM;
    Img a = ds_img(d->f, w, h, 1, 1, 4), r1 = ds_img(d->f, w, h, 1, 1, 1), c1 = img(w, h, cf, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, COLOR), c = { 0 };
    CK(vkCreateImage(dev, &(VkImageCreateInfo){ S(IMAGE_CREATE_INFO), .imageType = VK_IMAGE_TYPE_2D, .format = cf, .extent = { w, h, 1 }, .mipLevels = 1, .arrayLayers = 1,
        .samples = 4, .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT }, NULL, &c.i));
    VkMemoryRequirements mr;
    vkGetImageMemoryRequirements(dev, c.i, &mr);
    c.m = alloc(mr, 0);
    CK(vkBindImageMemory(dev, c.i, c.m, 0));
    c.v = ds_view(c, cf, COLOR);
    VkRenderPass rp[2] = { ds_pass(cf, d->f, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_LOAD_OP_CLEAR, 4, 0), ds_pass(cf, d->f, VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_LOAD_OP_LOAD, 4, 1) };
    const VkImageView v[4] = { c.v, a.v, c1.v, r1.v };
    VkFramebuffer fb[2] = { framebuffer(rp[0], 2, v, w, h), framebuffer(rp[1], 4, v, w, h) };
    Pipe pi = { VSFS(full, solid), .topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, .colors = 1, .rp = rp[0], .ztest = 1, .zwrite = 1, .zop = VK_COMPARE_OP_ALWAYS, .stest = 1, .samples = 4,
        .sop = { .passOp = VK_STENCIL_OP_REPLACE, .compareOp = VK_COMPARE_OP_ALWAYS, .compareMask = 255, .writeMask = 255, .reference = 7 } };
    VkPipeline p[2] = { pipe_new(&pi) };
    pi.rp = rp[1]; pi.zop = VK_COMPARE_OP_GREATER; pi.zwrite = 0; pi.sop.compareOp = VK_COMPARE_OP_EQUAL; pi.sop.passOp = VK_STENCIL_OP_INCREMENT_AND_WRAP;
    p[1] = pipe_new(&pi);
    Buf out = buf(n * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    begin(); barrier(a.i, DEPTH | STENCIL, VK_IMAGE_LAYOUT_UNDEFINED, GEN);
    rp_begin(cmd, rp[0], fb[0], w, h, 2, (VkClearValue[]){ { 0 }, { .depthStencil = { .5f, 1 } } });
    vkCmdSetScissor(cmd, 0, 1, &(VkRect2D){ { 0, 0 }, { w / 2, h } });
    bind(cmd, p[0], 0); push(cmd, (float[8]){ .25f, 0, 0, 0, 0, 1, 0, 1 }); vkCmdDraw(cmd, 3, 1, 0, 0);
    rp_end(cmd); ds_sync();
    rp_begin(cmd, rp[1], fb[1], w, h, 2, (VkClearValue[]){ { .color = { { 0, 0, 1, 1 } } }, { 0 } });
    bind(cmd, p[1], 0); push(cmd, (float[8]){ .375f, 0, 0, 0, 1, 0, 0, 1 }); vkCmdDraw(cmd, 3, 1, 0, 0);
    rp_end(cmd); ds_sync();
    { const VkBufferImageCopy r = copy_region(COLOR, 0, 0, w, h); vkCmdCopyImageToBuffer(cmd, c1.i, GEN, out.b, 1, &r); }
    for (uint32_t i = 0; i < n; i++) { const int left = i % w < w / 2; d->ez[i] = ds_z(d->f, left ? .25f : .5f); d->es[i] = left ? 8 : 1; }
    unsigned bad = ds_check(d, r1, 0, 0, "4x MSAA resolve"), cb = 0;
    for (uint32_t i = 0; i < n; i++) cb += ((uint32_t *)out.p)[i] != (i % w < w / 2 ? 0xff0000ff : 0xffff0000);
    if (cb) printf("     4x MSAA %ux%u: %u pixels wrong\n", w, h, cb);
    for (int i = 0; i < 2; i++) { vkDestroyPipeline(dev, p[i], NULL); vkDestroyFramebuffer(dev, fb[i], NULL); vkDestroyRenderPass(dev, rp[i], NULL); }
    unimg(a); unimg(r1); unimg(c); unimg(c1); unbuf(out);
    return bad + cb;
}

static int t_ds(void)
{
    static const struct { VkFormat f; const char *n; } fm[] = { { VK_FORMAT_D24_UNORM_S8_UINT, "D24S8" }, { VK_FORMAT_D32_SFLOAT_S8_UINT, "D32S8" } };
    static const uint32_t size[][2] = { { 200, 120 }, { 37, 21 }, { 701, 333 } };
    int fail = 0;
    rnd_state = 77;
    for (unsigned k = 0; k < N_OF(fm); k++) {
        unsigned bad[4] = { 0 };
        for (unsigned i = 0; i < N_OF(size); i++) {
            const uint32_t n = size[i][0] * size[i][1];
            Ds d = { .f = fm[k].f, .w = size[i][0], .h = size[i][1], .z = buf(n * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT), .s = buf(n, VK_BUFFER_USAGE_TRANSFER_SRC_BIT),
                .zr = buf(n * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT), .sr = buf(n, VK_BUFFER_USAGE_TRANSFER_DST_BIT), .ez = malloc(n * 4), .es = malloc(n) };
            bad[0] += ds_transfers(&d); bad[1] += ds_render(&d); bad[2] += ds_msaa(&d);
            unbuf(d.z); unbuf(d.s); unbuf(d.zr); unbuf(d.sr); free(d.ez); free(d.es);
        }
        bad[3] = ds_levels(fm[k].f);
        static const char *what[] = { "copies, blits and clears", "tests, load/clear mixes and sampling", "4x MSAA store, load and resolve", "5 mip levels in 3 layers" };
        for (int j = 0; j < 4; j++) { char s[80]; snprintf(s, sizeof(s), "%s: %s", fm[k].n, what[j]); fail |= result(s, bad[j]); }
    }
    return fail;
}

/* ---- pieces of very wide R8 images, the way Blender fills its text texture ---- */
static int t_rows(void)
{
    VkPhysicalDeviceProperties2 pr = { S(PHYSICAL_DEVICE_PROPERTIES_2) };
    vkGetPhysicalDeviceProperties2(gpu, &pr);
    const uint32_t w = pr.properties.limits.maxImageDimension2D;
    Buf src = buf(w * 3, VK_BUFFER_USAGE_TRANSFER_SRC_BIT), dst = buf(w * 3, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    unsigned bad = 0;
    rnd_state = 5;
    for (uint32_t i = 0; i < w * 3; i++) ((uint8_t *)src.p)[i] = rnd(256);
    for (uint32_t h = 1; h <= 3; h++) {
        Img a = img(w, h, VK_FORMAT_R8_UNORM, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, COLOR);
        memset(dst.p, 0, w * 3);
        begin(); barrier(a.i, COLOR, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0, n; x < w; x += n) {
            n = 1 + rnd(900);
            if (n > w - x) n = w - x;
            VkBufferImageCopy r = copy_region(COLOR, 0, 0, n, 1);
            r.bufferOffset = y * w + x; r.imageOffset = (VkOffset3D){ x, y, 0 };
            vkCmdCopyBufferToImage(cmd, src.b, a.i, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
            barrier(a.i, COLOR, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
        }
        const VkBufferImageCopy all = copy_region(COLOR, 0, 0, w, h);
        vkCmdCopyImageToBuffer(cmd, a.i, VK_IMAGE_LAYOUT_GENERAL, dst.b, 1, &all);
        host_barrier(); submit();
        for (uint32_t i = 0; i < w * h; i++) bad += ((uint8_t *)dst.p)[i] != ((uint8_t *)src.p)[i];
        unimg(a);
    }
    unbuf(src); unbuf(dst);
    return result("rows: odd pieces of 1 to 3 rows of the widest R8 image", bad);
}

int main(int argc, char **argv)
{
    char dll[MAX_PATH];
    int fail = open_instance(argc, argv, dll);
    if (fail) return fail;
    vkGetPhysicalDeviceFeatures2(gpu, &f_10);
    if (want(argc, argv, "caps")) fail |= t_caps();
    /* Enable what the game enables, and only if the driver reports it. */
    const VkPhysicalDeviceFeatures f10 = { .multiDrawIndirect = f_10.features.multiDrawIndirect, .drawIndirectFirstInstance = f_10.features.drawIndirectFirstInstance,
        .samplerAnisotropy = f_10.features.samplerAnisotropy, .textureCompressionBC = f_10.features.textureCompressionBC, .fillModeNonSolid = f_10.features.fillModeNonSolid };
    f_11 = (VkPhysicalDeviceVulkan11Features){ S(PHYSICAL_DEVICE_VULKAN_1_1_FEATURES), .pNext = &f_12, .shaderDrawParameters = f_11.shaderDrawParameters };
    f_12 = (VkPhysicalDeviceVulkan12Features){ S(PHYSICAL_DEVICE_VULKAN_1_2_FEATURES), .pNext = &f_div, .timelineSemaphore = f_12.timelineSemaphore, .hostQueryReset = f_12.hostQueryReset };
    f_div.vertexAttributeInstanceRateZeroDivisor = 0;
    open_device(&f_multi, &f10, N_OF(exts), exts);
    layouts_init();
    if (want(argc, argv, "transfer")) fail |= t_transfer();
    if (want(argc, argv, "vertex")) fail |= t_vertex();
    if (want(argc, argv, "params")) fail |= t_params();
    if (want(argc, argv, "texel")) fail |= t_texel();
    if (want(argc, argv, "mip")) fail |= t_mip();
    if (want(argc, argv, "oit")) fail |= t_oit();
    if (want(argc, argv, "cutout")) fail |= t_cutout();
    if (want(argc, argv, "clears")) fail |= t_clears();
    if (want(argc, argv, "bc")) fail |= t_bc();
    if (want(argc, argv, "ds")) fail |= t_ds();
    if (want(argc, argv, "rows")) fail |= t_rows();
    if (want(argc, argv, "sync")) fail |= t_sync();
    if (want(argc, argv, "threads")) fail |= t_threads();
    if (want(argc, argv, "resize")) fail |= t_resize();
    if (!apr_no_d3d()) fail = 1;
    layouts_fini();
    vkDestroyCommandPool(dev, pool, NULL);
    vkDestroyDevice(dev, NULL);
    vkDestroyInstance(inst, NULL);
    puts(fail ? "RESULT FAIL" : "RESULT PASS");
    return fail ? 7 : 0;
}
