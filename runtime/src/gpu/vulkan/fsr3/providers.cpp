// The provider list of the built-in FSR 3.1, in place of AMD's ffx-api/src/ffx_provider.cpp (left out: it asks the
// D3D12 driver for providers of its own and lists FSR 2 and frame generation, none of which the game builds in).
// One provider here: AMD's FSR 3.1 upscaler (ffx-api/src/ffx_provider_fsr3upscale.cpp) on its Vulkan backend.
#include "ffx_provider.h"
#include "ffx_provider_fsr3upscale.h"

#include <FidelityFX/host/backends/vk/ffx_vk.h>

namespace {
const ffxProvider* const kProviders[] = {&ffxProvider_FSR3Upscale::Instance};
}

const ffxProvider* GetffxProvider(ffxStructType_t descType, uint64_t overrideId, void*) {
    for (const ffxProvider* provider : kProviders)
        if (provider->CanProvide(descType) && (overrideId == 0 || provider->GetId() == overrideId)) return provider;
    return nullptr;
}

const ffxProvider* GetAssociatedProvider(ffxContext* context) {
    return reinterpret_cast<const InternalContextHeader*>(*context)->provider;
}

uint64_t GetProviderCount(ffxStructType_t descType, void* device) {
    return GetProviderVersions(descType, device, UINT64_MAX, nullptr, nullptr);
}

uint64_t GetProviderVersions(ffxStructType_t descType, void*, uint64_t capacity, uint64_t* versionIds,
                             const char** versionNames) {
    uint64_t count = 0;
    for (const ffxProvider* provider : kProviders) {
        if (count >= capacity) break;
        if (!provider->CanProvide(descType)) continue;
        if (versionIds) versionIds[count] = provider->GetId();
        if (versionNames) versionNames[count] = provider->GetVersionName();
        ++count;
    }
    return count;
}

// The Vulkan backend points its frame generation hook here; frame generation is not built in.
FfxErrorCode ffxSetFrameGenerationConfigToSwapchainVK(FfxFrameGenerationConfig const*) {
    return FFX_ERROR_INVALID_ARGUMENT;
}
