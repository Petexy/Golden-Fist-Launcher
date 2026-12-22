# AMD FidelityFX SDK 1.1.4: the built-in FSR 3.1 and its frame generation

The game's own FSR 3.1 upscaler and FSR 3 frame generation (`runtime/fsr3.cmake`, target `ttt2_fsr3`; every platform
but Android): AMD's FSR 3.1.4 and its optical flow and frame interpolation from the FidelityFX SDK, its Vulkan backend, its FFX API layer and the GLSL of its passes, which the game
compiles when it first needs them (`runtime/src/gpu/vulkan/fsr3/shader_blobs.cpp`).

- Upstream: https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK, tag `v1.1.4`, commit
  `c6efa6bf7f2027b3ec94f28578bb5965eabb9e55`, in its own layout (`sdk/`, `ffx-api/`).
- License: MIT, Copyright (C) 2024 Advanced Micro Devices, Inc. (`LICENSE.txt` here, as upstream's `sdk/LICENSE.txt`;
  also `licenses/FidelityFX-SDK.txt`). Each file keeps its own notice.
- Only what the game builds or compiles. Left out and replaced by our own files in `runtime/src/gpu/vulkan/fsr3/`:
  `ffx-api/src/ffx_provider.cpp` (asks the D3D12 driver for providers and lists FSR 2 and AMD's
  swapchains, which present generated frames themselves: `providers.cpp` lists FSR 3.1 and frame generation, whose
  pictures the game presents) and `sdk/src/backends/shared/ffx_shader_blobs.cpp` with its tables of SPIR-V
  that AMD's Windows-only shader compiler generates (`shader_blobs.cpp` compiles the same permutations with shaderc).
- What AMD writes for MSVC only (`wcscpy_s`, `wcstombs_s`, `_countof`, `__declspec(dllexport)`, `std::wstring_convert`
  from `<codecvt>`) comes from `runtime/src/gpu/vulkan/fsr3/compat.h`, force-included into these files, so that GCC,
  Clang and llvm-mingw's Clang build them as they are. The five FFX API entry points are renamed by the build
  (`ttt2Fsr3CreateContext` ...), so they never meet those of AMD's own DLLs.

## Our changes

Every changed line is marked `ttt2:` in the file; the whole diff against upstream is
`runtime/third_party/fidelityfx-sdk-1.1.4.patch` (`patch -p1` in a copy of the upstream files gives these).

