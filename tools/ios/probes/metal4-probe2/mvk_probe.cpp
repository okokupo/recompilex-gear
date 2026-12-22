#define VK_USE_PLATFORM_METAL_EXT
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_metal.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <vector>

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: mvk_probe <MoltenVK library>\n");
        return 2;
    }
    void* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (library == nullptr) {
        std::printf("MVK dlopen failed: %s\n", dlerror());
        return 1;
    }
    const auto getInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(library, "vkGetInstanceProcAddr"));
    if (getInstanceProcAddr == nullptr) {
        std::printf("MVK vkGetInstanceProcAddr missing\n");
        return 1;
    }
    const auto globalFunction = [&](const char* name) { return getInstanceProcAddr(VK_NULL_HANDLE, name); };
    const auto instanceFunction = [&](VkInstance instance) { return [getInstanceProcAddr, instance](const char* name) { return getInstanceProcAddr(instance, name); }; };
    const auto enumerateInstanceVersion = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(globalFunction("vkEnumerateInstanceVersion"));
    std::uint32_t api = 0;
    if (enumerateInstanceVersion != nullptr) enumerateInstanceVersion(&api);
    std::printf("MVK api=%u.%u.%u\n", VK_VERSION_MAJOR(api), VK_VERSION_MINOR(api), VK_VERSION_PATCH(api));
    const auto createInstance = reinterpret_cast<PFN_vkCreateInstance>(globalFunction("vkCreateInstance"));
    if (createInstance == nullptr) {
        std::printf("MVK vkCreateInstance missing\n");
        return 1;
    }
    VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    application.pApplicationName = "metalfx4 probe";
    application.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo instanceInfo{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    instanceInfo.pApplicationInfo = &application;
    VkInstance instance = VK_NULL_HANDLE;
    VkResult result = createInstance(&instanceInfo, nullptr, &instance);
    std::printf("MVK vkCreateInstance=%d\n", result);
    if (result != VK_SUCCESS) return 1;
    const auto entry = instanceFunction(instance);
    const auto enumeratePhysicalDevices = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(entry("vkEnumeratePhysicalDevices"));
    const auto enumerateDeviceExtensionProperties = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(entry("vkEnumerateDeviceExtensionProperties"));
    const auto getPhysicalDeviceQueueFamilyProperties = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(entry("vkGetPhysicalDeviceQueueFamilyProperties"));
    const auto getPhysicalDeviceMemoryProperties = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(entry("vkGetPhysicalDeviceMemoryProperties"));
    const auto createDevice = reinterpret_cast<PFN_vkCreateDevice>(entry("vkCreateDevice"));
    const auto getDeviceQueue = reinterpret_cast<PFN_vkGetDeviceQueue>(entry("vkGetDeviceQueue"));
    const auto createSemaphore = reinterpret_cast<PFN_vkCreateSemaphore>(entry("vkCreateSemaphore"));
    const auto createImage = reinterpret_cast<PFN_vkCreateImage>(entry("vkCreateImage"));
    const auto getImageMemoryRequirements = reinterpret_cast<PFN_vkGetImageMemoryRequirements>(entry("vkGetImageMemoryRequirements"));
    const auto allocateMemory = reinterpret_cast<PFN_vkAllocateMemory>(entry("vkAllocateMemory"));
    const auto bindImageMemory = reinterpret_cast<PFN_vkBindImageMemory>(entry("vkBindImageMemory"));
    const auto exportObjects = reinterpret_cast<PFN_vkExportMetalObjectsEXT>(entry("vkExportMetalObjectsEXT"));
    std::printf("MVK entry points enumerated=%d extensions=%d queuefamilies=%d memory=%d createdevice=%d queue=%d semaphore=%d image=%d "
        "requirements=%d allocate=%d bind=%d export=%d\n",
        enumeratePhysicalDevices != nullptr, enumerateDeviceExtensionProperties != nullptr, getPhysicalDeviceQueueFamilyProperties != nullptr,
        getPhysicalDeviceMemoryProperties != nullptr, createDevice != nullptr, getDeviceQueue != nullptr, createSemaphore != nullptr,
        createImage != nullptr, getImageMemoryRequirements != nullptr, allocateMemory != nullptr, bindImageMemory != nullptr, exportObjects != nullptr);
    std::uint32_t physicalCount = 0;
    enumeratePhysicalDevices(instance, &physicalCount, nullptr);
    std::vector<VkPhysicalDevice> physical(physicalCount);
    enumeratePhysicalDevices(instance, &physicalCount, physical.data());
    physical.resize(physicalCount);
    std::printf("MVK physical devices=%u\n", physicalCount);
    for (const VkPhysicalDevice gpu : physical) {
        std::uint32_t extensionCount = 0;
        enumerateDeviceExtensionProperties(gpu, nullptr, &extensionCount, nullptr);
        std::vector<VkExtensionProperties> extensions(extensionCount);
        enumerateDeviceExtensionProperties(gpu, nullptr, &extensionCount, extensions.data());
        extensions.resize(extensionCount);
        bool metalObjects = false;
        bool timeline = false;
        std::uint32_t metalObjectsVersion = 0;
        for (const auto& extension : extensions) {
            if (std::strcmp(extension.extensionName, VK_EXT_METAL_OBJECTS_EXTENSION_NAME) == 0) {
                metalObjects = true;
                metalObjectsVersion = extension.specVersion;
            }
            if (std::strcmp(extension.extensionName, VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME) == 0) timeline = true;
        }
        std::uint32_t familyCount = 0;
        getPhysicalDeviceQueueFamilyProperties(gpu, &familyCount, nullptr);
        std::vector<VkQueueFamilyProperties> families(familyCount);
        getPhysicalDeviceQueueFamilyProperties(gpu, &familyCount, families.data());
        families.resize(familyCount);
        std::printf("MVK device extensions=%u VK_EXT_metal_objects=%d(spec %u) VK_KHR_timeline_semaphore=%d queue families=%u\n", extensionCount,
            metalObjects ? 1 : 0, metalObjectsVersion, timeline ? 1 : 0, familyCount);
        std::uint32_t family = familyCount;
        for (std::uint32_t index = 0; index < familyCount; ++index)
            if (families[index].queueCount > 0 && (families[index].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0) {
                family = index;
                break;
            }
        if (family == familyCount || !metalObjects || exportObjects == nullptr) {
            std::printf("MVK skip device: graphics family=%u metal objects=%d export=%d\n", family, metalObjects ? 1 : 0, exportObjects != nullptr);
            continue;
        }
        const float priority = 1.0f;
        VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queueInfo.queueFamilyIndex = family;
        queueInfo.queueCount = 1;
        queueInfo.pQueuePriorities = &priority;
        std::vector<const char*> deviceExtensions{VK_EXT_METAL_OBJECTS_EXTENSION_NAME};
        if (timeline) deviceExtensions.push_back(VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME);
        VkDeviceCreateInfo deviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        deviceInfo.queueCreateInfoCount = 1;
        deviceInfo.pQueueCreateInfos = &queueInfo;
        deviceInfo.enabledExtensionCount = static_cast<std::uint32_t>(deviceExtensions.size());
        deviceInfo.ppEnabledExtensionNames = deviceExtensions.data();
        VkDevice device = VK_NULL_HANDLE;
        result = createDevice(gpu, &deviceInfo, nullptr, &device);
        std::printf("MVK vkCreateDevice=%d\n", result);
        if (result != VK_SUCCESS) continue;
        VkQueue queue = VK_NULL_HANDLE;
        getDeviceQueue(device, family, 0, &queue);
        VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        VkSemaphoreCreateInfo semaphoreInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        semaphoreInfo.pNext = &type;
        VkSemaphore timelineSemaphore = VK_NULL_HANDLE;
        result = createSemaphore(device, &semaphoreInfo, nullptr, &timelineSemaphore);
        std::printf("MVK vkCreateSemaphore(timeline)=%d\n", result);
        VkExportMetalDeviceInfoEXT deviceExport{VK_STRUCTURE_TYPE_EXPORT_METAL_DEVICE_INFO_EXT};
        VkExportMetalCommandQueueInfoEXT queueExport{VK_STRUCTURE_TYPE_EXPORT_METAL_COMMAND_QUEUE_INFO_EXT};
        queueExport.queue = queue;
        VkExportMetalSharedEventInfoEXT eventExport{VK_STRUCTURE_TYPE_EXPORT_METAL_SHARED_EVENT_INFO_EXT};
        eventExport.semaphore = timelineSemaphore;
        VkExportMetalObjectsInfoEXT objects{VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT};
        objects.pNext = &deviceExport;
        deviceExport.pNext = &queueExport;
        queueExport.pNext = &eventExport;
        exportObjects(device, &objects);
        std::printf("MVK export device=%d queue=%d sharedEvent=%d\n", deviceExport.mtlDevice != nullptr ? 1 : 0,
            queueExport.mtlCommandQueue != nullptr ? 1 : 0, eventExport.mtlSharedEvent != nullptr ? 1 : 0);
        VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        imageInfo.imageType = VK_IMAGE_TYPE_2D;
        imageInfo.format = VK_FORMAT_B8G8R8A8_UNORM;
        imageInfo.extent.width = 64;
        imageInfo.extent.height = 64;
        imageInfo.extent.depth = 1;
        imageInfo.mipLevels = 1;
        imageInfo.arrayLayers = 1;
        imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VkImage image = VK_NULL_HANDLE;
        result = createImage(device, &imageInfo, nullptr, &image);
        std::printf("MVK vkCreateImage=%d\n", result);
        if (result != VK_SUCCESS) continue;
        VkMemoryRequirements requirements{};
        getImageMemoryRequirements(device, image, &requirements);
        VkPhysicalDeviceMemoryProperties memoryProperties{};
        getPhysicalDeviceMemoryProperties(gpu, &memoryProperties);
        std::uint32_t memoryType = memoryProperties.memoryTypeCount;
        for (std::uint32_t index = 0; index < memoryProperties.memoryTypeCount; ++index)
            if ((requirements.memoryTypeBits & (1u << index)) != 0 && (memoryProperties.memoryTypes[index].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != 0) {
                memoryType = index;
                break;
            }
        VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocate.allocationSize = requirements.size;
        allocate.memoryTypeIndex = memoryType;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        result = allocateMemory(device, &allocate, nullptr, &memory);
        std::printf("MVK vkAllocateMemory=%d memoryType=%u\n", result, memoryType);
        if (result != VK_SUCCESS) continue;
        result = bindImageMemory(device, image, memory, 0);
        std::printf("MVK vkBindImageMemory=%d\n", result);
        VkExportMetalTextureInfoEXT textureExport{VK_STRUCTURE_TYPE_EXPORT_METAL_TEXTURE_INFO_EXT};
        textureExport.image = image;
        textureExport.plane = VK_IMAGE_ASPECT_PLANE_0_BIT;
        VkExportMetalObjectsInfoEXT textureObjects{VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT};
        textureObjects.pNext = &textureExport;
        exportObjects(device, &textureObjects);
        std::printf("MVK export texture(no imageView, no plane choice)=%d (a private macOS image; the usage of an iOS swapchain drawable needs a real device)\n",
            textureExport.mtlTexture != nullptr ? 1 : 0);
    }
    return 0;
}
