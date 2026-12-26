#include <vulkan/vulkan.h>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace std;
using Log = function<void(const string&)>;
constexpr unsigned side = 64, plane = side * side * 4;
#define CHECK(expr) do { auto r_=(expr); if (r_ != VK_SUCCESS) throw runtime_error(string(#expr)+" VkResult="+to_string(r_)); } while (0)
struct Scope {
    vector<function<void()>> releases;
    ~Scope() { for(auto i=releases.rbegin(); i!=releases.rend(); ++i) (*i)(); }
};
struct Probe {
    string dir;
    Log log;
    VkInstance instance{};
    VkPhysicalDevice gpu{};
    VkDevice dev{};
    VkQueue queue{};
    VkPhysicalDeviceMemoryProperties memory{};
    VkRenderPass pass{};
    VkFramebuffer fb{};
    VkPipelineLayout layout{};
    VkCommandPool pool{};
    VkBuffer readback{}, indirect{};
    VkImage images[2]{};
    VkImageView views[2]{};
    void* mapped{};
    PFN_vkCmdDrawMeshTasksEXT direct{};
    PFN_vkCmdDrawMeshTasksIndirectEXT indirectFn{};
    Scope life;
    VkDeviceMemory allocate(VkMemoryRequirements req, VkMemoryPropertyFlags flags) {
        VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        a.allocationSize=req.size;
        for(unsigned i=0;i<memory.memoryTypeCount;++i) {
            if(!(req.memoryTypeBits & (1u<<i)) || (memory.memoryTypes[i].propertyFlags & flags)!=flags) continue;
            a.memoryTypeIndex=i;
            VkDeviceMemory mem{};
            CHECK(vkAllocateMemory(dev,&a,nullptr,&mem));
            life.releases.push_back([this,mem]{vkFreeMemory(dev,mem,nullptr);});
            return mem;
        }
        throw runtime_error("no matching memory type");
    }
    void* buffer(VkBuffer& b, unsigned size, VkBufferUsageFlags usage) {
        VkBufferCreateInfo c{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        c.size=size; c.usage=usage;
        CHECK(vkCreateBuffer(dev,&c,nullptr,&b));
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(dev,b,&req);
        auto mem=allocate(req,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        life.releases.push_back([this,b]{vkDestroyBuffer(dev,b,nullptr);});
        CHECK(vkBindBufferMemory(dev,b,mem,0));
        void* p{};
        CHECK(vkMapMemory(dev,mem,0,size,0,&p));
        life.releases.push_back([this,mem]{vkUnmapMemory(dev,mem);});
        return p;
    }
    void targets() {
        VkAttachmentDescription ad[2]{};
        for(unsigned i=0;i<2;++i) {
            auto& a=ad[i];
            a.format=i ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM;
            a.samples=VK_SAMPLE_COUNT_1_BIT; a.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;
            a.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
            a.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE; a.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
            a.finalLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            VkImageCreateInfo c{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            c.imageType=VK_IMAGE_TYPE_2D; c.format=a.format; c.extent={side,side,1};
            c.mipLevels=c.arrayLayers=1; c.samples=a.samples;
            c.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|(i ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
            CHECK(vkCreateImage(dev,&c,nullptr,&images[i]));
            VkMemoryRequirements req{};
            vkGetImageMemoryRequirements(dev,images[i],&req);
            auto mem=allocate(req,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            life.releases.push_back([this,i]{vkDestroyImage(dev,images[i],nullptr);});
            CHECK(vkBindImageMemory(dev,images[i],mem,0));
            VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            v.image=images[i]; v.viewType=VK_IMAGE_VIEW_TYPE_2D; v.format=a.format;
            v.subresourceRange={i ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            CHECK(vkCreateImageView(dev,&v,nullptr,&views[i]));
            life.releases.push_back([this,i]{vkDestroyImageView(dev,views[i],nullptr);});
        }
        VkAttachmentReference color{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}, depth{1,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.colorAttachmentCount=1; sub.pColorAttachments=&color; sub.pDepthStencilAttachment=&depth;
        VkSubpassDependency dep{};
        dep.srcSubpass=0; dep.dstSubpass=VK_SUBPASS_EXTERNAL;
        dep.srcStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        dep.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        dep.dstStageMask=VK_PIPELINE_STAGE_TRANSFER_BIT; dep.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rp.attachmentCount=2; rp.pAttachments=ad; rp.subpassCount=1; rp.pSubpasses=&sub; rp.dependencyCount=1; rp.pDependencies=&dep;
        CHECK(vkCreateRenderPass(dev,&rp,nullptr,&pass));
        life.releases.push_back([this]{vkDestroyRenderPass(dev,pass,nullptr);});
        VkFramebufferCreateInfo f{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        f.renderPass=pass; f.attachmentCount=2; f.pAttachments=views; f.width=f.height=side; f.layers=1;
        CHECK(vkCreateFramebuffer(dev,&f,nullptr,&fb));
        life.releases.push_back([this]{vkDestroyFramebuffer(dev,fb,nullptr);});
        VkPipelineLayoutCreateInfo l{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        CHECK(vkCreatePipelineLayout(dev,&l,nullptr,&layout));
        life.releases.push_back([this]{vkDestroyPipelineLayout(dev,layout,nullptr);});
        mapped=buffer(readback,2*plane,VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        VkDrawMeshTasksIndirectCommandEXT args{1,1,1};
        memcpy(buffer(indirect,sizeof(args),VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT),&args,sizeof(args));
    }
    bool init() {
        VkApplicationInfo ai{VK_STRUCTURE_TYPE_APPLICATION_INFO}; ai.apiVersion=VK_API_VERSION_1_1;
        VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ic.pApplicationInfo=&ai;
        const char* port="VK_KHR_portability_enumeration";
        uint32_t n=0;
        CHECK(vkEnumerateInstanceExtensionProperties(nullptr,&n,nullptr));
        vector<VkExtensionProperties> exts(n);
        CHECK(vkEnumerateInstanceExtensionProperties(nullptr,&n,exts.data()));
        for(auto& e:exts) if(!strcmp(e.extensionName,port)) {
            ic.flags=VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR; ic.enabledExtensionCount=1; ic.ppEnabledExtensionNames=&port;
        }
        CHECK(vkCreateInstance(&ic,nullptr,&instance));
        life.releases.push_back([this]{vkDestroyInstance(instance,nullptr);});
        CHECK(vkEnumeratePhysicalDevices(instance,&n,nullptr));
        if(!n) throw runtime_error("no physical device");
        vector<VkPhysicalDevice> devices(n); CHECK(vkEnumeratePhysicalDevices(instance,&n,devices.data())); gpu=devices[0];
        vkGetPhysicalDeviceMemoryProperties(gpu,&memory);
        CHECK(vkEnumerateDeviceExtensionProperties(gpu,nullptr,&n,nullptr)); exts.resize(n);
        CHECK(vkEnumerateDeviceExtensionProperties(gpu,nullptr,&n,exts.data()));
        auto has=[&](const char* name){for(auto& e:exts) if(!strcmp(name,e.extensionName)) return true;return false;};
        VkPhysicalDeviceMeshShaderFeaturesEXT mf{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT};
        VkPhysicalDeviceFeatures2 feats{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        VkPhysicalDeviceMeshShaderPropertiesEXT mp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        if(has("VK_EXT_mesh_shader")) {feats.pNext=&mf; props.pNext=&mp;}
        vkGetPhysicalDeviceFeatures2(gpu,&feats); vkGetPhysicalDeviceProperties2(gpu,&props);
        log(string(props.properties.deviceName)+" mesh="+to_string(mf.meshShader)+" task="+to_string(mf.taskShader)+" shared="+to_string(mp.maxMeshSharedMemorySize)+" output="+to_string(mp.maxMeshOutputMemorySize)+" vertices="+to_string(mp.maxMeshOutputVertices)+" primitives="+to_string(mp.maxMeshOutputPrimitives));
        vector<const char*> names;
        for(auto name:{"VK_KHR_portability_subset","VK_KHR_shader_float_controls","VK_KHR_spirv_1_4"}) if(has(name)) names.push_back(name);
        if(!has("VK_KHR_spirv_1_4")||!has("VK_KHR_shader_float_controls")) throw runtime_error("missing SPIR-V 1.4 dependencies");
        if(mf.meshShader) names.push_back("VK_EXT_mesh_shader");
        vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,nullptr); vector<VkQueueFamilyProperties> families(n);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,families.data());
        uint32_t index=0; while(index<n && !(families[index].queueFlags&VK_QUEUE_GRAPHICS_BIT)) ++index;
        if(index==n) throw runtime_error("no graphics queue");
        float priority=1;
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; qi.queueFamilyIndex=index; qi.queueCount=1; qi.pQueuePriorities=&priority;
        VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; dc.queueCreateInfoCount=1; dc.pQueueCreateInfos=&qi;
        dc.enabledExtensionCount=uint32_t(names.size()); dc.ppEnabledExtensionNames=names.data();
        VkPhysicalDeviceMeshShaderFeaturesEXT enable{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT};
        if(mf.meshShader) {enable.meshShader=VK_TRUE;dc.pNext=&enable;}
        CHECK(vkCreateDevice(gpu,&dc,nullptr,&dev));
        life.releases.push_back([this]{vkDestroyDevice(dev,nullptr);});
        vkGetDeviceQueue(dev,index,0,&queue);
        direct=(PFN_vkCmdDrawMeshTasksEXT)vkGetDeviceProcAddr(dev,"vkCmdDrawMeshTasksEXT");
        indirectFn=(PFN_vkCmdDrawMeshTasksIndirectEXT)vkGetDeviceProcAddr(dev,"vkCmdDrawMeshTasksIndirectEXT");
        log("direct="+to_string(!!direct)+" indirect="+to_string(!!indirectFn)+" count="+to_string(!!vkGetDeviceProcAddr(dev,"vkCmdDrawMeshTasksIndirectCountEXT")));
        VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pc.queueFamilyIndex=index;
        CHECK(vkCreateCommandPool(dev,&pc,nullptr,&pool));
        life.releases.push_back([this]{vkDestroyCommandPool(dev,pool,nullptr);});
        targets();
        return mf.meshShader && direct && indirectFn;
    }
    VkShaderModule shader(Scope& scope,const string& name) {
        ifstream in(dir+"/"+name+".spv",ios::binary|ios::ate);
        auto size=static_cast<streamoff>(in.tellg());
        if(size<=0 || size%4) throw runtime_error("invalid file: "+name);
        vector<uint32_t> words(size/4); in.seekg(0); if(!in.read((char*)words.data(),size)) throw runtime_error("read failed: "+name);
        VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; c.codeSize=size; c.pCode=words.data();
        VkShaderModule m{}; CHECK(vkCreateShaderModule(dev,&c,nullptr,&m));
        scope.releases.push_back([this,m]{vkDestroyShaderModule(dev,m,nullptr);}); return m;
    }
    bool draw(const string& name,bool useIndirect) {
        Scope scope;
        bool mesh=name!="vertex", wide=name.find("cap")==0;
        string label=name+(useIndirect ? " indirect" : " direct"); log("BEGIN "+label);
        VkPipelineShaderStageCreateInfo stages[2]{};
        for(auto& s:stages) {s.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;s.pName="main";}
        stages[0].stage=mesh ? VK_SHADER_STAGE_MESH_BIT_EXT : VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module=shader(scope,name); stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module=shader(scope,wide ? "wide" : "fragment");
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkViewport vp{0,0,side,side,0,1}; VkRect2D rect{{0,0},{side,side}};
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount=viewport.scissorCount=1; viewport.pViewports=&vp; viewport.pScissors=&rect;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; rs.lineWidth=1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        ds.depthTestEnable=ds.depthWriteEnable=VK_TRUE; ds.depthCompareOp=VK_COMPARE_OP_LESS;
        VkPipelineColorBlendAttachmentState ba{}; ba.colorWriteMask=15;
        VkPipelineColorBlendStateCreateInfo bs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; bs.attachmentCount=1; bs.pAttachments=&ba;
        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO}; gp.stageCount=2; gp.pStages=stages;
        if(!mesh) {gp.pVertexInputState=&vi;gp.pInputAssemblyState=&ia;}
        gp.pViewportState=&viewport; gp.pRasterizationState=&rs; gp.pMultisampleState=&ms; gp.pDepthStencilState=&ds;
        gp.pColorBlendState=&bs; gp.layout=layout; gp.renderPass=pass;
        VkPipeline pipeline{}; CHECK(vkCreateGraphicsPipelines(dev,VK_NULL_HANDLE,1,&gp,nullptr,&pipeline));
        scope.releases.push_back([this,pipeline]{vkDestroyPipeline(dev,pipeline,nullptr);});
        VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; alloc.commandPool=pool; alloc.commandBufferCount=1;
        VkCommandBuffer cmd{}; CHECK(vkAllocateCommandBuffers(dev,&alloc,&cmd));
        scope.releases.push_back([this,cmd]{vkFreeCommandBuffers(dev,pool,1,&cmd);});
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; CHECK(vkBeginCommandBuffer(cmd,&begin));
        VkClearValue clears[2]{}; clears[1].depthStencil.depth=1;
        VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        rp.renderPass=pass; rp.framebuffer=fb; rp.renderArea=rect; rp.clearValueCount=2; rp.pClearValues=clears;
        vkCmdBeginRenderPass(cmd,&rp,VK_SUBPASS_CONTENTS_INLINE); vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
        if(!mesh) vkCmdDraw(cmd,3,1,0,0);
        else if(useIndirect) indirectFn(cmd,indirect,0,1,sizeof(VkDrawMeshTasksIndirectCommandEXT));
        else direct(cmd,1,1,1);
        vkCmdEndRenderPass(cmd);
        for(unsigned i=0;i<2;i++) {
            VkBufferImageCopy copy{}; copy.bufferOffset=i*plane; copy.imageExtent={side,side,1};
            copy.imageSubresource={i ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
            vkCmdCopyImageToBuffer(cmd,images[i],VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback,1,&copy);
        }
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER}; barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT; barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&barrier,0,nullptr,0,nullptr);
        CHECK(vkEndCommandBuffer(cmd));
        memset(mapped,0xcd,plane*2);
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO}; submit.commandBufferCount=1; submit.pCommandBuffers=&cmd;
        CHECK(vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE)); CHECK(vkQueueWaitIdle(queue));
        auto* bytes=static_cast<unsigned char*>(mapped);
        auto depthAt=[&](unsigned j){float z;memcpy(&z,bytes+plane+4*j,4);return z;};
        constexpr unsigned center=32*side+32;
        bool bary=wide||name=="bary";
        array<int,4> expected=bary ? array<int,4>{60,65,130,255} : array<int,4>{64,128,191,255};
        bool ok=abs(depthAt(center)-.375f)<.00001f && depthAt(0)==1;
        ostringstream report; report<<label<<" rgba=";
        for(unsigned i=0;i<4;++i) {
            int x=bytes[4*center+i]; report<<x<<','; ok &= abs(x-expected[i])<=2 && bytes[i]==0;
        }
        unsigned coverage=0; for(unsigned i=0;i<side*side;i++) coverage+=bytes[4*i+3]!=0;
        ok &= coverage==1152;
        report<<" z="<<depthAt(center)<<" cornerZ="<<depthAt(0)<<" pixels="<<coverage;
        log((ok ? "PASS " : "FAIL ")+report.str());return ok;
    }
};
}
bool runProbe(const std::string& dir,const std::function<void(const std::string&)>& log) {
    try {
        Probe p{dir,log}; bool supported=p.init(); bool ok=p.draw("vertex",false);
        if(!supported) {log("FAIL mesh unsupported or null function");return false;}
        for(auto name:{"basic","shared","bary","cap32","cap128","cap192","cap256"}) {
            for(bool ind:{false,true}) {
                try { if(!p.draw(name,ind)) ok=false; }
                catch(const std::exception& e) {log(std::string("FAIL ")+e.what());ok=false; if(std::strstr(e.what(),"VkResult=-4")) return false;}
            }
        }
        return ok;
    } catch(const std::exception& e) {log(std::string("FAIL ")+e.what());return false;}
}
