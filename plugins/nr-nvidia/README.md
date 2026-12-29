# NVIDIA neural-rendering plugin (`plugins/nr-nvidia`)

Implements `runtime/src/gpu/vulkan/nr_plugin.h` (ABI v5) for NVIDIA Ada Lovelace (RTX 40) and newer GPUs on Linux using [OpenDLSS-NR](https://github.com/maanHimself/OpenDLSS-NR) (MIT) over **GLSL cooperative-matrix FP8** shaders.

> **Note:** This is a reimplementation backend (`OpenDLSS-NR`), **not** NVIDIA's native NGX DLSS 5 runtime. No NVIDIA binaries, headers, or weights are included in this repository.

## Why GLSL cooperative-matrix instead of PTX
OpenDLSS-NR's PTX route (`VK_NV_cuda_kernel_launch`) runs in standalone benchmarks, but triggers `NVRM: Xid 13` (Class `0xc9c0`) inside TTT2's command buffer on RTX 4060 (driver `620.85.02`). The plugin therefore defaults to the GLSL cooperative-matrix route (`DLSS5VK_PTX_*=0`, `DLSS5VK_CHAIN=0`, `DLSS5VK_NO_PTX_MLP=1`), with `overwrite=0` so environment overrides remain possible.

## Untouched AMD files
`runtime/src/gpu/vulkan/nr_plugin.h`, `plugins/nr/`, and `tools/characters/ttt2char/dlss5.lock.json` are left **byte-identical** so existing AMD RDNA 4 `recipe_id` hashes never change.

## Build & run

Needs Vulkan headers with `VK_EXT_shader_float8` (tested: `vulkan-sdk-1.4.357.0`), volk in `<opendlss-nr>/tools/volk`, a recent glslang (OpenDLSS-NR pins 16.6.0; Ubuntu 24.04's cannot compile its FP8 shaders).

```bash
R=$PWD; O=/path/to/OpenDLSS-NR   # diff applies to commit 9d08f41
git -C $O apply $R/plugins/nr-nvidia/opendlss-nr.diff
git clone --depth 1 --branch vulkan-sdk-1.4.357.0 https://github.com/zeux/volk $O/tools/volk

# OpenDLSS-NR's kernels, into the plugin's root
mkdir -p /path/to/root/shaders
for f in $O/shaders/*.comp; do
  glslangValidator -V --target-env vulkan1.3 -I$O/shaders $f -o /path/to/root/shaders/$(basename $f .comp).spv
done

# Weights from your own nvngx_dlssnr.dll (310.9.16 verified)
python3 plugins/nr-nvidia/tools/extract_weights.py --dll /path/to/nvngx_dlssnr.dll --out /path/to/model

cmake -S plugins/nr-nvidia -B build-nr-nvidia -DTTT2_NR_NV_SOURCE=$O
cmake --build build-nr-nvidia -j

TTT2_NR=1 TTT2_NR_PLUGIN=$R/build-nr-nvidia/libttt2_nr.so TTT2_NR_ROOT=/path/to/root \
  TTT2_NR_WEIGHTS=/path/to/model/manifest.json ./"Tekken Tag Tournament 2"
```

`TTT2_NR_ROWS` (host, default 480) sets the picture network's height. The launcher does not build this backend.

`nr_nv_preprocess.comp` and `nr_nv_composite.comp` derive from OpenDLSS-NR's demo shaders (MIT, see its `LICENSE`).

## Measured performance (RTX 4060, Linux driver `620.85.02`)
| Stage | Network size | GPU time/frame | Notes |
| --- | --- | --- | --- |
| `Picture` | `848x480` | `7.46–7.75 ms` | 6 dynamic resolutions reuse 1 cached graph in `2 ms` |
| `Heads` | `1280x720` | `16.02–16.14 ms` | Optional (`TTT2_NR_HEADS=1`) |
| `Stage` | `848x480` | reuses `Picture` graph | Optional (`TTT2_NR_STAGE=1`, every 2 frames) |
