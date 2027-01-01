/* An ordinary Vulkan program: asks the loader for devices and writes their names to the file
 * named by its argument. Checks run_app.ps1. SPDX-License-Identifier: MIT */
#define VK_NO_PROTOTYPES
#include <windows.h>
#include <vulkan/vulkan.h>
#include <stdio.h>
int main(int argc, char **argv)
{
    FILE *f = argc > 1 ? fopen(argv[1], "w") : stdout;
    HMODULE m = LoadLibraryA("vulkan-1.dll");
    if (!f || !m) return 1;
    PFN_vkGetInstanceProcAddr get = (void *)GetProcAddress(m, "vkGetInstanceProcAddr");
    PFN_vkCreateInstance create = (void *)get(NULL, "vkCreateInstance");
    VkInstance inst;
    const VkInstanceCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    const VkResult r = create(&ci, NULL, &inst);
    if (r) { fprintf(f, "vkCreateInstance = %d\n", r); return 2; }
    VkPhysicalDevice d[8];
    uint32_t n = 8;
    ((PFN_vkEnumeratePhysicalDevices)get(inst, "vkEnumeratePhysicalDevices"))(inst, &n, d);
    for (uint32_t i = 0; i < n; i++) {
        VkPhysicalDeviceProperties p;
        ((PFN_vkGetPhysicalDeviceProperties)get(inst, "vkGetPhysicalDeviceProperties"))(d[i], &p);
        fprintf(f, "%u-bit %s: %s\n", (unsigned)sizeof(void *) * 8,
#ifdef __x86_64__
                "x64",
#else
                "ARM64",
#endif
                p.deviceName);
    }
    fclose(f);
    return 0;
}
