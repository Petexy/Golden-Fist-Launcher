# Snapdragon Game Super Resolution 1

Qualcomm's spatial upscaler, one fragment shader (`runtime/src/gpu/vulkan/gsr1.h` compiles it when the game starts).
The file here is as Qualcomm has it. The game changes its text in memory before compiling: the GLSL version and two
settings on, a precision word Vulkan's GLSL does not take, and two numbers held inside a half float's range
(`gsr1.cpp`, `fragment_source`).

- Upstream: https://github.com/SnapdragonGameStudios/snapdragon-gsr, commit
  `d926f074bcb9d714e179f1ce0fcb9ee2eeb5074e`, in the same layout.
- License: BSD-3-Clause, Copyright (c) 2023-2025 Qualcomm Innovation Center, Inc. (`LICENSE`, also
  `licenses/Snapdragon-GSR.txt`). Unchanged.

| File | SHA-256 |
|---|---|
| `LICENSE` | `bc496633d3db8c6ca1362216ec382d361b69c7d5518acd6bbfd91503febfb3ef` |
| `sgsr/v1/include/glsl/sgsr1_shader_mobile_edge_direction.frag` | `0863ca68eaf10909ae5cf8455fb077497f80437580aa8e291aaca7529061934d` |
