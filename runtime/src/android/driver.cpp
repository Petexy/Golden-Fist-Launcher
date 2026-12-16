// The app's choice of Vulkan driver on Adreno GPUs (libttt2driver.so, ARM64
// only; GameActivity, DriverStore and the GPU check call it). Android's own
// loader runs only the phone's driver, and Mesa's Turnip
// (tools/android/turnip.sh, in the app's native library folder as
// libvulkan_freedreno.so) needs libraries an app may not load (libhardware,
// libsync): libadrenotools (BSD-2-Clause, fetched pinned by
// tools/android/build.sh) opens a copy of the system's loader in a linker
// namespace of its own, with the driver it loads swapped for Turnip. Its
// dlopen handle is a Vulkan loader the game takes through use_vulkan_driver
// (gpu/vulkan/loader.h). Taken only when Turnip shows a device of its own (on
// a GPU Turnip does not run, or if the swap failed and the phone's own driver
// answers, the game keeps the phone's driver).
//
// A custom driver (one the player installed, files/drivers/ID: DriverStore)
// is opened the same way from its own folder, and tried before it is taken:
// it must be the library that answers (a hook that fails loads the phone's
// own driver without a word), list a device and make one; when the game
// starts, the device the game makes (Vulkan 1.3, its features, a swapchain).

#include <adrenotools/driver.h>

#include <dlfcn.h>
#include <jni.h>
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <sys/stat.h>
#include <sys/sysmacros.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

std::string chars(JNIEnv* env, jstring s) {
    const char* c = s ? env->GetStringUTFChars(s, nullptr) : nullptr;
    std::string out = c ? c : "";
    if (c) env->ReleaseStringUTFChars(s, c);
    return out;
}

std::string version(uint32_t v) {
    return std::to_string(VK_API_VERSION_MAJOR(v)) + "." + std::to_string(VK_API_VERSION_MINOR(v)) + "." +
           std::to_string(VK_API_VERSION_PATCH(v));
}

// The driver's own device, or why not: "" when Turnip answers.
std::string turnip_device(void* loader, std::string& said) {
    auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(loader, "vkGetInstanceProcAddr"));
    if (!gipa) return "the loader copy has no vkGetInstanceProcAddr";
    auto create = reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr, "vkCreateInstance"));
    if (!create) return "no vkCreateInstance";
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Golden Fist Launcher driver choice";
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    VkInstance instance;
    if (const VkResult r = create(&ici, nullptr, &instance); r != VK_SUCCESS) {
        return "no Vulkan instance (VkResult " + std::to_string(r) + ")";
    }
    auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(gipa(instance, "vkDestroyInstance"));
    auto enumerate = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(gipa(instance, "vkEnumeratePhysicalDevices"));
    auto properties2 =
        reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(gipa(instance, "vkGetPhysicalDeviceProperties2"));
    std::string why = "no device (Turnip does not run this GPU)";
    uint32_t count = 0;
    if (enumerate && properties2 && enumerate(instance, &count, nullptr) == VK_SUCCESS && count > 0) {
        std::vector<VkPhysicalDevice> devices(count);
        enumerate(instance, &count, devices.data());
        VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
        VkPhysicalDeviceProperties2 p{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &driver};
        properties2(devices[0], &p);
        if (driver.driverID == VK_DRIVER_ID_MESA_TURNIP) {
            said = std::string(p.properties.deviceName) + ", Vulkan " + version(p.properties.apiVersion) + " (" +
                   driver.driverName + " " + driver.driverInfo + ")";
            why.clear();
        } else {
            why = std::string("the phone's own driver answered (") + driver.driverName + "): Turnip was not loaded";
        }
    }
    if (destroy) destroy(instance, nullptr);
    return why;
}

// Whether the library at `path` is mapped into this process (by its file's device and inode, as /proc/self/maps
// lists them: the path the linker shows may differ from the one given).
bool mapped(const std::string& path) {
    struct stat st {};
    if (stat(path.c_str(), &st) != 0) return false;
    std::ifstream maps("/proc/self/maps");
    for (std::string line; std::getline(maps, line);) {
        unsigned dev_major = 0, dev_minor = 0;
        unsigned long long inode = 0;
        if (std::sscanf(line.c_str(), "%*s %*s %*s %x:%x %llu", &dev_major, &dev_minor, &inode) == 3 &&
            inode == st.st_ino && dev_major == major(st.st_dev) && dev_minor == minor(st.st_dev)) {
            return true;
        }
    }
    return false;
}

// What a custom driver showed: "ok", its device, its Vulkan, its name and information, its version and id
// (tab-separated, DriverStore reads them), or "fail" and why.
struct Shown {
    std::string device, vulkan, name, info;
    uint32_t version = 0;
    int id = 0;
};