- FSR 3.1.6's one shader fix, from FidelityFX SDK 2.4.0 (`Kits/FidelityFX/upscalers/fsr3/include/gpu/fsr3upscaler/
  ffx_fsr3upscaler_reproject.h`, line 67): the half-precision history sample takes the previous frame's upscale size
  (`ffx_fsr3upscaler_reproject.h`). With it the shaders compute what FSR 3.1.6's do.
- `ffx_fsr3upscaler.cpp`: the Lanczos table is made with `fabsf`. Upstream's `abs(float)` takes the `int` overload
  with the C++ library GCC and Clang use on Linux, which made every weight of the table's first half 1: on GPUs with
  32- and 64-wide waves (AMD's), where the history is resampled through the table, the picture blurred a little more
  each frame.
- `ffx_fsr3upscaler_callbacks_glsl.h`: the luma history image is declared `rgba16f`, the format the upscaler creates
  it in (`R16G16B16A16_FLOAT`); upstream says `rgba8`.
- `ffx_vk.cpp`: the arrays in the backend's scratch memory start 32-byte aligned (one of them holds `alignas(32)`
  structures; Clang's aligned stores crashed on them); device-local memory that is also host-visible is taken where there
  is no other (GPUs that share the processor's memory: without it no context on Turnip or Mali); a barrier on a depth +
  stencil image covers both aspects; `vkGetBufferMemoryRequirements2` (Vulkan 1.1) where the KHR name is missing.
- `ffx_message.cpp`: the application's message callback is called on every platform (upstream: Windows only).
- Frame generation at any place between two frames, and more than one (upstream: one, halfway). `numGeneratedFrames` n
  (1 to 4) writes `outputs[0]` .. `outputs[n - 1]` at 1/(n + 1) .. n/(n + 1) of the way: `ffx_provider_framegeneration.cpp`
  dispatches the interpolation n times after one optical flow; `ffx_frameinterpolation.cpp` keeps the inputs registered
  and records and copies this frame with the last; the shaders (`ffx_frameinterpolation*.h`) take the place from the
  constant block's unused word (`fPhase`) where they had a half. n = 1 computes what upstream does.
- `ffx_provider_framegeneration.cpp`: `%ls` for wide strings (`%s` is a narrow one off Windows), `ull` for `ui64`;
  `ffx_frameinterpolation.cpp`: `fabsf` in the Lanczos table, as above (the table is not used there).
- `ffx_vk.cpp`: the descriptor pool also has the storage buffers frame generation binds (upstream counts five of its six
  sizes), and room for 64 descriptors of a kind in each set, not 512 (more than any shader binds): Mesa's
  RADV reserves the whole pool, 853 MB of video memory for frame generation, 181 MB with this.
- `ffx_types.h`: `FFX_MAX_QUEUED_FRAMES` only when not defined yet (`compat.h`: 8; frame generation counts twice a frame).
- `ffx_api.h`: `FFX_API_ENTRY` only when not defined yet; `ffx_fsr3upscaler.h`,
  `ffx_frameinterpolation.h`, `ffx_opticalflow.h`: their `..._CONTEXT_SIZE` only when not defined yet (a context outgrows AMD's size where `wchar_t` has 4 bytes).
- `backends.cpp`: SDK 2.x's number for the Vulkan backend description (`0x01000003`) is taken beside 1.1.4's: the
  game uses SDK 2.4.0's headers (`../fidelityfx-api-2.4.0`), whose structures are the same.
- `ffx_provider_fsr3upscale.cpp`: `ull` for MSVC's `ui64` literal suffix; `backends.h`, `ffx_provider.h`: include
  paths with the folder's real case (`FidelityFX`, for case-sensitive file systems).

## Files

To update: copy the files from a newer commit, carry the changes over, then write the patch and this table again
(`sha256sum`, `diff -u`).

<!-- TABLE -->
| File | SHA-256 upstream | Here |
|---|---|---|
| `LICENSE.txt` | `82cf74fc23885107c7f69249ac3f1dac55898ff68320eb2c753984cae6b2d78a` | unchanged |
| `ffx-api/include/ffx_api/ffx_api.h` | `408b4203545e8299ed188fbb1d9ddfe0932b73ea6e8b14fe10edcf1f45771561` | changed: `59b1420613f85765966a6deecae0dba8a6ee911aeee7415cbc8ea9def3b46dc5` |
| `ffx-api/include/ffx_api/ffx_api.hpp` | `42470189c0241feca12eed959cf90ade15806bb9ecc578b65f8c20ca9365c34d` | unchanged |
| `ffx-api/include/ffx_api/ffx_api_types.h` | `dee2782813d22047c068e0fb27d1347324f8ce79d280a4672848b3b294cb12fe` | unchanged |
| `ffx-api/include/ffx_api/ffx_framegeneration.h` | `344936dccf49267d4421d1d74dc6db617d0a83c5a9f5991841325e812a38f127` | unchanged |
| `ffx-api/include/ffx_api/ffx_framegeneration.hpp` | `30225b7c0596cff734b7c1fc5217d5ac39ccc629bcccb3bcdeeadbcac317fbcd` | unchanged |
| `ffx-api/include/ffx_api/ffx_upscale.h` | `1155bcdcea9c10e6a95507bc9422ca062a853ac84250f0b09a637a66836b3ac1` | unchanged |
| `ffx-api/include/ffx_api/ffx_upscale.hpp` | `6451754c2539a7e991429a7bd8365bb848f51abebad1982715f345989cc0a234` | unchanged |
| `ffx-api/include/ffx_api/vk/ffx_api_vk.h` | `a50a8d5ff5689a10a6ce378f2df5569fd880c89ec46e8356aaf35eb40512edd9` | unchanged |
| `ffx-api/src/backends.cpp` | `877d505a1c2b624c56434c4705c341ff78c0c27493c9a26b0ee01c89b2e5e0b8` | changed: `bb22d9322258401a8ba967d52cb422df64ddc7a022ba9bb655f72ed2bc3e19ab` |
| `ffx-api/src/backends.h` | `b93c7c41d33e68e50f8bac708780cb42ac9ec53297b15facdf86c7af1f2e7621` | changed: `8df758e68e1c4cd1b02e5c5a4e74c1a48b1fce587ac9a5d068a9d1fc36449388` |
| `ffx-api/src/ffx_api.cpp` | `95c78f444c31cbeb277ec96417132eaa5f1d6720f685f716b4d50662e742dfb8` | unchanged |
| `ffx-api/src/ffx_provider.h` | `22adce3eda551c1cc9ed7ad83fe82d6028c80ceabac73686acecb0f0d9700f6b` | changed: `b5036a114f1b36afb433c7edc8d668c496270caa09627e735d839c8eaa6b181d` |
| `ffx-api/src/ffx_provider_framegeneration.cpp` | `f0e8dda9af646539e7e4239517d9473a08c764e3551c5e8a089623fb94364a08` | changed: `c505f4200b7e654dfffb4fca40da9fa7be8670e13b59e15f3397c9dbff3bfc97` |
| `ffx-api/src/ffx_provider_framegeneration.h` | `cffe5f18dbfbd5e4955fb7b294c513dd4ccf1619a5e92d5636cb133aa81c6fda` | unchanged |
| `ffx-api/src/ffx_provider_fsr3upscale.cpp` | `fed6c5669e2b684f84259b55229b16872ba7a090ef9a656409bfe15430ffd5b8` | changed: `30a19a1332e6c5cd8ffe50df8a1dfce15204ac8f9e6523abea9e5b8861acb10a` |
| `ffx-api/src/ffx_provider_fsr3upscale.h` | `3369566775ddf786c232a13ce49fdfaccc7af445f42571a6b5569ec5dbbd1722` | unchanged |
| `ffx-api/src/validation.cpp` | `1479ceef4d30e15b61a3f25c52fe4f7f1485664f9ca90ca4ae1403f323443430` | unchanged |
| `ffx-api/src/validation.h` | `a12e1a62a87597eb47b2aa86d289de61a9a32eb62a63d6c8943f9ff3cacb167a` | unchanged |
| `sdk/include/FidelityFX/gpu/ffx_common_types.h` | `a19560f837c09f0c990e98b5925b731135d908e372af41c5895cbfa70cc9e5c8` | unchanged |
| `sdk/include/FidelityFX/gpu/ffx_core.h` | `e439aa5f516b2d2ebf070ff1d24561f04fa5f00262a2e4f760764a7d07de7997` | unchanged |
| `sdk/include/FidelityFX/gpu/ffx_core_cpu.h` | `bdb58574cf3ba80803c4198b4661e3a1cd63c877d59833f22bf15962b164a7fe` | unchanged |
| `sdk/include/FidelityFX/gpu/ffx_core_glsl.h` | `01afe5b65549b2c0951b494ca4bf570ee2aa89a64344e4c7d98ef86e6613ab42` | unchanged |
| `sdk/include/FidelityFX/gpu/ffx_core_gpu_common.h` | `0e3c50cb0b4592c051d87e028a1dfa54fbd097942ebb3146964db801dec095d0` | unchanged |
| `sdk/include/FidelityFX/gpu/ffx_core_gpu_common_half.h` | `d10466cbf027c8c23858a25f8e8cbbbf521d29f373db663c9354221651e9a498` | unchanged |
| `sdk/include/FidelityFX/gpu/ffx_core_portability.h` | `a7c3a1c213ec083bec401181036cffe7a222af2c430c0bab6bd8c14e83e8a567` | unchanged |
| `sdk/include/FidelityFX/gpu/frameinterpolation/ffx_frameinterpolation.h` | `9b9280a86a00850e2930fd6e19442d2984aa36964dd22a077a328a573f7b4830` | changed: `b9aa632253d06ddb95352c9a6299fd2619a2b77ef2673a8a51bb1e20001be325` |
| `sdk/include/FidelityFX/gpu/frameinterpolation/ffx_frameinterpolation_callbacks_glsl.h` | `e1e132729a80fe8e812c83d527056a17d62e7d815a79511465bfd1b0f8483095` | changed: `03c409bf1d3ae6eca3aac8e7a5d5eb5cea97ec291481a63941f89af31d95fbc2` |
| `sdk/include/FidelityFX/gpu/frameinterpolation/ffx_frameinterpolation_common.h` | `3e0e8a8109e4ba19441216e1400d52370a37ab7a1520029d5456368df24a22cb` | changed: `ec90f7f968af2d7a1883a9877d16b984b4c376ec9877f0b6f00fe033c54e8c86` |
| `sdk/include/FidelityFX/gpu/frameinterpolation/ffx_frameinterpolation_compute_game_vector_field_inpainting_pyramid.h` | `78b97b96fda75b0aa7c84dde5594eb63883e43c39dc098b8d05c648674a4b16e` | unchanged |
| `sdk/include/FidelityFX/gpu/frameinterpolation/ffx_frameinterpolation_compute_inpainting_pyramid.h` | `dd29e6171180b949342585bdfe70f8f8aec631058b19773432150f48da73d45b` | unchanged |
| `sdk/include/FidelityFX/gpu/frameinterpolation/ffx_frameinterpolation_debug_view.h` | `2ea6e00a345968b50e5aa89f4dbd2c1037eebb97066d9b322de6ed0afa024558` | unchanged |
| `sdk/include/FidelityFX/gpu/frameinterpolation/ffx_frameinterpolation_disocclusion_mask.h` | `5e7fe2cb7a60e838c6f0d2e009db2dfa5e09b2c2813e62726795cfb983bf0ea5` | changed: `d12061cc286aa037e7b3d2287cf7806475b75613f7e2757c621be9de109c12aa` |
| `sdk/include/FidelityFX/gpu/frameinterpolation/ffx_frameinterpolation_game_motion_vector_field.h` | `8f998e6c2a71e70bf54dc02db63cd64df6131ee6508b5dde702cce5320d467b4` | changed: `596282ba3c5608566b65a24ef8f7fb0f0c06c8181985512c9b2195f61d3bc43c` |
| `sdk/include/FidelityFX/gpu/frameinterpolation/ffx_frameinterpolation_inpainting.h` | `42cc6f6b11f98d4c2a827834da9707c43f5bc817f190aeb3b1a071c5b8ca1149` | unchanged |
| `sdk/include/FidelityFX/gpu/frameinterpolation/ffx_frameinterpolation_optical_flow_vector_field.h` | `950e5736eb49d0886f9c5703fa0bccea1210c8834170243f29b3d8a07cd1a8c3` | changed: `cb3e2b618bfa9b170be613b78114df0560bb5293b28e97795e23f21e3bd0172a` |
| `sdk/include/FidelityFX/gpu/frameinterpolation/ffx_frameinterpolation_reconstruct_dilated_velocity_and_previous_depth.h` | `80a8cc026cc9352185ffb7366fbc275f3957b1fef2e1fdf9345509e1188c5ff4` | unchanged |
| `sdk/include/FidelityFX/gpu/frameinterpolation/ffx_frameinterpolation_reconstruct_previous_depth.h` | `64bdc3e1b6e5278955c1ef66ed65918e11e05b1452d7411c6601ea7bd77edbcc` | changed: `5956005416f42c5f91d1c93f614172796c2038dd3414b8bc663c8e2a30ea4930` |
| `sdk/include/FidelityFX/gpu/frameinterpolation/ffx_frameinterpolation_resources.h` | `aa9daea4d768cdc014de54bd42890673ffdef2d7d8cf796c986c2b873ad98ac9` | unchanged |
| `sdk/include/FidelityFX/gpu/frameinterpolation/ffx_frameinterpolation_setup.h` | `b8c785a0b09a8f148f12a19ca928f5a8178e82429c1f32e176ef300ae5e87493` | unchanged |
| `sdk/include/FidelityFX/gpu/fsr1/ffx_fsr1.h` | `5d608d9d0645da03a3aa6c729c5ad990c6f222053eab850b8e218607c1baaa9d` | unchanged |
| `sdk/include/FidelityFX/gpu/fsr2/ffx_fsr2_resources.h` | `455fda0de148f4e2d31f3a10151d0d5312e811fc7f5e5ebdd3acba192abfac0a` | unchanged |
| `sdk/include/FidelityFX/gpu/fsr3/ffx_fsr3_resources.h` | `3e1e2018b140f078330570313b27fb4a6e99caf8a874ff1a0484795180a64408` | unchanged |
| `sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_accumulate.h` | `7212a028c6ff3ca4a76f9d62b7f64f5f5adce0f108067d8995c7bc795234afbc` | unchanged |
| `sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_callbacks_glsl.h` | `875c2b8d8df93716fb46271886c768a9ef40c5ccc11ade39397952b4a4e54321` | changed: `fa376909ef427cf8ef40b8812fb59c0a2b59eea7261c002460c59b7a3b30eea5` |
| `sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_callbacks_hlsl.h` | `85d6250e9b89d431167e98400e6e2db64227769b393c97ca6aad077581179114` | unchanged |
| `sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_common.h` | `4898aa014fef875d3644b9b3bed03f31a963349e17ad553198f87ae8af82cb3f` | unchanged |
| `sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_debug_view.h` | `51849bd2f758e2b15375c6a21633fea2f7433a19eb3d74d1d07f8ead36a695ba` | unchanged |
| `sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_luma_instability.h` | `82d13d21e161732e48b267d28906f067a8df306ead5aeeed65a1ef66b3e06003` | unchanged |
| `sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_luma_pyramid.h` | `fa6eeaf8197b214ee1853d73da3c66cd0c8fc24444a65237b0023bd68f10d887` | unchanged |
| `sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_prepare_inputs.h` | `acae0499b8805c363c105895afc28fc90e549b38c8bffdcbec1cf9e2f842abb0` | unchanged |
| `sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_prepare_reactivity.h` | `ddf7a6d9cd6e357328e972e0b654da977edcb2e337c992b06d6256eeae339e03` | unchanged |
| `sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_rcas.h` | `f1d8a9152bd3ceda8a10dafe44e0c6d27109b345fc4a5704f71c6bf23d6c5cb4` | unchanged |
| `sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_reproject.h` | `d2d01ea2f59658e5494414448f11435879bdac871c3ad7c84b951248bc223702` | changed: `7db59522cdaec07088da9d96490978074197f558a634308dd9d2162be490ed22` |
| `sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_resources.h` | `10c6f7619a6c1ff9983fdff9bac565789b1cda52f97ef60b491498223e7b7097` | unchanged |
| `sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_sample.h` | `e8de656c71b15537ddd891b7485492b7829e6aec1dea96256fbc246c9a7c7366` | unchanged |
| `sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_shading_change.h` | `13e772ff9bd32244fb990704055040f8dbb945c014cc6f0fdbf553188b300e7e` | unchanged |
| `sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_shading_change_pyramid.h` | `b1e94d7cbb1b7d6e4556e4a080577a62fde07efbc8379b52223d322ed4b75912` | unchanged |
| `sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_upsample.h` | `c51f3af61b43fd779a6685202886dbb5dab3bfea989f8b5060c8c9ab4a93207b` | unchanged |
| `sdk/include/FidelityFX/gpu/opticalflow/ffx_opticalflow_callbacks_glsl.h` | `a6105db7ddfee06ab636dcd9a54e783d14e63980b844df64806f642eddce646b` | unchanged |
| `sdk/include/FidelityFX/gpu/opticalflow/ffx_opticalflow_callbacks_hlsl.h` | `9161766e8f639d573591362822b4ff6a06dbbbda4e412ce80d6b7fb12504260b` | unchanged |
| `sdk/include/FidelityFX/gpu/opticalflow/ffx_opticalflow_common.h` | `9d4b9466bf831e7d4a9c1c3e5e61af4977582c4e24439751eca8b866feadb33a` | unchanged |
| `sdk/include/FidelityFX/gpu/opticalflow/ffx_opticalflow_compute_luminance_pyramid.h` | `c5cda3dbbceffe27b9837952b04440a3095fb16fbe15092f8568b5b78f6c6d69` | unchanged |
| `sdk/include/FidelityFX/gpu/opticalflow/ffx_opticalflow_compute_optical_flow_v5.h` | `8360c1840cb067b47485cbef4853392eae5f8826e9de17fa50af746502acb7a0` | unchanged |
| `sdk/include/FidelityFX/gpu/opticalflow/ffx_opticalflow_compute_scd_divergence.h` | `c254d8777507fccfaffdcaad304d5bd484473c0b19f38e35a3d05396537aa7b6` | unchanged |
| `sdk/include/FidelityFX/gpu/opticalflow/ffx_opticalflow_filter_optical_flow_v5.h` | `b4818d2e0ad597d2dcfee9c3d4f2b513f483cebb94098012ececc01a7c126a61` | unchanged |
| `sdk/include/FidelityFX/gpu/opticalflow/ffx_opticalflow_generate_scd_histogram.h` | `0c941d937d2dcb87e423016fb41fe24c39e6b4884c74445e41a276cb282f2351` | unchanged |
| `sdk/include/FidelityFX/gpu/opticalflow/ffx_opticalflow_prepare_luma.h` | `6f3cec87a8ad0d68c2d8bd78e8b0862eea7143e708580946eea85cfbfe5a32a4` | unchanged |
| `sdk/include/FidelityFX/gpu/opticalflow/ffx_opticalflow_resources.h` | `cbb2a75305c6bb45d8efd2dd5b4e471529afed9005a8003eed39a330f2cfa079` | unchanged |
| `sdk/include/FidelityFX/gpu/opticalflow/ffx_opticalflow_scale_optical_flow_advanced_v5.h` | `8e1f3d2e2b98a25e836e1dadb97fcbba5b0b126a2113f1551be45cdc1e696d4d` | unchanged |
| `sdk/include/FidelityFX/gpu/spd/ffx_spd.h` | `d276f32ee18948cb053c991f3c8821f9664c93f12cb2483dd2978f333bca67b2` | unchanged |
| `sdk/include/FidelityFX/host/backends/vk/ffx_vk.h` | `75343f8508cfa609bd79a7deddf2df572f0ff876ead8b5ddd1bd9c46f96f1459` | unchanged |
| `sdk/include/FidelityFX/host/ffx_assert.h` | `d64fb7b916773d2ac96903fc699e438099b8702ecf5ce7aba051bd7e0a109ee1` | unchanged |
| `sdk/include/FidelityFX/host/ffx_error.h` | `511ba2b3d99aaa3ac450de7c548244647df146939a7de105bd85713bde4a36c0` | unchanged |
| `sdk/include/FidelityFX/host/ffx_frameinterpolation.h` | `6851204a5f5fcbb83c9aafa0830859d9e8dacbb028d3e50f8e52e3ce5ca97bbd` | changed: `0f8d39eb174257e24a2b7af67ac6fa00adee096a18494a9358aad4657bfb4f32` |
| `sdk/include/FidelityFX/host/ffx_fsr3.h` | `de42c62316d63475bc2bb3c75831b4a7cf094d85450f3b39d764534038306d72` | unchanged |
| `sdk/include/FidelityFX/host/ffx_fsr3upscaler.h` | `686cf613f70a1b01a9fa1302fb15f896b86cf2a68b069b3f5f2b5c0bcd9ea15b` | changed: `9b96b95109bf3a164b59e16d53786b664d1d9155d932be749d07654ad5bdc64b` |
| `sdk/include/FidelityFX/host/ffx_interface.h` | `0b012be0256c47663905e51fa31873f8bf2c5536c40211e1b01cf117eb5988d6` | unchanged |
| `sdk/include/FidelityFX/host/ffx_message.h` | `48c125292b054be1ad208e36b24fb174a9cae80a3fd780a2cb52c4674e6bf4fe` | unchanged |
| `sdk/include/FidelityFX/host/ffx_opticalflow.h` | `efe99c1a3ea28b7378ed65be369a6582bbe2eaf36d37cbd40bf740bdc224bd78` | changed: `6c58fb66752d6ed752ce853baa20c6f6237a842044dd6fd6ece00ff1234b2e4e` |
| `sdk/include/FidelityFX/host/ffx_types.h` | `057535d46b7241bb25163a21dc4e59b0029f2d3da6a474b1c1028f921d5eb6f8` | changed: `b6d3a31529555ac9f4067d135645bec5642ac4f43bd815518f2fd9a893c2134c` |
| `sdk/include/FidelityFX/host/ffx_util.h` | `efe50400378277356116f0a3989ec69367b08aaae65892fdf3a4cf931a4c7bb8` | unchanged |
| `sdk/src/backends/shared/ffx_shader_blobs.h` | `d139f399b80ebf2f232c3fd64139edd1ea62f4d5f28ff144c3971fffdc5771a4` | unchanged |
| `sdk/src/backends/vk/ffx_vk.cpp` | `9fa430949184fadb357e6949d7564cf0f8e4653ead683a99755a6f15c4a76589` | changed: `b009497202162a5c0836d2e091dddcc4940e6562a983d4b2c1cf3c72f74a45f6` |
| `sdk/src/backends/vk/shaders/frameinterpolation/ffx_frameinterpolation_compute_game_vector_field_inpainting_pyramid_pass.glsl` | `0637a0d5ecf54a5e1b4161dc48db334c1cdf33a6cdd475b5262254d74d8dd506` | unchanged |
| `sdk/src/backends/vk/shaders/frameinterpolation/ffx_frameinterpolation_compute_inpainting_pyramid_pass.glsl` | `0641760d7ccc676c4cfbc8a5b958435933eb523bb736fcdd42d270d05e5cc180` | unchanged |
| `sdk/src/backends/vk/shaders/frameinterpolation/ffx_frameinterpolation_debug_view_pass.glsl` | `a4bc6277a40c00b847ad9b3dbea2114344ddec7caa1b976d83777735d3fab19f` | unchanged |
| `sdk/src/backends/vk/shaders/frameinterpolation/ffx_frameinterpolation_disocclusion_mask_pass.glsl` | `5e8a4eafecc3c4c72ba076e2c45ea066f9abf083f962a55bd62b3a4bdbdec9d1` | unchanged |
| `sdk/src/backends/vk/shaders/frameinterpolation/ffx_frameinterpolation_game_motion_vector_field_pass.glsl` | `30ba7806d9451d89f6568b670eee6f1c6cc0f3fb5d98a89f6fafb75f51595b37` | unchanged |
| `sdk/src/backends/vk/shaders/frameinterpolation/ffx_frameinterpolation_inpainting_pass.glsl` | `0e9e87f6f323c1e7284ea3dd86022035be1db37953a9b988feee57a45d4ffb38` | unchanged |
| `sdk/src/backends/vk/shaders/frameinterpolation/ffx_frameinterpolation_optical_flow_vector_field_pass.glsl` | `30279e09bba6c44051fd0e7d5c7e5e0606ff472c168985fba8250ab1eb6a874e` | unchanged |
| `sdk/src/backends/vk/shaders/frameinterpolation/ffx_frameinterpolation_pass.glsl` | `d7787ed6241e4f5f3951997abf6a35389dd9f215923306c81e8c4b3977c6cd0f` | unchanged |
| `sdk/src/backends/vk/shaders/frameinterpolation/ffx_frameinterpolation_reconstruct_and_dilate_pass.glsl` | `4728c67aeaf2b480668e2a54a5c0acd2780303ccfe86f3056c150bc97a7f52d7` | unchanged |
| `sdk/src/backends/vk/shaders/frameinterpolation/ffx_frameinterpolation_reconstruct_previous_depth_pass.glsl` | `b5fc5291656ed9770e22216fd90dddd354f17891b4ec84d300642c0584556cb5` | unchanged |
| `sdk/src/backends/vk/shaders/frameinterpolation/ffx_frameinterpolation_setup_pass.glsl` | `23f1bd8bb68060c2a5f95cd0261bbc42dce74054690e884bdda33a3aea7aa57e` | unchanged |
| `sdk/src/backends/vk/shaders/fsr3upscaler/ffx_fsr3upscaler_accumulate_pass.glsl` | `73b5be6db479475559d2374957b2854aa6d7f7ddadba76ef5e4ed7f248ea9564` | unchanged |
| `sdk/src/backends/vk/shaders/fsr3upscaler/ffx_fsr3upscaler_autogen_reactive_pass.glsl` | `95991f97c70409cd2783ce7b6866d1fd318e8751c774e1aef6b55f3e470bd81f` | unchanged |
| `sdk/src/backends/vk/shaders/fsr3upscaler/ffx_fsr3upscaler_debug_view_pass.glsl` | `2ed1674f3f42316b1603111155aa042096158a646cb59117d38b6b0ec130c78b` | unchanged |
| `sdk/src/backends/vk/shaders/fsr3upscaler/ffx_fsr3upscaler_luma_instability_pass.glsl` | `423345d36c811237af7a41ef5e6220638f5159952e90fa084aa952ddd267581b` | unchanged |
| `sdk/src/backends/vk/shaders/fsr3upscaler/ffx_fsr3upscaler_luma_pyramid_pass.glsl` | `3e637a702c2cc6b6a222df4327a4ed565f731c6190e958e0ffec5b43741f7ea4` | unchanged |
| `sdk/src/backends/vk/shaders/fsr3upscaler/ffx_fsr3upscaler_prepare_inputs_pass.glsl` | `bdf3b1ca0fdce968afb79f55d667960382139926eccdfdec46e08dbae3982657` | unchanged |
| `sdk/src/backends/vk/shaders/fsr3upscaler/ffx_fsr3upscaler_prepare_reactivity_pass.glsl` | `176f6aa5f2f437487222c7fc057ce858795a6677d6ac3e937a1ce36521c6ddfc` | unchanged |
| `sdk/src/backends/vk/shaders/fsr3upscaler/ffx_fsr3upscaler_rcas_pass.glsl` | `110b409d5e10b16e5a237c13932a707c1c07932bf790e814f1a9d76f02569ad7` | unchanged |
| `sdk/src/backends/vk/shaders/fsr3upscaler/ffx_fsr3upscaler_shading_change_pass.glsl` | `246d24b76e292b7c8c5ba39dfc3a4dff1486701f5fccc6482284afac5a7daaf9` | unchanged |
| `sdk/src/backends/vk/shaders/fsr3upscaler/ffx_fsr3upscaler_shading_change_pyramid_pass.glsl` | `ce34582f454925499523d30d2619e19aefd8f1c091545c37d4ebd8feea91cf55` | unchanged |
| `sdk/src/backends/vk/shaders/opticalflow/ffx_opticalflow_compute_luminance_pyramid_pass.glsl` | `09c878c33ddac648cff4669a8544016e233a5d6784f9ab08fb39085f23a26d3d` | unchanged |
| `sdk/src/backends/vk/shaders/opticalflow/ffx_opticalflow_compute_optical_flow_advanced_pass_v5.glsl` | `43adca846366f513cd65f818de14147cca58f0534fc8f1513b7db2c3f0611bcf` | unchanged |
| `sdk/src/backends/vk/shaders/opticalflow/ffx_opticalflow_compute_scd_divergence_pass.glsl` | `cb01c895ac97f986bcff9174574b2e7a37a913333f505f80f3d161b719a6bbfa` | unchanged |
| `sdk/src/backends/vk/shaders/opticalflow/ffx_opticalflow_filter_optical_flow_pass_v5.glsl` | `a313c2174790efc245ee722c2899f3743fef96ede28709ab636626930b66d4b5` | unchanged |
| `sdk/src/backends/vk/shaders/opticalflow/ffx_opticalflow_generate_scd_histogram_pass.glsl` | `aa831f7f27d7f49ed2da9476b2ad9e0daad79ea6ed59a5166c9ca5ba3ebc2d97` | unchanged |
| `sdk/src/backends/vk/shaders/opticalflow/ffx_opticalflow_prepare_luma_pass.glsl` | `4ce523b2c9596565f836cc1975404aedca0f3341f62d16316ddf9e4e4260218d` | unchanged |
| `sdk/src/backends/vk/shaders/opticalflow/ffx_opticalflow_scale_optical_flow_advanced_pass_v5.glsl` | `82637bbf53fe960034e972fc00d0621dfbca84d91f608c737e2a6d74252fdf77` | unchanged |
| `sdk/src/components/frameinterpolation/ffx_frameinterpolation.cpp` | `a0d322d4753cbf7f174fe945a18aef536c23ec4447a7e127de2fa3f5bbb75969` | changed: `1297d989964802f039d1b85b187a69285e416beb64a13d02d81822f5552a83aa` |
| `sdk/src/components/frameinterpolation/ffx_frameinterpolation_private.h` | `e14534f233c2f824361f303fe9df82a2959dc871a482c064601cda5cc009f150` | changed: `1f70b15a8322b502abe4caba8c871cb4ccb26a4820b656fb73bb855e1237f9e6` |
| `sdk/src/components/fsr3upscaler/ffx_fsr3upscaler.cpp` | `0b1f1227535971a818c6367f1c27f115db682aea4371fa0c15e8dbd3b0ba5764` | changed: `684fe4430f3cca28e4083e0570e95ecf701702c0206d27d86db575907fc2d0b7` |
| `sdk/src/components/fsr3upscaler/ffx_fsr3upscaler_private.h` | `89935ce16720ce8b164538e886df29929716e947b47c72ca3243fed833286bdd` | unchanged |
| `sdk/src/components/opticalflow/ffx_opticalflow.cpp` | `4ffe3b19a4d1dea4f59e08cf2311441c6f3fc847c8ee161343a6aede5b5abb07` | unchanged |
| `sdk/src/components/opticalflow/ffx_opticalflow_private.h` | `7ec5a22c60d5525b1276442e6793c70b0f9ca7770484a4cef1b37031b27a9215` | unchanged |
| `sdk/src/shared/ffx_assert.cpp` | `c84efb3fe942e3c80b6a595cc68e580154d2380717a88f2ac37939e156b27952` | unchanged |
| `sdk/src/shared/ffx_breadcrumbs_list.cpp` | `fbe34fcdda7db272b7cdb97619ba4d800829fcbabd42cac6e9862d7f898de14a` | unchanged |
| `sdk/src/shared/ffx_breadcrumbs_list.h` | `06c6a58888cbb0d9a74b330682adf3ad0a50d4aea8bce8e69e52c2e5b9c724e6` | unchanged |
| `sdk/src/shared/ffx_message.cpp` | `96c5a2d576f0688aa77249bf9a85ff8ce3e85c874ccc3d7d4201693f95818811` | changed: `dafdfd9a091c5d4bb8742c2c604cdf39c690ee237bfee2f3b83d8795ce5d4692` |
| `sdk/src/shared/ffx_object_management.cpp` | `607b93de58b16eaa891056b6664d719699c83f8ba9e039aa1a9e44fcecd1ab09` | unchanged |
| `sdk/src/shared/ffx_object_management.h` | `e388d1af28f4d3f7388e524257b9692be867884cff720414031d9768995bf223` | unchanged |
<!-- /TABLE -->
