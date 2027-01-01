/* Shared by the APR Vulkan tests: loader, device, buffers, images, commands.
 * SPDX-License-Identifier: MIT */
#pragma clang diagnostic ignored "-Wunused-function"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_WIN32_KHR
#include <vulkan/vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "apr_manifest.h"
#include "png.h"

#define FUNCS(X) X(DestroyInstance) X(EnumeratePhysicalDevices) X(GetPhysicalDeviceProperties2) X(CreateDevice) \
 X(GetPhysicalDeviceMemoryProperties) X(GetDeviceQueue) X(CreateBuffer) X(DestroyBuffer) X(CreateImage) X(DestroyImage) \
 X(GetBufferMemoryRequirements) X(GetImageMemoryRequirements) X(AllocateMemory) X(FreeMemory) X(BindBufferMemory) \
 X(BindImageMemory) X(MapMemory) X(CreateImageView) X(DestroyImageView) X(CreateSampler) X(DestroySampler) \
 X(CreateShaderModule) X(DestroyShaderModule) X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) \
 X(CreatePipelineLayout) X(DestroyPipelineLayout) X(CreateGraphicsPipelines) X(CreateComputePipelines) X(DestroyPipeline) \
 X(CreateDescriptorPool) X(DestroyDescriptorPool) X(AllocateDescriptorSets) X(UpdateDescriptorSets) X(CreateCommandPool) \
 X(DestroyCommandPool) X(AllocateCommandBuffers) X(ResetCommandPool) X(BeginCommandBuffer) X(EndCommandBuffer) \
 X(CmdPipelineBarrier) X(CmdBindPipeline) X(CmdBindDescriptorSets) X(CmdBindVertexBuffers) X(CmdBindIndexBuffer) \
 X(CmdPushConstants) X(CmdDrawIndexed) X(CmdDispatch) X(CmdCopyBufferToImage) X(CmdCopyImageToBuffer) \
 X(CmdBeginRendering) X(CmdEndRendering) X(CmdSetViewport) X(CmdSetScissor) X(QueueSubmit) X(QueueWaitIdle) \
 X(DeviceWaitIdle) X(DestroyDevice) X(CreateFence) X(DestroyFence) X(WaitForFences) X(ResetFences) X(CreateSemaphore) \
 X(DestroySemaphore) X(CreateWin32SurfaceKHR) X(DestroySurfaceKHR) X(GetPhysicalDeviceSurfaceSupportKHR) \
 X(GetPhysicalDeviceSurfaceCapabilitiesKHR) X(CreateSwapchainKHR) X(DestroySwapchainKHR) X(GetSwapchainImagesKHR) \
 X(AcquireNextImageKHR) X(QueuePresentKHR)
#ifndef EXTRA_FUNCS
#define EXTRA_FUNCS(X)
#endif
#define X(f) static PFN_vk##f vk##f;
FUNCS(X)
EXTRA_FUNCS(X)
#undef X
#define CK(x) do { VkResult r_ = (x); if (r_ < 0) { printf("FAIL %s = %d (line %d)\n", #x, r_, __LINE__); exit(2); } } while (0)
#define S(t) .sType = VK_STRUCTURE_TYPE_##t

static VkInstance inst;
static VkPhysicalDevice gpu;
static VkDevice dev;
static VkQueue queue;
static VkCommandPool pool;
static VkCommandBuffer cmd;
static VkPhysicalDeviceMemoryProperties mp;
enum { W = 1920, H = 1080 };

static double now(void)
{
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c);
    return (double)c.QuadPart / f.QuadPart;
}

typedef struct { VkBuffer b; VkDeviceMemory m; void *p; } Buf;
typedef struct { VkImage i; VkDeviceMemory m; VkImageView v; } Img;

