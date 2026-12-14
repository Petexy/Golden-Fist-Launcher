// The app's choice of Vulkan driver on Adreno GPUs (libttt2driver.so, ARM64
// only; GameActivity and the GPU check call it). Android's own loader runs
// only the phone's driver, and Mesa's Turnip (tools/android/turnip.sh, in the
// app's native library folder as libvulkan_freedreno.so) needs libraries an
// app may not load (libhardware, libsync): libadrenotools (BSD-2-Clause,
// fetched pinned by tools/android/build.sh) opens a copy of the system's
// loader in a linker namespace of its own, with the driver it loads swapped
// for Turnip. Its dlopen handle is a Vulkan loader the game takes through
// use_vulkan_driver (gpu/vulkan/loader.h). Taken only when Turnip shows a
// device of its own (on a GPU Turnip does not run, or if the swap failed and
// the phone's own driver answers, the game keeps the phone's driver).

#include <adrenotools/driver.h>

#include <dlfcn.h>
#include <jni.h>
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <cstdint>
#include <cstdio>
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

} // namespace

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
