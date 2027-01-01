/* Feature tests for apr_v3dv.dll: compute, tiled copies, textured scene with depth
 * and blending, long command lists, Win32 swapchain.
 *   vk_features --apr-manifest FILE [compute|arrays|copy|scene|chain|window ...]
 * SPDX-License-Identifier: MIT */
#define EXTRA_FUNCS(X) X(GetPhysicalDeviceFeatures2)
#include "vk_common.h"
#include "shaders_spv.h"
#include "mc_spv.h"

/* ---- compute ---- */
static int t_compute(void)
{
    enum { N = 65536 };
    Buf b = buf(N * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    uint32_t *d = b.p;
    for (uint32_t i = 0; i < N; i++) d[i] = i ^ 0x5a5a;
    VkDescriptorSetLayout sl; VkPipelineLayout pl; VkPipeline p; VkDescriptorPool dp; VkDescriptorSet ds;
    VkDescriptorSetLayoutBinding bind = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
    CK(vkCreateDescriptorSetLayout(dev, &(VkDescriptorSetLayoutCreateInfo){ S(DESCRIPTOR_SET_LAYOUT_CREATE_INFO), .bindingCount = 1, .pBindings = &bind }, NULL, &sl));
    CK(vkCreatePipelineLayout(dev, &(VkPipelineLayoutCreateInfo){ S(PIPELINE_LAYOUT_CREATE_INFO), .setLayoutCount = 1, .pSetLayouts = &sl }, NULL, &pl));
    VkShaderModule m = module(spv_comp, sizeof(spv_comp));
    CK(vkCreateComputePipelines(dev, NULL, 1, &(VkComputePipelineCreateInfo){ S(COMPUTE_PIPELINE_CREATE_INFO), .layout = pl,
        .stage = { S(PIPELINE_SHADER_STAGE_CREATE_INFO), .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = m, .pName = "main" } }, NULL, &p));
    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 };
    CK(vkCreateDescriptorPool(dev, &(VkDescriptorPoolCreateInfo){ S(DESCRIPTOR_POOL_CREATE_INFO), .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &ps }, NULL, &dp));
    CK(vkAllocateDescriptorSets(dev, &(VkDescriptorSetAllocateInfo){ S(DESCRIPTOR_SET_ALLOCATE_INFO), .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &sl }, &ds));
    vkUpdateDescriptorSets(dev, 1, &(VkWriteDescriptorSet){ S(WRITE_DESCRIPTOR_SET), .dstSet = ds, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &(VkDescriptorBufferInfo){ b.b, 0, VK_WHOLE_SIZE } }, 0, NULL);
    begin();
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
    vkCmdDispatch(cmd, N / 64, 1, 1);
    host_barrier();
    double ms = submit();
    unsigned bad = 0;
    for (uint32_t i = 0; i < N; i++) bad += d[i] != (i ^ 0x5a5a) * 3 + i;
    vkDestroyDescriptorPool(dev, dp, NULL); vkDestroyPipeline(dev, p, NULL); vkDestroyShaderModule(dev, m, NULL);
    vkDestroyPipelineLayout(dev, pl, NULL); vkDestroyDescriptorSetLayout(dev, sl, NULL); unbuf(b);
    printf("%s compute: %u invocations, %u wrong, %.2f ms\n", bad ? "FAIL" : "PASS", N, bad, ms);
    return bad != 0;
}

