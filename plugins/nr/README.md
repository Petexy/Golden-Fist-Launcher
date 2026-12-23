# The neural-rendering plugin (DLSS 5 on RDNA 4, the AMD Radeon RX 9000 series)

The plugin behind `runtime/src/gpu/vulkan/nr_plugin.h`. It runs the network of NVIDIA's DLSS 5 on an AMD RDNA 4 card
inside the game's own Vulkan device, with the DLSSNR-AMD runtime (gitlab.com/mochizuki0323/DLSSNR-AMD, MIT). Nothing
of DLSSNR-AMD and nothing of NVIDIA is in this repository or in a release: the launcher fetches the runtime's source
when the player asks for it and builds this plugin from it on the player's PC, and the network's model files are made
there from the player's own `nvngx_dlssnr.dll` (310.9.16 or 310.8.0) by DLSSNR-AMD's own extractor.

`src/` and `tools/` are our own code (MIT).

## Build

```
cmake -S plugins/nr -B <build> -G Ninja -DTTT2_NR_SOURCE=<source>     # tag v0.1.1-alpha-hotfix
cmake --build <build>                                                 # libttt2_nr.so
python3 -I plugins/nr/tools/build_nr_root.py --source <source> --out <engine root>
```

Needs Vulkan headers and loader and `glslangValidator`. The engine root holds the network's SPIR-V (71 modules) and the
constants they were built with.

On Windows the same commands make `ttt2_nr.dll` with llvm-mingw, from the engine's Windows tree: its host code and its
shaders (66 modules; `--system windows` makes them on another system). AMD's driver there gives a workgroup 32 KB of
shared memory and compiles loops over arrays badly, so that tree's shaders are written for it, and `build_nr_root.py` has
two of its scripts write the loops out. The result is byte for byte what the engine's own build makes. The driver
compiles every shader; the engine's ready machine code (`windows/data/aco`) is not used. The DLL needs nothing but
Windows and `vulkan-1.dll`. Paths are UTF-8 through the interface and inside the engine (`src/nr_paths_win.cpp`).

## The folder the game loads

`runtime/src/gpu/dlss5.h`: `~/.local/share/ttt2/dlss5`, on Windows `%LOCALAPPDATA%\TTT2Ultimate\dlss5`, with a
manifest, `dlss5.json`, of every file's size and SHA-256. The launcher's Get Neural Rendering
(`tools/characters/ttt2char/dlss5.py`) makes it; display.ini's `dlss5 = on` turns it on. For tests, without that folder:
`TTT2_NR=1` with `TTT2_NR_PLUGIN`, `TTT2_NR_ROOT` and `TTT2_NR_WEIGHTS` (`gpu/vulkan/nr.h` lists the rest).

## Motion vectors

A frame with `motion` set runs the engine's temporal path: the network reads its previous answer moved along the
vectors and blends it in. The vectors are backward (where the surface was last frame minus here), in the colour image's
pixels with `motion_scale` 1 / width, 1 / height, the engine's own convention. When the network's grid is not the
picture's, `src/nr_motion.comp` puts them on the network's grid, each network pixel taking the vector of the nearest
surface in its footprint (`depth`, near ~0 unless `depth_inverted`). `motion_offset` is added to every vector first:
with an upscaler the scene is jittered, the vectors are not, and the history is last frame's jittered answer, so the
host gives the jitter's step. History is kept per instance; an instance left out of a frame needs the host's `reset`
after it (several may record in every frame). `style` in the config gives an instance its look.

Read from the environment, for tests: `TTT2_NR_TEMPORAL=off` (every frame alone), `TTT2_NR_STYLE`, `TTT2_NR_TONE`,
`TTT2_NR_STRUCTURE`, `TTT2_NR_STATS=N` (the engine's own GPU timers every N frames).

## The device

Checked by `ttt2_nr_supported`, added by `ttt2_nr_patch_device_create`: Vulkan 1.3, VK_KHR_cooperative_matrix
(e4m3 x e4m3 -> f32, 16x16x16), VK_EXT_shader_float8 with its cooperative matrices,
VK_KHR_workgroup_memory_explicit_layout (8/16 bits), 8/16-bit storage, float16 and int8, the memory model with device
scope, subgroup size control with 32-lane compute, synchronization2, subgroup basic / shuffle / ballot, fp16
round-to-even; pipeline robustness when offered. On Windows also 16-bit integers, and buffer device addresses when offered.
In practice an RDNA 4 card with Mesa 26.2 or newer, on Windows AMD Software 25.10.2 or newer.