// A custom driver tried through the loader libadrenotools opened. `level` 1: it lists a device and makes a plain one
// (the install's check); 2: it makes the device the game makes (Vulkan 1.3 with the features the renderer needs and a
// swapchain: gpu/vulkan/context.cpp, as the GPU check names them). "" when it passes.
std::string custom_device(void* loader, const std::string& library, int level, Shown& shown) {
    auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(loader, "vkGetInstanceProcAddr"));
    if (!gipa) return "the loader copy has no vkGetInstanceProcAddr";
    auto create = reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr, "vkCreateInstance"));
    if (!create) return "no vkCreateInstance";
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Golden Fist Launcher driver check";
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    VkInstance instance;
    if (const VkResult r = create(&ici, nullptr, &instance); r != VK_SUCCESS) {
        return "no Vulkan instance (VkResult " + std::to_string(r) + ")";
    }
    // (The loader opens its driver when the first instance is made: by now the custom one is in, or the phone's own
    // answered in its place.)
    if (!mapped(library)) {
        if (auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(gipa(instance, "vkDestroyInstance")))
            destroy(instance, nullptr);
        return "the phone's own driver answered: the custom driver was not loaded";
    }
    auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(gipa(instance, "vkDestroyInstance"));
    auto enumerate = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(gipa(instance, "vkEnumeratePhysicalDevices"));
    auto properties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(gipa(instance, "vkGetPhysicalDeviceProperties"));
    auto properties2 =
        reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(gipa(instance, "vkGetPhysicalDeviceProperties2"));
    auto features2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(gipa(instance, "vkGetPhysicalDeviceFeatures2"));
    auto families = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(
        gipa(instance, "vkGetPhysicalDeviceQueueFamilyProperties"));
    auto extensions = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(
        gipa(instance, "vkEnumerateDeviceExtensionProperties"));
    auto create_device = reinterpret_cast<PFN_vkCreateDevice>(gipa(instance, "vkCreateDevice"));
    auto device_proc = reinterpret_cast<PFN_vkGetDeviceProcAddr>(gipa(instance, "vkGetDeviceProcAddr"));
    std::string why;
    uint32_t count = 0;
    if (!enumerate || !properties || !families || !extensions || !create_device || !device_proc) {
        why = "the driver lacks Vulkan 1.0's functions";
    } else if (const VkResult r = enumerate(instance, &count, nullptr); r != VK_SUCCESS || count == 0) {
        why = "it lists no device (VkResult " + std::to_string(r) + ")";
    } else {
        std::vector<VkPhysicalDevice> devices(count);
        enumerate(instance, &count, devices.data());
        const VkPhysicalDevice physical = devices[0];
        VkPhysicalDeviceProperties p;
        properties(physical, &p);
        shown.device = p.deviceName;
        shown.vulkan = version(p.apiVersion);
        shown.version = p.driverVersion;
        if (properties2 && p.apiVersion >= VK_API_VERSION_1_2) {
            VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
            VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &driver};
            properties2(physical, &p2);
            shown.name = driver.driverName;
            shown.info = driver.driverInfo;
            shown.id = static_cast<int>(driver.driverID);
        }
        uint32_t n = 0;
        families(physical, &n, nullptr);
        std::vector<VkQueueFamilyProperties> family(n);
        families(physical, &n, family.data());
        uint32_t graphics = UINT32_MAX;
        for (uint32_t i = 0; i < n && graphics == UINT32_MAX; ++i)
            if (family[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) graphics = i;
        const float priority = 1.0f;
        VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queue.queueFamilyIndex = graphics;
        queue.queueCount = 1;
        queue.pQueuePriorities = &priority;
        VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &queue;
        // (The game's device: what it cannot do without, gpu_check.cpp's "Needed".)
        VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f12};
        f12.pNext = &f13;
        const char* swapchain = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
        if (graphics == UINT32_MAX) {
            why = "its device has no graphics queue";
        } else if (level >= 2) {
            uint32_t e = 0;
            extensions(physical, nullptr, &e, nullptr);
            std::vector<VkExtensionProperties> list(e);
            extensions(physical, nullptr, &e, list.data());
            bool has_swapchain = false;
            for (const auto& x : list) has_swapchain |= std::strcmp(x.extensionName, swapchain) == 0;
            std::string lacks;
            const auto need = [&](bool ok, const char* what) {
                if (!ok) lacks += std::string(lacks.empty() ? "" : ", ") + what;
            };
            if (p.apiVersion < VK_API_VERSION_1_3 || !features2) {
                need(false, "Vulkan 1.3");
            } else {
                features2(physical, &f2);
                need(has_swapchain, "a swapchain");
                need(f12.bufferDeviceAddress, "bufferDeviceAddress");
                need(f13.dynamicRendering, "dynamicRendering");
                need(f13.synchronization2, "synchronization2");
                need(f13.shaderDemoteToHelperInvocation, "shaderDemoteToHelperInvocation");
            }
            if (!lacks.empty()) {
                why = "it lacks what the game needs: " + lacks;
            } else {
                // (Only what is needed asked for; the game asks for more, each only where the driver offers it.)
                f12 = VkPhysicalDeviceVulkan12Features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &f13};
                f12.bufferDeviceAddress = VK_TRUE;
                f13 = VkPhysicalDeviceVulkan13Features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
                f13.dynamicRendering = f13.synchronization2 = f13.shaderDemoteToHelperInvocation = VK_TRUE;
                f2 = VkPhysicalDeviceFeatures2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f12};
                dci.pNext = &f2;
                dci.enabledExtensionCount = 1;
                dci.ppEnabledExtensionNames = &swapchain;
            }
        }
        if (why.empty()) {
            VkDevice device = VK_NULL_HANDLE;
            if (const VkResult r = create_device(physical, &dci, nullptr, &device); r != VK_SUCCESS) {
                why = std::string(level >= 2 ? "it cannot make the game's device" : "it cannot make a device") +
                      " (VkResult " + std::to_string(r) + ")";
            } else if (auto destroy_device =
                           reinterpret_cast<PFN_vkDestroyDevice>(device_proc(device, "vkDestroyDevice"))) {
                destroy_device(device, nullptr);
            }
        }
    }
    if (destroy) destroy(instance, nullptr);
    return why;
}