/* ---- arrays of descriptors, dynamic index ---- */
static int t_arrays(void)
{
    VkPhysicalDeviceFeatures2 q = { S(PHYSICAL_DEVICE_FEATURES_2) };
    vkGetPhysicalDeviceFeatures2(gpu, &q);
    if (!q.features.shaderStorageBufferArrayDynamicIndexing) { puts("SKIP arrays: not reported by the driver"); return 0; }
    enum { G = VK_IMAGE_LAYOUT_GENERAL };
    Buf sb[4], ub[4], out = buf(4 * 64 * 6 * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT), st = buf(256, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    Buf back = buf(4 * 256, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    Img tx[6], im[4];
    for (uint32_t k = 0; k < 4; k++) {
        sb[k] = buf((130 + k) * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT); ub[k] = buf(256, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        for (uint32_t i = 0; i < 130 + k; i++) ((uint32_t *)sb[k].p)[i] = i < 64 ? k * 7000 + i * 3 : 0;
        for (uint32_t i = 0; i < 64; i++) ((uint32_t *)ub[k].p)[i] = k * 500 + i;
        im[k] = img(8, 8, VK_FORMAT_R32_UINT, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
        for (uint32_t i = 0; i < 64; i++) ((uint32_t *)st.p)[i] = k * 100 + i;
        begin(); upload(im[k], st, 8, 8, G); submit();
    }
    for (uint32_t k = 0; k < 6; k++) {
        tx[k] = img(8, 1, VK_FORMAT_R8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
        for (uint32_t i = 0; i < 8; i++) ((uint8_t *)st.p)[i] = k * 20 + i + 3;
        begin(); upload(tx[k], st, 8, 1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL); submit();
    }
    VkSampler smp; VkDescriptorSetLayout sl; VkPipelineLayout pl; VkPipeline p; VkDescriptorPool dp; VkDescriptorSet ds;
    CK(vkCreateSampler(dev, &(VkSamplerCreateInfo){ S(SAMPLER_CREATE_INFO) }, NULL, &smp));
    static const VkDescriptorType ty[5] = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER };
    static const uint32_t cn[5] = { 4, 4, 6, 4, 1 };
    VkDescriptorSetLayoutBinding b[5]; VkDescriptorPoolSize ps[5];
    for (uint32_t i = 0; i < 5; i++) {
        b[i] = (VkDescriptorSetLayoutBinding){ i, ty[i], cn[i], VK_SHADER_STAGE_COMPUTE_BIT, NULL };
        ps[i] = (VkDescriptorPoolSize){ ty[i], cn[i] };
    }
    CK(vkCreateDescriptorSetLayout(dev, &(VkDescriptorSetLayoutCreateInfo){ S(DESCRIPTOR_SET_LAYOUT_CREATE_INFO), .bindingCount = 5, .pBindings = b }, NULL, &sl));
    const VkPushConstantRange pr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 32 };
    CK(vkCreatePipelineLayout(dev, &(VkPipelineLayoutCreateInfo){ S(PIPELINE_LAYOUT_CREATE_INFO), .setLayoutCount = 1, .pSetLayouts = &sl,
        .pushConstantRangeCount = 1, .pPushConstantRanges = &pr }, NULL, &pl));
    VkShaderModule m = module(cs_arrays, sizeof(cs_arrays));
    CK(vkCreateComputePipelines(dev, NULL, 1, &(VkComputePipelineCreateInfo){ S(COMPUTE_PIPELINE_CREATE_INFO), .layout = pl,
        .stage = { S(PIPELINE_SHADER_STAGE_CREATE_INFO), .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = m, .pName = "main" } }, NULL, &p));
    CK(vkCreateDescriptorPool(dev, &(VkDescriptorPoolCreateInfo){ S(DESCRIPTOR_POOL_CREATE_INFO), .maxSets = 1, .poolSizeCount = 5, .pPoolSizes = ps }, NULL, &dp));
    CK(vkAllocateDescriptorSets(dev, &(VkDescriptorSetAllocateInfo){ S(DESCRIPTOR_SET_ALLOCATE_INFO), .descriptorPool = dp, .descriptorSetCount = 1, .pSetLayouts = &sl }, &ds));
    for (uint32_t i = 0; i < 5; i++) for (uint32_t k = 0; k < cn[i]; k++) {
        const VkDescriptorBufferInfo bi = { i == 0 ? sb[k].b : i == 1 ? ub[k].b : out.b, 0, VK_WHOLE_SIZE };
        const VkDescriptorImageInfo ii = { smp, i == 2 ? tx[k].v : im[k & 3].v, i == 2 ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : G };
        vkUpdateDescriptorSets(dev, 1, &(VkWriteDescriptorSet){ S(WRITE_DESCRIPTOR_SET), .dstSet = ds, .dstBinding = i, .dstArrayElement = k,
            .descriptorCount = 1, .descriptorType = ty[i], .pBufferInfo = &bi, .pImageInfo = &ii }, 0, NULL);
    }
    for (int k = 0; k < 4; k++) {
        begin();
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
        vkCmdPushConstants(cmd, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 32, (float[8]){ k });
        vkCmdDispatch(cmd, 1, 1, 1);
        host_barrier();
        submit();
    }
    begin();
    for (int k = 0; k < 4; k++) {
        VkBufferImageCopy rg = region(8, 8);
        rg.bufferOffset = k * 256;
        vkCmdCopyImageToBuffer(cmd, im[k].i, G, back.b, 1, &rg);
    }
    host_barrier();
    submit();
    unsigned bad = 0;
    const uint32_t *o = out.p;
    for (uint32_t k = 0; k < 4; k++) {
        for (uint32_t i = 0; i < 64; i++, o += 6) {
            const uint32_t want[6] = { k * 7000 + i * 3, ((k + 1) & 3) * 500 + i, (k + 1) * 20 + (i & 7) + 3, (k + 2) * 20 + (i & 7) + 3,
                (3 - k) * 100 + i + (3 - k < k ? 1000 : 0), 130 + k };
            for (int c = 0; c < 6; c++) if (o[c] != want[c] && ++bad < 8) printf("     k %u i %u value %d is %u, expected %u\n", k, i, c, o[c], want[c]);
            bad += ((uint32_t *)back.p)[k * 64 + i] != k * 100 + i + 1000;
            bad += ((uint32_t *)sb[(k + 2) & 3].p)[64 + i] != k * 7000 + i * 3 + 5;
        }
        bad += ((uint32_t *)sb[k].p)[128] != 64;
    }
    vkDestroyDescriptorPool(dev, dp, NULL); vkDestroyPipeline(dev, p, NULL); vkDestroyShaderModule(dev, m, NULL); vkDestroySampler(dev, smp, NULL);
    vkDestroyPipelineLayout(dev, pl, NULL); vkDestroyDescriptorSetLayout(dev, sl, NULL);
    for (int k = 0; k < 4; k++) { unbuf(sb[k]); unbuf(ub[k]); unimg(im[k]); }
    for (int k = 0; k < 6; k++) unimg(tx[k]);
    unbuf(out); unbuf(st); unbuf(back);
    printf("%s arrays: dynamic index into 4 SSBOs, 4 UBOs, 6 textures, 4 images, %u wrong\n", bad ? "FAIL" : "PASS", bad);
    return bad != 0;
}

/* ---- linear -> tiled -> linear ---- */
static int t_copy(void)
{
    static const struct { uint32_t w, h; VkFormat f; unsigned cpp; } c[] = {
        { 5, 7, VK_FORMAT_R8G8B8A8_UNORM, 4 }, { 64, 64, VK_FORMAT_R8G8B8A8_UNORM, 4 }, { 300, 200, VK_FORMAT_R8G8B8A8_UNORM, 4 },
        { 1024, 1024, VK_FORMAT_R8G8B8A8_UNORM, 4 }, { 300, 200, VK_FORMAT_R8_UNORM, 1 }, { 300, 200, VK_FORMAT_R16G16_SFLOAT, 4 },
        { 130, 77, VK_FORMAT_R16G16B16A16_UINT, 8 }, { 1920, 1080, VK_FORMAT_B8G8R8A8_UNORM, 4 } };
    int fail = 0;
    for (unsigned k = 0; k < sizeof(c) / sizeof(c[0]); k++) {
        const size_t n = (size_t)c[k].w * c[k].h * c[k].cpp;
        Buf a = buf(n, VK_BUFFER_USAGE_TRANSFER_SRC_BIT), b = buf(n + 64, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        Img t = img(c[k].w, c[k].h, c[k].f, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
        uint8_t *src = malloc(n), *dst = malloc(n + 64);
        uint32_t x = 12345 + k;
        for (size_t i = 0; i < n; i++) { x = x * 1103515245 + 12345; src[i] = (x >> 16) & (c[k].f == VK_FORMAT_R16G16_SFLOAT ? 0x3b : 0xff); }
        memcpy(a.p, src, n); memset(b.p, 0xcd, n + 64);
        VkBufferImageCopy r = region(c[k].w, c[k].h);
        begin();
        upload(t, a, c[k].w, c[k].h, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        vkCmdCopyImageToBuffer(cmd, t.i, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, b.b, 1, &r);
        host_barrier();
        double ms = submit();
        memcpy(dst, b.p, n + 64);
        size_t bad = 0;
        for (size_t i = 0; i < n; i++) bad += src[i] != dst[i];
        for (size_t i = n; i < n + 64; i++) bad += dst[i] != 0xcd;
        printf("%s copy %ux%u format %d: %zu wrong bytes, %.2f ms\n", bad ? "FAIL" : "PASS", c[k].w, c[k].h, c[k].f, bad, ms);
        fail |= bad != 0;
        free(src); free(dst); unbuf(a); unbuf(b); unimg(t);
    }
    return fail;
}

/* ---- drawing ---- */
typedef struct { float offset[4], color[4]; } Push;
static struct {
    Buf geom, ubo, staging;
    Img tex[2], depth;
    VkSampler smp;
    VkDescriptorSetLayout sl; VkPipelineLayout pl; VkPipeline p; VkDescriptorPool dp; VkDescriptorSet ds[2];
} r;

static void draw_init(VkFormat fmt)
{
    /* Quad -0.5..0.5 with uv 0..1, then indices. */
    static const float v[] = { -.5f, -.5f, 0, 0, 0,  .5f, -.5f, 0, 1, 0,  .5f, .5f, 0, 1, 1,  -.5f, .5f, 0, 0, 1 };
    static const uint16_t idx[] = { 0, 1, 2, 2, 3, 0 };
    static const uint32_t texels[2][4] = { { 0xff0000ff, 0xff00ff00, 0xffff0000, 0xffffffff },   /* red green / blue white */
                                           { ~0u, ~0u, ~0u, ~0u } };
    static const float one[4] = { 1, 1, 1, 1 };
    r.geom = buf(256, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    memcpy(r.geom.p, v, sizeof(v)); memcpy((char *)r.geom.p + 128, idx, sizeof(idx));
    r.ubo = buf(16, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    memcpy(r.ubo.p, one, 16);
    r.staging = buf(16, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    const VkImageUsageFlags u = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    for (int i = 0; i < 2; i++) {
        memcpy(r.staging.p, texels[i], 16);
        r.tex[i] = img(2, 2, VK_FORMAT_R8G8B8A8_UNORM, u, VK_IMAGE_ASPECT_COLOR_BIT);
        begin();
        upload(r.tex[i], r.staging, 2, 2, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        submit();
    }
    r.depth = img(W, H, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    CK(vkCreateSampler(dev, &(VkSamplerCreateInfo){ S(SAMPLER_CREATE_INFO) }, NULL, &r.smp));
    VkDescriptorSetLayoutBinding b[2] = { { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, NULL },
        { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL } };
    CK(vkCreateDescriptorSetLayout(dev, &(VkDescriptorSetLayoutCreateInfo){ S(DESCRIPTOR_SET_LAYOUT_CREATE_INFO), .bindingCount = 2, .pBindings = b }, NULL, &r.sl));
    VkPushConstantRange pr = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Push) };
    CK(vkCreatePipelineLayout(dev, &(VkPipelineLayoutCreateInfo){ S(PIPELINE_LAYOUT_CREATE_INFO), .setLayoutCount = 1, .pSetLayouts = &r.sl,
        .pushConstantRangeCount = 1, .pPushConstantRanges = &pr }, NULL, &r.pl));
    VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2 }, { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 } };
    CK(vkCreateDescriptorPool(dev, &(VkDescriptorPoolCreateInfo){ S(DESCRIPTOR_POOL_CREATE_INFO), .maxSets = 2, .poolSizeCount = 2, .pPoolSizes = ps }, NULL, &r.dp));
    VkDescriptorSetLayout two[2] = { r.sl, r.sl };
    CK(vkAllocateDescriptorSets(dev, &(VkDescriptorSetAllocateInfo){ S(DESCRIPTOR_SET_ALLOCATE_INFO), .descriptorPool = r.dp, .descriptorSetCount = 2,
        .pSetLayouts = two }, r.ds));
    for (int i = 0; i < 2; i++) {
        VkWriteDescriptorSet w[2] = {
            { S(WRITE_DESCRIPTOR_SET), .dstSet = r.ds[i], .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
              .pBufferInfo = &(VkDescriptorBufferInfo){ r.ubo.b, 0, 16 } },
            { S(WRITE_DESCRIPTOR_SET), .dstSet = r.ds[i], .dstBinding = 1, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
              .pImageInfo = &(VkDescriptorImageInfo){ r.smp, r.tex[i].v, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL } } };
        vkUpdateDescriptorSets(dev, 2, w, 0, NULL);
    }
    VkShaderModule vs = module(spv_vert, sizeof(spv_vert)), fs = module(spv_frag, sizeof(spv_frag));
    VkPipelineShaderStageCreateInfo st[2] = {
        { S(PIPELINE_SHADER_STAGE_CREATE_INFO), .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vs, .pName = "main" },
        { S(PIPELINE_SHADER_STAGE_CREATE_INFO), .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = fs, .pName = "main" } };
    VkVertexInputBindingDescription vb = { 0, 20, VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription va[2] = { { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0 }, { 1, 0, VK_FORMAT_R32G32_SFLOAT, 12 } };
    VkPipelineColorBlendAttachmentState ba = { VK_TRUE, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD,
        VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD, 15 };
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineRenderingCreateInfo ri = { S(PIPELINE_RENDERING_CREATE_INFO), .colorAttachmentCount = 1, .pColorAttachmentFormats = &fmt,
        .depthAttachmentFormat = VK_FORMAT_D32_SFLOAT };
    CK(vkCreateGraphicsPipelines(dev, NULL, 1, &(VkGraphicsPipelineCreateInfo){ S(GRAPHICS_PIPELINE_CREATE_INFO), .pNext = &ri, .stageCount = 2, .pStages = st,
        .pVertexInputState = &(VkPipelineVertexInputStateCreateInfo){ S(PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO), .vertexBindingDescriptionCount = 1,
            .pVertexBindingDescriptions = &vb, .vertexAttributeDescriptionCount = 2, .pVertexAttributeDescriptions = va },
        .pInputAssemblyState = &(VkPipelineInputAssemblyStateCreateInfo){ S(PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO), .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST },
        .pViewportState = &(VkPipelineViewportStateCreateInfo){ S(PIPELINE_VIEWPORT_STATE_CREATE_INFO), .viewportCount = 1, .scissorCount = 1 },
        .pRasterizationState = &(VkPipelineRasterizationStateCreateInfo){ S(PIPELINE_RASTERIZATION_STATE_CREATE_INFO), .lineWidth = 1 },
        .pMultisampleState = &(VkPipelineMultisampleStateCreateInfo){ S(PIPELINE_MULTISAMPLE_STATE_CREATE_INFO), .rasterizationSamples = 1 },
        .pDepthStencilState = &(VkPipelineDepthStencilStateCreateInfo){ S(PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO), .depthTestEnable = 1,
            .depthWriteEnable = 1, .depthCompareOp = VK_COMPARE_OP_LESS },
        .pColorBlendState = &(VkPipelineColorBlendStateCreateInfo){ S(PIPELINE_COLOR_BLEND_STATE_CREATE_INFO), .attachmentCount = 1, .pAttachments = &ba },
        .pDynamicState = &(VkPipelineDynamicStateCreateInfo){ S(PIPELINE_DYNAMIC_STATE_CREATE_INFO), .dynamicStateCount = 2, .pDynamicStates = dyn },
        .layout = r.pl }, NULL, &r.p));
    vkDestroyShaderModule(dev, vs, NULL); vkDestroyShaderModule(dev, fs, NULL);
}
static void draw_fini(void)
{
    vkDestroyPipeline(dev, r.p, NULL); vkDestroyDescriptorPool(dev, r.dp, NULL); vkDestroyPipelineLayout(dev, r.pl, NULL);
    vkDestroyDescriptorSetLayout(dev, r.sl, NULL); vkDestroySampler(dev, r.smp, NULL);
    unimg(r.tex[0]); unimg(r.tex[1]); unimg(r.depth); unbuf(r.geom); unbuf(r.ubo); unbuf(r.staging);
}
static float clear_r;
static void pass_begin(VkImageView view, uint32_t w, uint32_t h)
{
    barrier(r.depth.i, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
    VkRenderingAttachmentInfo ca = { S(RENDERING_ATTACHMENT_INFO), .imageView = view, .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .clearValue.color.float32 = { clear_r, 0, .25f, 1 } };
    VkRenderingAttachmentInfo da = { S(RENDERING_ATTACHMENT_INFO), .imageView = r.depth.v, .imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, .clearValue.depthStencil = { 1, 0 } };
    vkCmdBeginRendering(cmd, &(VkRenderingInfo){ S(RENDERING_INFO), .renderArea = { { 0, 0 }, { w, h } }, .layerCount = 1,
        .colorAttachmentCount = 1, .pColorAttachments = &ca, .pDepthAttachment = &da });
    vkCmdSetViewport(cmd, 0, 1, &(VkViewport){ 0, 0, w, h, 0, 1 });
    vkCmdSetScissor(cmd, 0, 1, &(VkRect2D){ { 0, 0 }, { w, h } });
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, r.p);
    VkDeviceSize zero = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &r.geom.b, &zero);
    vkCmdBindIndexBuffer(cmd, r.geom.b, 128, VK_INDEX_TYPE_UINT16);
}
static void tex_set(int i) { vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, r.pl, 0, 1, &r.ds[i], 0, NULL); }
static void quad(float x, float y, float z, float s, float cr, float cg, float cb, float ca)
{
    Push p = { { x, y, z, s }, { cr, cg, cb, ca } };
    vkCmdPushConstants(cmd, r.pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(p), &p);
    vkCmdDrawIndexed(cmd, 6, 1, 0, 0, 0);
}
static unsigned char *render_readback(const char *what, void (*draws)(void), Img t, Buf b)
{
    VkBufferImageCopy rg = region(W, H);
    double t0 = now();
    begin();
    barrier(t.i, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    pass_begin(t.v, W, H);
    draws();
    vkCmdEndRendering(cmd);
    barrier(t.i, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    vkCmdCopyImageToBuffer(cmd, t.i, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, b.b, 1, &rg);
    host_barrier();
    double rec = (now() - t0) * 1000, ms = submit();
    unsigned char *p = malloc(W * H * 4);
    memcpy(p, b.p, W * H * 4);
    printf("     %s: recorded in %.2f ms, executed in %.2f ms\n", what, rec, ms);
    return p;
}
static int px(const unsigned char *p, int x, int y, int cr, int cg, int cb)
{
    const unsigned char *q = p + 4 * (y * W + x);
    if (abs(q[0] - cr) <= 2 && abs(q[1] - cg) <= 2 && abs(q[2] - cb) <= 2) return 0;
    printf("     pixel %d,%d is %d,%d,%d, expected %d,%d,%d\n", x, y, q[0], q[1], q[2], cr, cg, cb);
    return 1;
}
#define NX(f) ((int)(((f) + 1) * W / 2))
#define NY(f) ((int)(((f) + 1) * H / 2))

static void scene_draws(void)
{
    tex_set(0);
    quad(0, 0, .5f, 1, 1, 1, 1, 1);             /* A: middle */
    quad(.5f, 0, .7f, 1, 1, 1, 1, 1);           /* B: right, behind A */
    quad(-.5f, 0, .3f, 1, 1, 1, 1, .5f);        /* C: left, half transparent, in front */
}
enum { CX = 200, CY = 150 };
static void chain_draws(void)
{
    tex_set(1);
    for (int i = 0; i < CX * CY; i++)
        quad((i % CX + .5f) * 2 / CX - 1, (i / CX + .5f) * 2 / CY - 1, .5f, 2.0f / CX, (i & 255) / 255.f, (i >> 8) / 255.f, .5f, 1);
}
static int t_draw(int chain)
{
    draw_init(VK_FORMAT_R8G8B8A8_UNORM);
    Img t = img(W, H, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    Buf b = buf(W * H * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    int bad = 0;
    if (!chain) {
        unsigned char *p = render_readback("scene 1920x1080", scene_draws, t, b);
        bad += px(p, 5, 5, 0, 0, 64);                                      /* clear */
        bad += px(p, NX(.25f), NY(-.25f), 0, 255, 0) + px(p, NX(.25f), NY(.25f), 255, 255, 255);       /* A texels */
        bad += px(p, NX(.75f), NY(-.25f), 0, 255, 0) + px(p, NX(.75f), NY(.25f), 255, 255, 255);       /* B, outside A */
        bad += px(p, NX(.1f), NY(.25f), 255, 255, 255);                    /* B hidden by depth (it has blue here) */
        bad += px(p, NX(-.75f), NY(-.25f), 128, 0, 32) + px(p, NX(-.75f), NY(.25f), 0, 0, 160);        /* C over clear */
        bad += px(p, NX(-.25f), NY(-.25f), 128, 128, 0) + px(p, NX(-.25f), NY(.25f), 128, 128, 255);   /* C over A */
        DeleteFileA("scene.png");
        png_write("scene.png", p, W, H);
        free(p);
        printf("%s scene: textures, sampler, UBO, push constants, depth, blending, %d wrong\n", bad ? "FAIL" : "PASS", bad);
    } else {
        unsigned char *p = render_readback("30000 draws 1920x1080", chain_draws, t, b);
        for (int i = 0; i < CX * CY && bad < 10; i++)
            bad += px(p, (int)((i % CX + .5f) * W / CX), (int)((i / CX + .5f) * H / CY), i & 255, i >> 8, 128);
        DeleteFileA("chain.png");
        png_write("chain.png", p, W, H);
        free(p);
        printf("%s chain: %d draws in one command buffer, %d wrong\n", bad ? "FAIL" : "PASS", CX * CY, bad);
    }
    unbuf(b); unimg(t); draw_fini();
    return bad != 0;
}

/* ---- swapchain ---- */
static int present_mode(HWND wnd, VkSurfaceKHR surf, VkPresentModeKHR mode, const char *name)
{
    VkSwapchainKHR sc;
    CK(vkCreateSwapchainKHR(dev, &(VkSwapchainCreateInfoKHR){ S(SWAPCHAIN_CREATE_INFO_KHR), .surface = surf, .minImageCount = 3,
        .imageFormat = VK_FORMAT_B8G8R8A8_UNORM, .imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR, .imageExtent = { W, H }, .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, .preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
        .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, .presentMode = mode }, NULL, &sc));
    VkImage im[8]; VkImageView iv[8]; VkSemaphore done[8], acq; VkFence fence;
    uint32_t n = 8;
    CK(vkGetSwapchainImagesKHR(dev, sc, &n, im));
    VkSemaphoreCreateInfo si = { S(SEMAPHORE_CREATE_INFO) };
    for (uint32_t i = 0; i < n; i++) {
        CK(vkCreateImageView(dev, &(VkImageViewCreateInfo){ S(IMAGE_VIEW_CREATE_INFO), .image = im[i], .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = VK_FORMAT_B8G8R8A8_UNORM, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } }, NULL, &iv[i]));
        CK(vkCreateSemaphore(dev, &si, NULL, &done[i]));
    }
    CK(vkCreateSemaphore(dev, &si, NULL, &acq));
    CK(vkCreateFence(dev, &(VkFenceCreateInfo){ S(FENCE_CREATE_INFO) }, NULL, &fence));
    int frames = 0;
    double t0 = now(), el, gpu_ms = 0, present_ms = 0;
    do {
        uint32_t i;
        CK(vkAcquireNextImageKHR(dev, sc, UINT64_MAX, acq, VK_NULL_HANDLE, &i));
        begin();
        barrier(im[i], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        clear_r = (frames % 200) / 255.f;        /* differs every frame, so stale data shows */
        pass_begin(iv[i], W, H);
        tex_set(0);
        for (int k = 0; k < 100; k++)
            quad(((k % 10) + .5f) / 5 - 1, ((k / 10) + .5f) / 5 - 1, .5f, .1f + .05f * ((frames + k) % 20) / 20, 1, 1, 1, 1);
        vkCmdEndRendering(cmd);
        barrier(im[i], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        CK(vkEndCommandBuffer(cmd));
        double a = now();
        VkPipelineStageFlags ws = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        CK(vkQueueSubmit(queue, 1, &(VkSubmitInfo){ S(SUBMIT_INFO), .waitSemaphoreCount = 1, .pWaitSemaphores = &acq, .pWaitDstStageMask = &ws,
            .commandBufferCount = 1, .pCommandBuffers = &cmd, .signalSemaphoreCount = 1, .pSignalSemaphores = &done[i] }, fence));
        CK(vkWaitForFences(dev, 1, &fence, 1, UINT64_MAX));
        double b = now();
        CK(vkQueuePresentKHR(queue, &(VkPresentInfoKHR){ S(PRESENT_INFO_KHR), .waitSemaphoreCount = 1, .pWaitSemaphores = &done[i],
            .swapchainCount = 1, .pSwapchains = &sc, .pImageIndices = &i }));
        gpu_ms += b - a; present_ms += now() - b;
        CK(vkResetFences(dev, 1, &fence));
        CK(vkResetCommandPool(dev, pool, 0));
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        frames++;
        el = now() - t0;
    } while (el < 3);
    Sleep(150);                                  /* queued frames are shown by a driver thread */
    /* Read the whole window back: only the last clear colour and the four texels may occur. */
    HDC dc = GetDC(wnd), mem = CreateCompatibleDC(dc);
    HBITMAP bm = CreateCompatibleBitmap(dc, W, H);
    HGDIOBJ old = SelectObject(mem, bm);
    BitBlt(mem, 0, 0, W, H, dc, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    uint32_t *shot = calloc(W * H, 4);
    BITMAPINFO bi = { .bmiHeader = { sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB } };
    GetDIBits(dc, bm, 0, H, shot, &bi, DIB_RGB_COLORS);
    const uint32_t bg = (uint32_t)((frames - 1) % 200) << 16 | 64, set[5] = { bg, 0xff0000, 0xff00, 0xff, 0xffffff };
    unsigned seen[5] = { 0 }, wrong = 0;
    for (int p = 0; p < W * H; p++) {
        int k = 0;
        while (k < 5 && (shot[p] & 0xffffff) != set[k]) k++;
        if (k < 5) seen[k]++; else wrong++;
    }
    free(shot); DeleteObject(bm); DeleteDC(mem); ReleaseDC(wnd, dc);
    int ok = !wrong && seen[0] && seen[1] && seen[2] && seen[3] && seen[4];
    clear_r = 0;
    vkDeviceWaitIdle(dev);
    for (uint32_t i = 0; i < n; i++) { vkDestroyImageView(dev, iv[i], NULL); vkDestroySemaphore(dev, done[i], NULL); }
    vkDestroySemaphore(dev, acq, NULL); vkDestroyFence(dev, fence, NULL);
    vkDestroySwapchainKHR(dev, sc, NULL);
    printf("%s window %s: %d frames, %.1f fps, render %.2f ms, present %.2f ms, %u wrong window pixels\n", ok ? "PASS" : "FAIL", name,
           frames, frames / el, gpu_ms * 1000 / frames, present_ms * 1000 / frames, wrong);
    return !ok;
}
static int t_window(void)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc = { .lpfnWndProc = DefWindowProcW, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"apr_vk_test" };
    RegisterClassW(&wc);
    HWND wnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, wc.lpszClassName, L"APR V3DV", WS_POPUP, 0, 0, W, H, NULL, NULL, wc.hInstance, NULL);
    ShowWindow(wnd, SW_SHOWNOACTIVATE);
    VkSurfaceKHR s;
    CK(vkCreateWin32SurfaceKHR(inst, &(VkWin32SurfaceCreateInfoKHR){ S(WIN32_SURFACE_CREATE_INFO_KHR), .hinstance = wc.hInstance, .hwnd = wnd }, NULL, &s));
    VkBool32 sup = 0;
    VkSurfaceCapabilitiesKHR cap;
    CK(vkGetPhysicalDeviceSurfaceSupportKHR(gpu, 0, s, &sup));
    CK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, s, &cap));
    int fail = !sup || cap.currentExtent.width != W || cap.currentExtent.height != H;
    if (fail) printf("FAIL surface: support %u extent %ux%u\n", sup, cap.currentExtent.width, cap.currentExtent.height);
    draw_init(VK_FORMAT_B8G8R8A8_UNORM);
    if (!fail) {
        fail |= present_mode(wnd, s, VK_PRESENT_MODE_FIFO_KHR, "FIFO");
        fail |= present_mode(wnd, s, VK_PRESENT_MODE_IMMEDIATE_KHR, "IMMEDIATE");
    }
    draw_fini();
    vkDestroySurfaceKHR(inst, s, NULL);
    DestroyWindow(wnd);
    return fail;
}

int main(int argc, char **argv)
{
    char dll[MAX_PATH];
    int fail = open_instance(argc, argv, dll);
    if (fail) return fail;
    const VkPhysicalDeviceVulkan13Features f13 = { S(PHYSICAL_DEVICE_VULKAN_1_3_FEATURES), .dynamicRendering = 1 };
    VkPhysicalDeviceFeatures2 q = { S(PHYSICAL_DEVICE_FEATURES_2) };
    vkGetPhysicalDeviceFeatures2(gpu, &q);
    const VkPhysicalDeviceFeatures f10 = { .shaderUniformBufferArrayDynamicIndexing = q.features.shaderUniformBufferArrayDynamicIndexing,
        .shaderSampledImageArrayDynamicIndexing = q.features.shaderSampledImageArrayDynamicIndexing,
        .shaderStorageBufferArrayDynamicIndexing = q.features.shaderStorageBufferArrayDynamicIndexing,
        .shaderStorageImageArrayDynamicIndexing = q.features.shaderStorageImageArrayDynamicIndexing };
    open_device(&f13, &f10, 1, (const char *[]){ "VK_KHR_swapchain" });
    if (want(argc, argv, "compute")) fail |= t_compute();
    if (want(argc, argv, "arrays")) fail |= t_arrays();
    if (want(argc, argv, "copy")) fail |= t_copy();
    if (want(argc, argv, "scene")) fail |= t_draw(0);
    if (want(argc, argv, "chain")) fail |= t_draw(1);
    if (want(argc, argv, "window")) fail |= t_window();
    if (!apr_no_d3d()) fail = 1;
    vkDestroyCommandPool(dev, pool, NULL);
    vkDestroyDevice(dev, NULL);
    vkDestroyInstance(inst, NULL);
    puts(fail ? "RESULT FAIL" : "RESULT PASS");
    return fail ? 7 : 0;
}
