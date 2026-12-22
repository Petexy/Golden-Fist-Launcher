# AMD FSR SDK 2.4.0: the FFX API headers

All the game sees of any FSR implementation (`runtime/src/gpu/vulkan/upscale_provider.h`): AMD's public FFX API
(`ffxCreateContext`, `ffxDestroyContext`, `ffxConfigure`, `ffxQuery`, `ffxDispatch`), its Vulkan backend
description, the upscaler's structures and frame generation's. The same calls reach the built-in FSR 3.1 (`../fidelityfx-sdk-1.1.4`) or
AMD's own `amd_fidelityfx_loader_vk.dll` on Windows (FSR 4), which the launcher downloads; no AMD binary is in this
repository.

- Upstream: https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK, tag `v2.4.0`, commit
  `7539ae8b6568ad29ed78a753404351daf3b5cca7`: `Kits/FidelityFX/api/include/`,
  `Kits/FidelityFX/upscalers/include/` and `Kits/FidelityFX/framegeneration/include/`, in the same layout under `api/`,
  `upscalers/` and `framegeneration/`.
- License: MIT, Copyright (C) 2026 Advanced Micro Devices, Inc., at the start of each file (the SDK's
  `docs/license.md` lists these files among its MIT ones). Unchanged.

<!-- TABLE -->
| File | SHA-256 |
|---|---|
| `api/include/ffx_api.h` | `4d9dcf243ef5efbf03340a02f16b51a22053243a22e8a9a0b3ce91c26982b4bf` |
| `api/include/ffx_api.hpp` | `af441486342abfeb189c5672f3216a28446b582ad314ec4e754b81e20bb8a840` |
| `api/include/ffx_api_types.h` | `53f07c113a9ba493f297656e4481b6539aed0afc9f3cc8da682aa477d270c46c` |
| `api/include/vk/ffx_api_vk.h` | `09ac1855bc4c2f711243d6982909385072ca3f8d30db44d1a82ee5bd637832ad` |
| `api/include/vk/ffx_api_vk.hpp` | `7757c3ffa6b1e189bca5eec3b8c93aa8f802386642648a0dfeb8c2c52502e5ba` |
| `framegeneration/include/ffx_framegeneration.h` | `bc78a18aa95f5157b4699b0602700592b624788c5bc55d1762cb46a1b6557ca1` |
| `framegeneration/include/ffx_framegeneration_api_types.h` | `396596af3df63310674e8036abd2ad0fcd061e61334e7a2c76653a2be3c686b4` |
| `upscalers/include/ffx_upscale.h` | `13091e7fe5fd9c82b1fb7c044b9f08f664d9653f599d2ea500738709236fca4d` |
| `upscalers/include/ffx_upscale.hpp` | `52066379fd629080ed5c9a2821627cd7a3b972e6592565c7f3fa54a95404bac0` |
<!-- /TABLE -->
