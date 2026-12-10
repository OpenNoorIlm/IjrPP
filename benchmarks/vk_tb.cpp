// vk_tb.cpp - headless Vulkan bring-up testbench: instance, device
// enumeration, properties, logical device. Prints results and returns 0.
#include <vulkan/vulkan.h>
#include <cstdio>

int main() {
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "ijr-vk-tb";
    app.applicationVersion = 1;
    app.pEngineName = "ijr";
    app.engineVersion = 1;
    app.apiVersion = VK_API_VERSION_1_0;

    VkInstanceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;

    VkInstance inst = VK_NULL_HANDLE;
    VkResult r = vkCreateInstance(&ci, nullptr, &inst);
    if (r != VK_SUCCESS) { printf("vkCreateInstance failed %d\n", r); return 1; }

    uint32_t count = 0;
    vkEnumeratePhysicalDevices(inst, &count, nullptr);
    if (count == 0) { printf("no devices\n"); vkDestroyInstance(inst, nullptr); return 2; }

    VkPhysicalDevice dev = VK_NULL_HANDLE;
    vkEnumeratePhysicalDevices(inst, &count, &dev);

    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(dev, &props);
    printf("device: %s api %u\n", props.deviceName, props.apiVersion);

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci{};
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = 0;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;

    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;

    VkDevice device = VK_NULL_HANDLE;
    r = vkCreateDevice(dev, &dci, nullptr, &device);
    if (r != VK_SUCCESS) { printf("vkCreateDevice failed %d\n", r); vkDestroyInstance(inst, nullptr); return 3; }
    printf("device created OK\n");

    vkDestroyDevice(device, nullptr);
    vkDestroyInstance(inst, nullptr);
    printf("VULKAN TB OK\n");
    return 0;
}