static VkDeviceMemory alloc(VkMemoryRequirements r, VkMemoryPropertyFlags f)
{
    VkMemoryAllocateInfo a = { S(MEMORY_ALLOCATE_INFO), .allocationSize = r.size };
    while (!((r.memoryTypeBits >> a.memoryTypeIndex) & 1) || (mp.memoryTypes[a.memoryTypeIndex].propertyFlags & f) != f) a.memoryTypeIndex++;
    VkDeviceMemory m;
    CK(vkAllocateMemory(dev, &a, NULL, &m));
    return m;
}
static Buf buf(VkDeviceSize n, VkBufferUsageFlags u)
{
    Buf b;
    CK(vkCreateBuffer(dev, &(VkBufferCreateInfo){ S(BUFFER_CREATE_INFO), .size = n, .usage = u }, NULL, &b.b));
    VkMemoryRequirements r;
    vkGetBufferMemoryRequirements(dev, b.b, &r);
    b.m = alloc(r, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    CK(vkBindBufferMemory(dev, b.b, b.m, 0));
    CK(vkMapMemory(dev, b.m, 0, VK_WHOLE_SIZE, 0, &b.p));
    return b;
}
static void unbuf(Buf b) { vkDestroyBuffer(dev, b.b, NULL); vkFreeMemory(dev, b.m, NULL); }
static Img img(uint32_t w, uint32_t h, VkFormat f, VkImageUsageFlags u, VkImageAspectFlags asp)
{
    Img i = { 0 };
    CK(vkCreateImage(dev, &(VkImageCreateInfo){ S(IMAGE_CREATE_INFO), .imageType = VK_IMAGE_TYPE_2D, .format = f,
        .extent = { w, h, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = 1, .usage = u }, NULL, &i.i));
    VkMemoryRequirements r;
    vkGetImageMemoryRequirements(dev, i.i, &r);
    i.m = alloc(r, 0);
    CK(vkBindImageMemory(dev, i.i, i.m, 0));
    if (u & ~(VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))
        CK(vkCreateImageView(dev, &(VkImageViewCreateInfo){ S(IMAGE_VIEW_CREATE_INFO), .image = i.i,
            .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = f, .subresourceRange = { asp, 0, 1, 0, 1 } }, NULL, &i.v));
    return i;
}
static void unimg(Img i) { vkDestroyImageView(dev, i.v, NULL); vkDestroyImage(dev, i.i, NULL); vkFreeMemory(dev, i.m, NULL); }

static void begin(void)
{
    CK(vkBeginCommandBuffer(cmd, &(VkCommandBufferBeginInfo){ S(COMMAND_BUFFER_BEGIN_INFO), .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT }));
}
static double submit(void)
{
    CK(vkEndCommandBuffer(cmd));
    double t = now();
    CK(vkQueueSubmit(queue, 1, &(VkSubmitInfo){ S(SUBMIT_INFO), .commandBufferCount = 1, .pCommandBuffers = &cmd }, VK_NULL_HANDLE));
    CK(vkQueueWaitIdle(queue));
    t = now() - t;
    CK(vkResetCommandPool(dev, pool, 0));
    return t * 1000;
}
static void barrier(VkImage i, VkImageAspectFlags asp, VkImageLayout a, VkImageLayout b)
{
    VkImageMemoryBarrier m = { S(IMAGE_MEMORY_BARRIER), .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, .oldLayout = a, .newLayout = b, .image = i,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .subresourceRange = { asp, 0, 1, 0, 1 } };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &m);
}
static void host_barrier(void)
{
    VkMemoryBarrier m = { S(MEMORY_BARRIER), .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &m, 0, NULL, 0, NULL);
}
static VkBufferImageCopy region(uint32_t w, uint32_t h)
{
    return (VkBufferImageCopy){ .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { w, h, 1 } };
}
static void upload(Img i, Buf b, uint32_t w, uint32_t h, VkImageLayout end)
{
    VkBufferImageCopy r = region(w, h);
    barrier(i.i, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vkCmdCopyBufferToImage(cmd, b.b, i.i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    barrier(i.i, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, end);
}
static VkShaderModule module(const uint32_t *p, size_t n)
{
    VkShaderModule m;
    CK(vkCreateShaderModule(dev, &(VkShaderModuleCreateInfo){ S(SHADER_MODULE_CREATE_INFO), .codeSize = n, .pCode = p }, NULL, &m));
    return m;
}

static int want(int argc, char **argv, const char *n)
{
    for (int i = 3; i < argc; i++) if (!strcmp(argv[i], n)) return 1;
    return argc == 3;
}
/* Loads only the driver named by --apr-manifest. Returns 0 or an exit code. */
static int open_instance(int argc, char **argv, char dll[MAX_PATH])
{
    dll[0] = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc < 3 || strcmp(argv[1], "--apr-manifest")) { puts("usage: --apr-manifest FILE [tests]"); return 1; }
    if (GetEnvironmentVariableA("VK_DRIVER_FILES", NULL, 0) || GetEnvironmentVariableA("VK_ICD_FILENAMES", NULL, 0) ||
        GetEnvironmentVariableA("VK_ADD_DRIVER_FILES", NULL, 0)) { puts("Driver override present. Use a clean shell."); return 1; }
    if (!apr_select_manifest(argv[2], dll)) return 1;
    SetEnvironmentVariableA("VK_LOADER_LAYERS_DISABLE", "~all~");
    HMODULE ld = LoadLibraryExW(L"vulkan-1.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    PFN_vkGetInstanceProcAddr get = ld ? (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(ld, "vkGetInstanceProcAddr") : NULL;
    if (!get) { puts("no Vulkan loader"); return 1; }
    const char *ie[] = { "VK_KHR_surface", "VK_KHR_win32_surface" };
    CK(((PFN_vkCreateInstance)get(NULL, "vkCreateInstance"))(&(VkInstanceCreateInfo){ S(INSTANCE_CREATE_INFO),
        .pApplicationInfo = &(VkApplicationInfo){ S(APPLICATION_INFO), .apiVersion = VK_API_VERSION_1_3 },
        .enabledExtensionCount = 2, .ppEnabledExtensionNames = ie }, NULL, &inst));
#define X(f) if (!(vk##f = (PFN_vk##f)get(inst, "vk" #f))) { puts("missing vk" #f); return 3; }
    FUNCS(X)
    EXTRA_FUNCS(X)
#undef X
    uint32_t n = 1;
    CK(vkEnumeratePhysicalDevices(inst, &n, &gpu));
    VkPhysicalDeviceDriverProperties dp = { S(PHYSICAL_DEVICE_DRIVER_PROPERTIES) };
    VkPhysicalDeviceProperties2 pr = { S(PHYSICAL_DEVICE_PROPERTIES_2), .pNext = &dp };
    if (n) vkGetPhysicalDeviceProperties2(gpu, &pr);
    if (!n || !strstr(dp.driverInfo, "APR D3DKMT") || !apr_dll_is_loaded(dll)) { puts("local APR driver not in use"); return 4; }
    printf("GPU %s, %s, Vulkan %u.%u\n", pr.properties.deviceName, dp.driverInfo, VK_API_VERSION_MAJOR(pr.properties.apiVersion), VK_API_VERSION_MINOR(pr.properties.apiVersion));
    vkGetPhysicalDeviceMemoryProperties(gpu, &mp);
    return 0;
}
static void open_device(const void *features, const VkPhysicalDeviceFeatures *f10, uint32_t ext_count, const char **ext)
{
    float prio = 1;
    CK(vkCreateDevice(gpu, &(VkDeviceCreateInfo){ S(DEVICE_CREATE_INFO), .pNext = features, .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &(VkDeviceQueueCreateInfo){ S(DEVICE_QUEUE_CREATE_INFO), .queueCount = 1, .pQueuePriorities = &prio },
        .enabledExtensionCount = ext_count, .ppEnabledExtensionNames = ext, .pEnabledFeatures = f10 }, NULL, &dev));
    vkGetDeviceQueue(dev, 0, 0, &queue);
    CK(vkCreateCommandPool(dev, &(VkCommandPoolCreateInfo){ S(COMMAND_POOL_CREATE_INFO) }, NULL, &pool));
    CK(vkAllocateCommandBuffers(dev, &(VkCommandBufferAllocateInfo){ S(COMMAND_BUFFER_ALLOCATE_INFO), .commandPool = pool, .commandBufferCount = 1 }, &cmd));
}
