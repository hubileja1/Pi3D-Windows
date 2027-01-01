/* Offscreen native Mesa V3DV test. No swapchain, D3D, or software fallback.
 *   triangle.exe                       installed V3DV driver, overrides rejected
 *   triangle.exe --apr-manifest FILE   exactly one local APR manifest, this process only */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <stdio.h>
#include <string.h>
#include "png.h"
#include "apr_manifest.h"
#define VKCHECK(x) do { VkResult result=(x); if(result!=VK_SUCCESS){printf("%s failed (%d)\n",#x,result);return 2;} }while(0)
#define LOAD(f) PFN_##f f=(PFN_##f)get(instance,#f); if(!f){puts("missing " #f);return 3;}
static int draw(PFN_vkGetInstanceProcAddr get,VkInstance instance,VkPhysicalDevice gpu);

int main(int argc,char **argv){
    char dll[MAX_PATH]="";
    if(argc!=1 && (argc!=3 || strcmp(argv[1],"--apr-manifest"))){puts("usage: triangle [--apr-manifest FILE]");return 1;}
    if(GetEnvironmentVariableA("VK_ICD_FILENAMES",NULL,0) ||
       GetEnvironmentVariableA("VK_DRIVER_FILES",NULL,0) ||
       GetEnvironmentVariableA("VK_ADD_DRIVER_FILES",NULL,0)){
        puts("Driver override present. Use a clean shell.");return 1;
    }
    /* Filter before vkCreateInstance: even enumeration can initialize Dozen. */
    if(!SetEnvironmentVariableA("VK_LOADER_DRIVERS_SELECT","*v3dv*,*broadcom*,*v3d_*") ||
       !SetEnvironmentVariableA("VK_LOADER_DRIVERS_DISABLE","*dzn*,*pi5vk*,*lvp*,*swiftshader*") ||
       !SetEnvironmentVariableA("VK_LOADER_LAYERS_DISABLE","~all~"))return 1;
    if(argc==3 && !apr_select_manifest(argv[2],dll))return 1;
    HMODULE loader=LoadLibraryExW(L"vulkan-1.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!loader){puts("System Vulkan loader missing");return 1;}
    VkInstance instance=NULL;
    PFN_vkGetInstanceProcAddr get=(PFN_vkGetInstanceProcAddr)GetProcAddress(loader,"vkGetInstanceProcAddr");
    if(!get)return 1;
    LOAD(vkCreateInstance)
    VkApplicationInfo app={.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO,.pApplicationName="APR triangle",.apiVersion=VK_API_VERSION_1_2};
    VkInstanceCreateInfo ci={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.pApplicationInfo=&app};
    puts("Windows ARM64 system Vulkan loader, requesting Vulkan 1.2");
    VKCHECK(vkCreateInstance(&ci,NULL,&instance));
    LOAD(vkDestroyInstance)
    LOAD(vkEnumeratePhysicalDevices)
    LOAD(vkGetPhysicalDeviceProperties2)
    VkPhysicalDevice list[32];
    uint32_t n=32;
    VKCHECK(vkEnumeratePhysicalDevices(instance,&n,list));
    for(uint32_t i=0;i<n;i++){
        VkPhysicalDeviceDriverProperties driver={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
        VkPhysicalDeviceProperties2 info={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,.pNext=&driver};
        vkGetPhysicalDeviceProperties2(list[i],&info);
        VkPhysicalDeviceProperties p=info.properties;
        printf("GPU %s driver %s id %u (%s)\n",p.deviceName,driver.driverName,(unsigned)driver.driverID,driver.driverInfo);
        if(dll[0] && (!strstr(driver.driverInfo,"APR D3DKMT") || !apr_dll_is_loaded(dll)))continue;
        if(p.apiVersion>=VK_API_VERSION_1_2 && p.deviceType==VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU &&
           driver.driverID==VK_DRIVER_ID_MESA_V3DV && strstr(p.deviceName,"V3D 7.1")){
            int rc=draw(get,instance,list[i]);
            if(!rc && dll[0] && !apr_no_d3d())rc=9;
            if(!rc) vkDestroyInstance(instance,NULL);
            return rc;
        }
    }
    vkDestroyInstance(instance,NULL);
    puts("No native Mesa V3DV 7.1 device");return 4;
}

#include "shaders.h"
enum { W=512, H=512 };
static int draw(PFN_vkGetInstanceProcAddr get,VkInstance instance,VkPhysicalDevice gpu){
    LOAD(vkGetPhysicalDeviceQueueFamilyProperties)
    LOAD(vkGetPhysicalDeviceMemoryProperties)
    LOAD(vkCreateDevice)
    LOAD(vkGetDeviceQueue)
    LOAD(vkCreateImage)
    LOAD(vkCreateBuffer)
    LOAD(vkGetImageMemoryRequirements)
    LOAD(vkGetBufferMemoryRequirements)
    LOAD(vkAllocateMemory)
    LOAD(vkBindImageMemory)
    LOAD(vkBindBufferMemory)
    LOAD(vkCreateImageView)
    LOAD(vkCreateRenderPass)
    LOAD(vkCreateFramebuffer)
    LOAD(vkCreateShaderModule)
    LOAD(vkCreatePipelineLayout)
    LOAD(vkCreateGraphicsPipelines)
    LOAD(vkCreateCommandPool)
    LOAD(vkAllocateCommandBuffers)
    LOAD(vkBeginCommandBuffer)
    LOAD(vkCmdBeginRenderPass)
    LOAD(vkCmdBindPipeline)
    LOAD(vkCmdDraw)
    LOAD(vkCmdEndRenderPass)
    LOAD(vkCmdCopyImageToBuffer)
    LOAD(vkCmdPipelineBarrier)
    LOAD(vkEndCommandBuffer)
    LOAD(vkQueueSubmit)
    LOAD(vkQueueWaitIdle)
    LOAD(vkMapMemory)
    LOAD(vkUnmapMemory)
    LOAD(vkDestroyCommandPool)
    LOAD(vkDestroyPipeline)
    LOAD(vkDestroyPipelineLayout)
    LOAD(vkDestroyShaderModule)
    LOAD(vkDestroyFramebuffer)
    LOAD(vkDestroyRenderPass)
    LOAD(vkDestroyImageView)
    LOAD(vkDestroyImage)
    LOAD(vkDestroyBuffer)
    LOAD(vkFreeMemory)
    LOAD(vkDestroyDevice)
    VkQueueFamilyProperties families[32];
    uint32_t count=32,q=0;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu,&count,families);
    while(q<count && !(families[q].queueFlags&VK_QUEUE_GRAPHICS_BIT))q++;
    if(q==count)return 5;
    float priority=1;
    VkDeviceQueueCreateInfo qc={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueFamilyIndex=q,.queueCount=1,.pQueuePriorities=&priority};
    VkDeviceCreateInfo dc={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,.pQueueCreateInfos=&qc};
    VkDevice d;
    VKCHECK(vkCreateDevice(gpu,&dc,NULL,&d));
    VkQueue queue;
    vkGetDeviceQueue(d,q,0,&queue);
    VkFormat fmt=VK_FORMAT_R8G8B8A8_UNORM;
    VkImageCreateInfo ic={.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,.imageType=VK_IMAGE_TYPE_2D,
        .format=fmt,.extent={W,H,1},.mipLevels=1,.arrayLayers=1,.samples=VK_SAMPLE_COUNT_1_BIT,
        .usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
    VkImage image;
    VKCHECK(vkCreateImage(d,&ic,NULL,&image));
    VkBufferCreateInfo bc={.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,.size=W*H*4,.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    VkBuffer buffer;
    VKCHECK(vkCreateBuffer(d,&bc,NULL,&buffer));
    VkMemoryRequirements req[2];
    vkGetImageMemoryRequirements(d,image,&req[0]);
    vkGetBufferMemoryRequirements(d,buffer,&req[1]);
    VkPhysicalDeviceMemoryProperties props;
    vkGetPhysicalDeviceMemoryProperties(gpu,&props);
    VkDeviceMemory mem[2];
    for(int i=0;i<2;i++){
        uint32_t j=0, flags=i?(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT):0;
        for(;j<props.memoryTypeCount;j++)
            if((req[i].memoryTypeBits&(1u<<j)) && (props.memoryTypes[j].propertyFlags&flags)==flags)break;
        if(j==props.memoryTypeCount)return 6;
        VkMemoryAllocateInfo ma={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=req[i].size,.memoryTypeIndex=j};
        VKCHECK(vkAllocateMemory(d,&ma,NULL,&mem[i]));
    }
    VKCHECK(vkBindImageMemory(d,image,mem[0],0));
    VKCHECK(vkBindBufferMemory(d,buffer,mem[1],0));
    VkImageViewCreateInfo vc={.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,.image=image,
        .viewType=VK_IMAGE_VIEW_TYPE_2D,.format=fmt,.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
    VkImageView view;
    VKCHECK(vkCreateImageView(d,&vc,NULL,&view));
    VkAttachmentDescription color={.format=fmt,.samples=VK_SAMPLE_COUNT_1_BIT,.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp=VK_ATTACHMENT_STORE_OP_STORE,.finalLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
    VkAttachmentReference ref={0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub={.colorAttachmentCount=1,.pColorAttachments=&ref};
    VkSubpassDependency dep={0,VK_SUBPASS_EXTERNAL,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT,0};
    VkRenderPassCreateInfo rc={.sType=VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,.attachmentCount=1,.pAttachments=&color,
        .subpassCount=1,.pSubpasses=&sub,.dependencyCount=1,.pDependencies=&dep};
    VkRenderPass pass;
    VKCHECK(vkCreateRenderPass(d,&rc,NULL,&pass));
    VkFramebufferCreateInfo fc={.sType=VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,.renderPass=pass,
        .attachmentCount=1,.pAttachments=&view,.width=W,.height=H,.layers=1};
    VkFramebuffer fb;
    VKCHECK(vkCreateFramebuffer(d,&fc,NULL,&fb));
    VkPipelineShaderStageCreateInfo stages[2]={0};
    for(int i=0;i<2;i++){
        VkShaderModuleCreateInfo sc={.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
            .codeSize=i?sizeof(fragment):sizeof(vertex),.pCode=i?fragment:vertex};
        stages[i].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[i].stage=i?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT;
        stages[i].pName="main";
        VKCHECK(vkCreateShaderModule(d,&sc,NULL,&stages[i].module));
    }
    VkPipelineLayoutCreateInfo lc={.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    VkPipelineLayout layout;
    VKCHECK(vkCreatePipelineLayout(d,&lc,NULL,&layout));
    VkViewport vp={0,0,W,H,0,1};
    VkRect2D rect={{0,0},{W,H}};
    VkPipelineVertexInputStateCreateInfo vi={.sType=VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia={.sType=VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkPipelineViewportStateCreateInfo vs={.sType=VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,.viewportCount=1,.pViewports=&vp,.scissorCount=1,.pScissors=&rect};
    VkPipelineRasterizationStateCreateInfo rs={.sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,.lineWidth=1};
    VkPipelineMultisampleStateCreateInfo ms={.sType=VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT};
    VkPipelineColorBlendAttachmentState mask={.colorWriteMask=15};
    VkPipelineColorBlendStateCreateInfo cb={.sType=VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,.attachmentCount=1,.pAttachments=&mask};
    VkGraphicsPipelineCreateInfo pc={.sType=VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,.stageCount=2,.pStages=stages,
        .pVertexInputState=&vi,.pInputAssemblyState=&ia,.pViewportState=&vs,.pRasterizationState=&rs,
        .pMultisampleState=&ms,.pColorBlendState=&cb,.layout=layout,.renderPass=pass};
    VkPipeline pipeline;
    VKCHECK(vkCreateGraphicsPipelines(d,NULL,1,&pc,NULL,&pipeline));

    VkCommandPoolCreateInfo poolinfo={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,.queueFamilyIndex=q};
    VkCommandPool pool;
    VKCHECK(vkCreateCommandPool(d,&poolinfo,NULL,&pool));
    VkCommandBufferAllocateInfo alloc={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,.commandPool=pool,.commandBufferCount=1};
    VkCommandBuffer cmd;
    VKCHECK(vkAllocateCommandBuffers(d,&alloc,&cmd));
    VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VKCHECK(vkBeginCommandBuffer(cmd,&begin));
    VkClearValue bg={.color.float32={0,0,0,1}};
    VkRenderPassBeginInfo render={.sType=VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,.renderPass=pass,.framebuffer=fb,
        .renderArea=rect,.clearValueCount=1,.pClearValues=&bg};
    vkCmdBeginRenderPass(cmd,&render,VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
    vkCmdDraw(cmd,3,1,0,0);
    vkCmdEndRenderPass(cmd);
    VkBufferImageCopy copy={.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},.imageExtent={W,H,1}};
    vkCmdCopyImageToBuffer(cmd,image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,buffer,1,&copy);
    VkMemoryBarrier barrier={.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER,.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT,.dstAccessMask=VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&barrier,0,NULL,0,NULL);
    VKCHECK(vkEndCommandBuffer(cmd));
    VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&cmd};
    VKCHECK(vkQueueSubmit(queue,1,&submit,NULL));
    VKCHECK(vkQueueWaitIdle(queue));
    void *ptr;
    VKCHECK(vkMapMemory(d,mem[1],0,VK_WHOLE_SIZE,0,&ptr));
    unsigned char *p=ptr;
    unsigned lit=0;
    for(unsigned i=0;i<W*H;i++)lit+=p[i*4]+p[i*4+1]+p[i*4+2]>240;
    printf("Lit pixels %u\n",lit);
    if(lit<83000 || lit>85000 || p[0] || p[1] || p[2] ||
       p[4*(96*W+256)]<210 || p[4*(420*W+400)+1]<190 || p[4*(420*W+112)+2]<190){
        puts("Triangle verification failed");return 7;
    }
    FILE *f=fopen("triangle.ppm","wbx");
    if(!f)return 8;
    fprintf(f,"P6\n%d %d\n255\n",W,H);
    for(unsigned i=0;i<W*H;i++)if(fwrite(p+i*4,1,3,f)!=3)return 8;
    if(fclose(f))return 8;
    if(!png_write("triangle.png",p,W,H))return 8;
    vkUnmapMemory(d,mem[1]);
    vkDestroyCommandPool(d,pool,NULL);
    vkDestroyPipeline(d,pipeline,NULL);
    vkDestroyPipelineLayout(d,layout,NULL);
    for(int i=0;i<2;i++)vkDestroyShaderModule(d,stages[i].module,NULL);
    vkDestroyFramebuffer(d,fb,NULL);
    vkDestroyRenderPass(d,pass,NULL);
    vkDestroyImageView(d,view,NULL);
    vkDestroyImage(d,image,NULL);
    vkDestroyBuffer(d,buffer,NULL);
    for(int i=0;i<2;i++)vkFreeMemory(d,mem[i],NULL);
    vkDestroyDevice(d,NULL);
    puts("PASS native V3DV triangle.ppm");
    return 0;
}