std::string clean(std::string s) {
    for (char& c : s)
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return s;
}

} // namespace

// A custom driver (`library` in `folder`, the app's files/drivers/ID) through libadrenotools, tried at `level`
// (custom_device): its loader's dlopen handle in handle[0] (0 when it did not pass) and what it showed:
// "ok\tDEVICE\tVULKAN\tNAME\tINFO\tVERSION\tID" or "fail\tWHY". `hooks`: the app's native library folder.
extern "C" JNIEXPORT jstring JNICALL Java_io_github_petexy_goldenfist_DriverStore_openCustom(
    JNIEnv* env, jclass, jstring hooks, jstring folder, jstring library, jint level, jlongArray handle) {
    const std::string hook_dir = chars(env, hooks) + "/", dir = chars(env, folder) + "/", name = chars(env, library);
    void* loader = adrenotools_open_libvulkan(RTLD_NOW | RTLD_LOCAL, ADRENOTOOLS_DRIVER_CUSTOM, nullptr,
                                              hook_dir.c_str(), dir.c_str(), name.c_str(), nullptr, nullptr);
    Shown shown;
    const std::string why = loader ? custom_device(loader, dir + name, level, shown)
                                   : "libadrenotools could not open it (this phone's system or the file)";
    jlong taken = 0;
    std::string said;
    if (why.empty()) {
        taken = static_cast<jlong>(reinterpret_cast<intptr_t>(loader));
        char hex[16];
        std::snprintf(hex, sizeof hex, "0x%08x", shown.version);
        said = "ok\t" + clean(shown.device) + "\t" + shown.vulkan + "\t" + clean(shown.name) + "\t" +
               clean(shown.info) + "\t" + hex + "\t" + std::to_string(shown.id);
    } else {
        said = "fail\t" + clean(why);
    }
    env->SetLongArrayRegion(handle, 0, 1, &taken);
    return env->NewStringUTF(said.c_str());
}

// Turnip through libadrenotools: its loader's dlopen handle in handle[0] (0 when not taken) and what was found.
// `folder`: the app's native library folder (Turnip and libadrenotools' hook libraries are there).
extern "C" JNIEXPORT jstring JNICALL Java_io_github_petexy_goldenfist_GameActivity_openTurnip(JNIEnv* env, jclass,
                                                                                            jstring folder,
                                                                                            jlongArray handle) {
    const std::string dir = chars(env, folder) + "/";
    void* loader = adrenotools_open_libvulkan(RTLD_NOW | RTLD_LOCAL, ADRENOTOOLS_DRIVER_CUSTOM, nullptr, dir.c_str(),
                                              dir.c_str(), "libvulkan_freedreno.so", nullptr, nullptr);
    std::string said;
    std::string why = loader ? turnip_device(loader, said) : "libadrenotools could not open it";
    jlong taken = 0;
    if (why.empty()) {
        taken = static_cast<jlong>(reinterpret_cast<intptr_t>(loader));
    } else {
        said = why;
    }
    env->SetLongArrayRegion(handle, 0, 1, &taken);
    return env->NewStringUTF(said.c_str());
}
