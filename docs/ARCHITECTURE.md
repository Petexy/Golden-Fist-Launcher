# Standalone port architecture

Goal: a native Linux x86-64 Tekken Tag Tournament 2 (Wii U, EU v16) that runs
**without CPU emulation, without Cemu**, and whose code can be freely modified
afterwards. Decided 2026-10-01. (Since then also for Windows, and for Linux on
64-bit ARM.)

```
Tekken.rpx ──► cafe-recomp ──► generated/*.cpp  (one C++ function per guest function)
                                      │
                 runtime/ (native Cafe OS: coreinit, gx2→Vulkan, snd, vpad, fs)
                                      │
                 PPC_FUNC(sub_...) overrides of guest functions ──► ttt2 (ELF x86-64 or ARM64)
```

## Why our own recompiler

nWiiURecomp lifts *basic blocks* that return to a dispatch loop with an
instruction budget and an interpreter fallback: an accelerated emulator, built
for hosting inside Cemu. A port wants *function-level* output (the
XenonRecomp / N64Recomp model): `bl` is a C++ call, `blr` a return, every guest
function a named, overridable C++ function. (nWiiURecomp was evaluated first
and is not used.)

## Facts the design rests on

Measured on the v16 RPX with `build/recomp/cafe-census`:

| Fact | Consequence |
| --- | --- |
| `.symtab` holds 205,140 sized `STT_FUNC` symbols that partition `.text` exactly (0 overlaps, 5 gaps); names are stripped | Function boundaries are given, not guessed |
| 29,769,084 instructions, **0 undecodable words** in any function | No data islands inside code |
| 190 instruction variants, standard Espresso set incl. paired singles; no `sc` | All OS access is through the 508 imports |
| Game writes GQR5 (`mtspr 901`) | Quantized `psq_l/psq_st` need real GQR state |
| 470,080 `bctrl`, 8,775 `bctr`; 106,292 relocations take function addresses | Indirect calls go through a guest-address → host-function table |
| Switches are `lis/addi; mtctr; bctr` into an in-function table of `b`s (222 functions) | `bctr` with known in-function targets becomes `switch` + `goto` |
| ~1,000 branches enter the save/restore-register helpers at `0x0913D06C..0x0913D3F4` mid-sequence | Branch targets inside another function become alternate entry functions |
| Entry calls an undefined weak symbol (address 0) behind a guard | Null calls trap with a diagnostic |
| Only 79,507 functions / 6.0M instructions (20.3%) are reachable from the entry point and address-taken functions | Compile the reachable set optimised; the rest cheaply, logging if ever called |

Every stored code address in an RPL carries a relocation, which is what makes
the reachability bound sound.

## Generated code conventions

- Guest state: `PPCContext` (r0–r31, f0–f31 as paired doubles, CR as eight
  fields, LR, CTR, XER, FPSCR, GQR0–7, reservation).
- Guest memory: one 4 GiB host reservation; guest address `a` is `base + a`.
  Data stays big-endian; loads/stores byte-swap. On Linux the base is at a
  2 MiB boundary and the reservation asks for transparent huge pages
  (`MADV_HUGEPAGE`): the GPU imports it (below), and amdgpu walks an
  imported range page by page at each submission; with 4 KiB pages that
  took the "gpu" thread from 7 % to 44 % of a core in the kernel during a
  fight. Unasked, a kernel set to "madvise" (SteamOS) gives it none and one
  set to "always" only while whole 2 MiB blocks are free (after a boot).
  A PC short of free memory takes the huge pages away again: the GPU's reads
  are no use the kernel sees, so it splits them to swap the memory out and
  each submission reads it back as 4 KiB pages. At 240 Hz the presentation
  thread (a submission per refresh) then went from 13 % to 45-63 % of a core,
  the extra frames were skipped and the title ran at 52-55 frames/s. A
  thread ("memory", `keep_guest_memory_fast`) therefore reads a byte of
  every page of the imported ranges once a second and gives the blocks
  without a huge page one (`MADV_COLLAPSE`, Linux 6.1; the kernel's page map,
  `PAGEMAP_SCAN` from Linux 6.7, says which). A block made over moves memory
  under the GPU's mapping: the driver waits for the GPU and each submission
  that overlaps the change starts again and maps the whole range anew. On a
  PC short of memory the kernel also compacts memory for every block, so
  blocks made one after another held the game at 3-10 frames/s while it
  caught up, or stopped it. The compaction is therefore done first on a
  64 MB reserve of the thread's own; its blocks are given back one at a time
  right before a block of the ranges is made over, in bursts of up to 0.1 s
  with a second between them. Passes that make none, or in which the
  kernel says it has no memory (even if they make a few), wait 1, 2, 4,
  then 8 s: each such answer costs a round of compaction and reclaim that
  takes the coldest pages of the PC, and on a PC that short a pass a second
  pushed the game's own code and data out of memory for minutes (27-55
  frames/s, worse than without the thread). A block the kernel turns down
  in three passes in a row (busy: a driver that pins the memory it imports;
  or refused) is left alone, as asking again would fail every pass for as
  long as the game runs; four of them, in turn, are asked again 30 s later,
  then after 60, 120 and every 240 s, and one made gives all a fresh start
  (`runtime/src/memory_keeper.h`, tested by `memory_keeper_test`). The log's
  "memory:" lines say how the memory stands at the start, when huge pages
  are missing, every ten seconds while more come back, and when it is whole
  again; each kind of failure (no free memory, the memory limit, pinned or
  refused blocks) once.
- Every guest load and store is a volatile access (`ppc_ops.h`): guest memory
  is shared between guest threads, so the compiler must perform each access
  in program order. With plain loads clang compiled a guest spin-wait
  (`lwz; cmpwi; bne` to itself) into a single read and the game's worker
  handshake broke. `build/tests/memory_model_test` guards this.
- Each function: `void sub_XXXXXXXX(PPCContext& ctx, uint8_t* base)`, emitted
  as a weak alias of `sub_XXXXXXXX_orig`, so user code can replace any function
  by defining it, and still call the original.
- Imports: calls to stub addresses become calls to
  `cafe_import_<module>_<name>`. The runtime defines the implemented ones;
  generated weak defaults stop with "unimplemented import" for the rest.
- Planned: a names file mapping addresses to readable names as they are
  identified.

## Runtime (native Cafe OS)

Implemented in host C++, no guest-code interpretation:

1. **coreinit**: heaps, threads (guest thread = host thread), mutex /
   condition / semaphore / event / alarm / message queue, time, OSDynLoad,
   filesystem mapped onto the extracted content directory, save directory
   under `~/.local/share/ttt2/`.
2. **gx2 → GPU** (see below): GX2 implemented natively, writing PM4 command
   buffers that a command processor executes against a Latte register file
   and hands to a rendering backend: Vulkan, or null for headless runs.
   Latte shaders the game ships are translated to GLSL and compiled to
   SPIR-V at run time; tiled surfaces are detiled.
3. **snd_core / snd_user → host audio**: AX voices mixed natively and
   played through SDL3 (see the audio section below).
4. **vpad / padscore → SDL3 gamepads and the keyboard**: the GamePad, and
   up to four Pro Controllers for other players (below, *Players*).
5. **nsysnet / nlibcurl / nn_\***: offline stubs.

Cemu and decaf-emu were references for the system's and the GPU's behaviour,
and Dolphin's interpreter is the instruction tests' oracle; no code from them
is in this repository. Facts such as structure layouts, register values and
the processor's estimate tables come from their reverse engineering and
hardware measurements.

Guest threads are host threads; every kernel object is examined and changed
under one kernel lock. A blocked thread sleeps on a *wait channel* keyed by
the object it waits for (a mutex, condition, semaphore, event, message
queue, thread queue or thread, by guest address; or the interrupt lock,
display, GPU, alarm schedule), and waking an object notifies only its
channel. With one shared condition variable every mutex unlock and every
OSRestoreInterrupts woke all ~40 of the title's blocked threads: the title's
allocator locks a mutex per allocation, and the boot-time loading screen
took ~17 s of herd wake-ups for 0.9 s of work (now ~1 s; CPU use fell from
~5 cores to a quarter of one). On Windows a timed wait (OSSleepTicks, the
alarm thread, waits with a timeout, the renderer's wait for a presentation
image) sleeps whole milliseconds, rounded up (`host/timed_wait.h`):
llvm-mingw's libc++ rounds a timed wait down and returns at once below a
millisecond, so its own loop to the deadline spun on the lock (a
1 ms OSSleepTicks took a whole core for its millisecond).

System libraries the title loads with OSDynLoad are implemented the same
way: `swkbd` (software keyboard) and `erreula` (error viewer) have no UI
yet, so a request for text is confirmed with the title's own initial text
and an error is printed and acknowledged. An OSDynLoad export the runtime
lacks still gets an address; calling it stops with its name.

### GX2 and the GPU

```
GX2 (runtime/src/gx2/) ──PM4──► command buffers in guest memory
                                     │ GX2Flush / display lists
                                     ▼
command processor thread (runtime/src/gpu/) ── Latte register file
   draws, clears, copies, swaps ──► Backend (Vulkan; null when headless)
   timestamps, GPU-written memory, swap/flip counts ──► guest
```

- GX2 writes real PM4 packets, big-endian, into the command buffer pool
  GX2Init receives, used as a ring, or into display lists. Context states
  work as on hardware: register writes are shadowed into the
  GX2ContextState while it is current and loaded back with LOAD_* packets.
  Operations the console performs with GX2-internal shaders (clears,
  surface copies, resolves, scan-buffer copies, swaps) are runtime-defined
  packets (opcodes 0x01-0x08) carrying the GX2 structures the title passed.
- Addresses in command buffers are guest virtual addresses; the title never
  translates addresses itself.
- Surface layouts (size, alignment, pitch, mip offsets, tile mode) come from
  AMD's address library in its R600 variant (MIT, pinned in
  `dependencies.lock.json`, `third_party/addrlib`), with the console's
  parameters, because the title allocates from them and ships pre-tiled
  textures laid out by them.
- Fetch shaders are generated as real Latte microcode (little-endian, the
  GPU's order), so the shader translator reads vertex layouts from one
  format whether GX2 or the title produced them.
- The display flips frames at 59.94 Hz, honouring the swap interval;
  GX2GetSwapStatus reports what the title paces its loop on.
- GX2CopySurface with an unaligned linear (LINEAR_SPECIAL) surface on
  either side is a synchronous CPU copy, as on the console: the title
  copies each texture out of one staging buffer and reuses the buffer at
  once. Other copies go to the GPU in order.
- GX2Invalidate's CPU flag (and DMA engine transfers) tell the renderer the
  CPU wrote memory (`gpu::cpu_wrote`); SURFACE_SYNC packets are GPU cache
  operations only. The title flushes the whole texture cache several times
  a frame, which says nothing about what changed.
- A texture over a render target of a different format with the same
  element size is copied from it, reinterpreted: the title compresses
  textures on the GPU by rendering each 4x4 block as one texel (BC1 over
  R16G16B16A16, BC3 over R32G32B32A32_UINT) and samples the memory as BC1
  or BC3, every mip level from its own target.
- The title never uses multisampled render targets and never issues a
  stream-out "draw opaque" (it does not import GX2DrawStreamOut); neither
  is implemented.

### Audio

Every 3 ms AX frame (`runtime/src/os/ax.cpp`) mixes each playing voice,
runs the title's frame callbacks, passes each device's output through the
device final-mix callbacks (48 kHz planar 32-bit buffers in 16-bit range:
TV 6 channels, GamePad 4 x 2) and plays the TV's channels 0-1 as stereo
(`runtime/src/host/audio.cpp`, SDL3). A voice reads PCM16, PCM8 or
DSP-ADPCM from guest memory at its 16.16 rate ratio (relative to AX's
32 kHz renderer), linearly interpolated, scaled by its volume envelope and
mixed into each device channel by its device mix; volumes ramp by their
per-sample deltas. Frames are steady 3 ms ticks, as on the console: the
title's sound engine fills its voices from its own threads, and frames run
in bursts at the device's demand read audio it has not written yet (that
silenced half of the output after the intro). With a device the tick is
nudged by at most 0.5% to keep ~2048 frames queued, following the device's
clock (in practice by a few hundredths of a percent); if the queue runs dry
(start-up, a stall) silence refills it at once.

The title's CRI ADX2 middleware decodes and mixes in software and outputs
5.1 at 44.1 kHz through six looping PCM16 voices of 2,880 samples; their
device mixes fold them to TV stereo, and their volume envelopes come from
the MIX library (`snd_user.cpp`: input levels in 0.1 dB, ramped over one
frame). No voice sends to the aux (effect) buses, so AXFX effects are
never run; filters are accepted and not applied.

### Latte shaders

`runtime/src/latte/` decodes Latte microcode (control flow, ALU groups,
texture and vertex fetches, subroutines) and translates it to GLSL
(`translate.cpp`). Each invocation runs as one thread of the console GPU:
GPRs are integer `ivec4`s that float instructions bit-cast, an ALU group
reads every operand before it writes, PV/PS carry the previous group's
results, and DX9-style `MUL`/`MULADD`/`DOT4` treat 0 × anything as 0. The
per-thread active mask and push/pop stack are variables, so every clause
is guarded and the jumps that only skip inactive threads are dropped;
DX10 loops become `while` loops with `break`. Relative register addressing
(`R[base + AR]`, used by loops over register arrays such as the main
menu's depth-of-field blur) goes through `rel_load`/`rel_store`, which
switch over the program's registers (`SQ_PGM_RESOURCES.NUM_GPRS`) so the
register file is only ever indexed by constants: indexing it directly
made the driver keep all 128 registers in scratch memory, and that one
blur took 16.5 ms a pass at 1440p (now 0.07 ms; every shader the title
uses through a match compiles with no scratch memory, checked with
`RADV_DEBUG=shaderstats`). What the microcode does not
decide (vertex semantics, the VS→PS parameter linkage, texture types,
render target number types, alpha test, point sprites, stream-out) comes
from the register file (`environment.cpp`) and is part of the shader key.
The fetch shader is inlined at `CALL_FS`.

Shaders read guest memory directly through buffer device addresses
(`shader_abi.h`): vertex buffers (decoded and endian-swapped in the
shader), uniform blocks (raw little-endian, as the title stores them) and
buffer fetches; stream-out (`MEM_STREAM`) writes guest memory the same
way. A uniform block read at fixed indices (`block_mask`) is a uniform
buffer binding instead, bound where the draw's constants are: guest
memory, a frame record, the upload ring or the video memory copies of
stream-out draws (`Renderer::locate_bytes`, which must know every buffer
a draw's constants can point into). A block in none of them is read as
zeros, and the log says so: issue #171, where the fighters' dirt and water
went missing on discrete GPUs because the video memory copies were left
out. `cafe-shader translate <dump dir>` translates and compiles every
draw recorded with `TTT2_DUMP_SHADERS`.

### Vulkan renderer

`runtime/src/gpu/vulkan/`: Vulkan 1.3 with dynamic rendering, push
descriptors and extended dynamic state; one pipeline per shader pair,
attachment formats and blend state.

- Guest memory (MEM2, MEM1) is imported with VK_EXT_external_memory_host,
  so the GPU reads the title's buffers in place. Stream-out writes it
  from vertex shaders (skinned fighters, text); the first draw after a run
  of stream-out draws ends the rendering pass for a barrier, which a pass
  cannot hold, so the draws reading the output see all of it.
- Ways around what a driver lacks (phones, the Android emulator), each
  taken only then and named in a `ttt2: GPU: ways around` line (memory
  kept in step by hand in the `guest memory` one); a PC's
  GPU has everything and takes none (`TTT2_GPU_FORCE=sets,mremap,bc,streamout,noncoherent`
  forces them for tests, and `fullfloat` FSR 3's full-precision shaders;
  `rays` and `nofsr` make the device without ray queries and without FSR's
  optional features, which a computer's otherwise always has where the card can;
  `swapstorage`, `swapimages`, `swapmode`, `noswap` refuse swapchains,
  below).
  Without push descriptors, descriptor sets from pools per command-buffer slot, reset when its submission is done.
  Without host import and placed mapping (VK_EXT_map_memory_placed;
  ARM64 Linux uses it), host-visible device memory whose mapping is moved
  onto the guest addresses with `mremap`: whole where the driver maps it
  from a page boundary (kgsl, the Adreno kernel driver, moves no part of
  a mapping: ERANGE), else from the first page boundary in it
  (gfxstream's mappings start inside a page: 3840 bytes before one with
  SwiftShader, 4096 or 8192 with 16 KiB pages, seen; guest memory then
  starts that far into the allocation), the old range kept inaccessible,
  in pieces where the driver has no 1 GiB allocation, checked both ways
  at start (`GuestMemory::move_here`) by transfer commands and by a
  compute shader reading and writing through the device address, as
  draws do (memory that loses those words stops the game there, with
  what each check saw).
  Without memory that the processor caches and the GPU sees through those
  caches (`guest_memory_type.h`: Adreno GPUs whose kernel driver shares
  none, kgsl without `ADRENO_IOCOHERENT`: the 610, the 702 and the 619 of
  the Snapdragon 480 and 695), guest memory is cached and not coherent,
  and kept in step by hand (`guest_caches.cpp`), as on the console: before
  each draw what its shaders can read there (`Renderer::keep_in_step`: the
  uniform blocks, buffers and vertices the constants name) is written back
  (`dc cvac`), a line once per submission of the title; what a stream-out
  draw writes is written back and dropped (`dc civac`); and what the title
  reads of it, it asks for with `DCInvalidateRange`. The first MiB is
  checked that way at start. No light by rays there. Uncached memory, the
  other choice, is taken only for a moved mapping with nothing better (the
  title then takes seconds for a picture; the GPU check refuses it).
  `TTT2_GPU_FORCE=noncoherent` takes this way on a phone that has both. On
  a PC it tests it: the GPU gets a memory of its own that holds only what
  was written back for this submission, all else a pattern, and the title
  a pattern where the GPU wrote until it asks. In a practice fight on
  llvmpipe the pictures and the fighters' state were those of a run
  without it, per frame 10.5 MB written back (0.1 MB of it changed since
  the last time) and 2.8 MB given to stream-out in 6 submissions, no line
  written by both sides; with the vertices left out the picture was black.
  The time it takes is in the log (`MB of guest memory written back`). Not
  yet run on such a phone.
  Without textureCompressionBC, BC1-5
  decoded by a compute shader of our own on upload into RGBA8, R8 or RG8
  (the hardware interpolates in more than 8 bits: up to 1/255 apart).
  Without vertexPipelineStoresAndAtomics (no store from a vertex shader),
  a stream-out draw's writes are a compute pass before it
  (`stream_out.cpp`): its vertex shader translated as a compute shader
  (`compute_stream_out`: the built-ins become variables), one invocation
  per vertex (the draw's 32-bit indices read by device address, the
  restart index skipped) and instance; a bare stream-out draw is that
  pass alone, one that also rasterises is drawn after it by the vertex
  shader without its stores. Latte writes each vertex at its index, so
  the order does not matter; the values are the vertex shader's to
  rounding (compiled apart; measured in fights on RADV and the emulator:
  88-90 % of the words bit-identical, of the rest about 83 % 1 ulp, 14 %
  2-4 ulp, 2 % 5-64 ulp, and 58 to 1731 words a run more than 64 ulp
  (1731 of 8.0 million in one, relative difference at most 7.2e-6), the
  largest difference of any word 0.0039; frames 0.014-0.18 % of pixels
  apart, at edges). SwiftShader (the Android
  emulator's `-gpu swiftshader_indirect`) crashes making a pipeline whose
  pixel shader leaves most of its register array unwritten (relative
  addressing clears only the registers it names and the clause
  temporaries, not the rest of 128): there every register is cleared
  (`clear_all_registers`). On gfxstream (the emulator's `-gpu host`),
  what shaders read and write by device address in host-visible memory
  was coherent with the processor only in its cached kinds (uncached
  ones lost 1-4 % of the words both ways; transfer commands did not):
  every buffer the processor shares is taken cached
  (`cached_host_memory`). On an AMD Linux host the emulator offers cached
  kinds only with `-feature -VulkanAllocateDeviceMemoryOnly`; without
  them the program says so (a `gfxstream offers no cached memory` line
  naming the flag) and guest memory lands in an uncached video-memory
  kind: measured with the earlier transfer-only check, the start-up
  check stopped the game (exit 70) for one range in some runs and passed
  in others (then the title ran at 0.1 frames/s, the GPU faulting on
  addresses lost that way); the check by shader is meant to stop it
  every time (not yet run on the emulator).
  `TTT2_GPU_AB=start[,interval[,rounds]]` (with `TTT2_FPS=120`) renders
  a frame again natively and each way around (`bench.cpp`) and saves the
  TV images, `ab_<round>_<n>_<way>.png`, to compare ("gamepad-view": with
  the GamePad's own picture drawn, which must not change it). Stream-out written
  again ("so", "so-compute") is first filled with ones ("so-filled-only",
  filled and not written: the control); as a replay reads the title's
  data as it is by then (fighters a little further on), those frames are
  compared with each other, not with the native one, and "so-check"
  (`TTT2_SHADOWS=0`) compares compute's data with the vertex shaders',
  word by word.
- Where Vulkan comes from. Linux links the system's Vulkan loader. On
  Windows and Android the renderer (and the built-in FSR 3) calls Vulkan
  through function pointers (volk, MIT, fetched pinned when building)
  that `loader.cpp` fills from the first Vulkan call on. On Windows they
  come from the PC's `vulkan-1.dll`, which graphics drivers bring: one from
  before Vulkan 1.3 has none of 1.3's functions among its exports (a
  program linked with them does not start there), but hands out the
  driver's by name. Without that DLL, without a driver, or with one that
  has no Vulkan 1.3 the game stops with a line that says to install the
  graphics card's newest driver; the launcher's setup says so before it
  builds (`launcher/windows/vulkan_check.py`, which asks the drivers in a
  process of its own and lets a PC through whose drivers do not answer).
- Which Vulkan driver (Android only). Android's own loader opens only
  the phone's driver, and Adreno phones' drivers (Qualcomm's) often have
  Vulkan 1.1 or 1.2, which the renderer cannot use, where Mesa's Turnip
  driver has 1.3 (the test phone's Adreno 618: Qualcomm's 1.1.128,
  Turnip 26.3.2 1.3.363 with BC textures and push descriptors). So on
  Android `loader.cpp` fills the pointers from a driver library the app
  opened (`use_vulkan_driver`, a `dlopen` handle such as libadrenotools'
  or a `vkGetInstanceProcAddr`), else from the library named by
  `TTT2_VULKAN_DRIVER` (a loader's `vkGetInstanceProcAddr`, a desktop
  driver's `vk_icdGetInstanceProcAddr` or an Android driver's `HMI`
  module, as Turnip built for Android has only that), else from the
  system's `libvulkan.so`. Device functions come from the driver itself
  (no loader in between). A driver library on its own has no
  window surfaces (no loader): `adb shell` runs are offscreen.
  `tools/android/turnip.sh` builds Turnip from a pinned Mesa release
  (SHA-256 checked) with the NDK, without Mesa's android-strict filter
  (it hides VK_EXT_map_memory_placed: with it Turnip maps guest memory in
  place itself, no way around at all on the Adreno 618, as fast as the
  moved mapping); of Mesa only the lines around our one change to it are
  in the repository (`tools/android/turnip-linear-buffers.patch`). On
  Android the phone's allocator decides how a swapchain image lies in
  memory, and Mesa reads that out of Qualcomm's private buffer handle,
  which it knows by a word the Snapdragon 8 Elite's allocator, by reports to
  Mesa, no longer writes. Turnip then drew tiled and compressed (UBWC) into a buffer of
  plain rows: a black screen with thin repeating bands on the Adreno 830
  (issue #178). With the change, a buffer Mesa knows nothing about that is
  too small for the compressed layout is taken as the plain rows it holds;
  phones whose handles have the word are not touched.
  When no GPU qualifies on Android the program says, for each, what its
  driver lacks of 1.2 and 1.3 and, on an Adreno GPU with its own
  driver, that Turnip would run the game. The player can also install
  a driver (libadrenotools' package format: a `.zip` with `meta.json`,
  or a `.so`; docs/LAUNCHER.md#vulkan-driver): it is opened the same
  way, from its own folder, checked in the `:check` process before it
  can be chosen, and tried again as the game starts (a device made with
  the game's features); a driver that fails there, or ends the process,
  leaves the game on Automatic. A driver libadrenotools could not hook
  is caught by looking for its library in `/proc/self/maps` (the
  phone's own driver answers in its place otherwise).
- Guest memory is system memory, which a discrete GPU reads over the bus,
  4 bytes at a time (uncached on some: NVIDIA documents pinned host memory
  so). On RADV a fight frame takes about 3.3 ms at any resolution; slower
  links or uncached reads multiply what skinning costs: per vertex about
  112 dword reads of bone matrices, 28 of vertex data and 20 stores, and
  16-20 reads for each draw of the skinned vertex (issues #45, #48). So on
  a discrete GPU (`shadows.cpp`) the stream-out buffers of 1 MiB or more
  in use (the title's four skinning buffers, which it writes about every
  other frame) get copies in video memory, made at a swap. A stream-out
  draw that writes every byte of its vertices (the translator's
  `stream_out_complete`: each dword of the stride at the top level of the
  main program; not indexed, one instance) writes the copy, and its range
  goes back to guest memory with a `vkCmdCopyBuffer` at the barrier after
  the run (finished by the next barrier, and before the submission
  retires: the CPU and anything reading in place see the same bytes as
  before). A vertex buffer reads the copy only when every byte the draw
  can fetch (the index range, base vertex and stride, plus the
  translator's `vb_extent`: what the fetch shader, called first and
  indexed by the vertex index, reads past a vertex's start) was written
  there in the last 4 frames (skinning reads each vertex's state from a
  buffer it wrote 1-3 frames before) and 250 ms, and not since announced as
  written by the CPU (`cpu_wrote`) or a render target's write-back, nor
  overwritten by stream-out in place; anything else reads guest memory. A
  draw using guest memory under a copy back not yet finished gets a
  barrier first. The stream-out draws writing video memory read their
  buffer resources and uniform blocks (bone palettes; the dirt and water
  of `ForDirtyParam`) from copies the CPU writes into host-visible video
  memory as the draw is built (as interpolation's records do), uniform
  blocks bound from there in place. Replays (120 fps) do not run the skinning
  draws (stream-out draws that draw nothing), so they read none of those
  inputs in place.
  The 10 s statistics add a `video memory:` line (copies, reads from video
  and guest memory and why, replays' reads included, constants copied,
  vertex data the skinning still reads in place).
  `TTT2_SHADOWS=0` reads everything in place; `TTT2_SHADOW_CHECK=1`
  compares every copy with guest memory once each frame finished, and `=2`
  also draws each such stream-out draw the old way into guest memory
  (without copies back), comparing both paths' output.
- Submission is asynchronous: command buffers (8 in turn) and upload
  memory (8 chunks of a 256 MiB host buffer) are tracked on a timeline
  semaphore and reused once the GPU has finished with them. The command
  processor never waits; a retirement thread performs what the guest can
  observe (retired timestamps, end-of-pipe memory writes, finished
  frames) in command order once the GPU work before it has finished, so
  buffers the guest reuses after a wait are no longer read.
- Render targets and depth buffers are GPU images keyed by address,
  format and size (the title aliases memory between differently sized
  targets). A texture is an image per resource: copied from a render
  target at its address if the GPU wrote that last, otherwise detiled from
  guest memory and reloaded when the CPU writes it and its hash changes.
  Depth buffers sampled as textures are copied through a buffer. A slot a
  shader samples with nothing bound reads zeros (a 1x1 image), as on the
  GPU: Fallen Garden's and Heaven Garden's water draws have one, and
  skipping them left those stages without water.
- Targets and textures the title stopped using are freed
  (`Renderer::evict_unused`, every 60 title frames): textures not bound
  for 30 s (`kUnusedFrames`), and targets not used for as long whose
  memory holds newer data (the CPU's, or another target's rendered later;
  the others hold what only the GPU rendered and stay), once the GPU has
  finished with them. Each match loads fighters, stages and effects at
  other addresses: kept, their images took about 1.3 GB more video memory
  an hour, and the scans over every target (thousands a frame) slowed the
  command processor until after a few hours the game ran in slow motion.
- Write-back: the title reads some render targets with the CPU, as the
  console's GPU renders into guest memory. Its exposure averages the scene
  down to one element of a 64x64 target and reads it two frames later
  (three targets in turn); with nothing there it read black and turned the
  exposure up, which washed stages out (Odeum of Illusions: a white floor,
  white spotlights). Small colour targets at the title's size (up to
  64 KiB, stored as in guest memory) are copied to staging memory at the
  end of each submission that wrote them (before a frame's replays) and
  tiled into guest memory by the retirement thread once it finished,
  before the CPU can see that it has. The staging memory is CPU-cached
  where the driver has such memory: read element by element from
  write-combined memory, the tiling kept that thread ~12% busy. Larger
  ones are copied back only while the title says it reads them
  (`gpu::set_cpu_read_targets`): CUSTOMIZE > PAINT's 256 x 256 targets
  (below, Paint without a GamePad).
- Detiling (`gpu/tiling.cpp`) uses addrlib once per 8×8 micro tile: in
  thin single-sample modes every micro tile has the same internal layout
  (verified against per-element addrlib, `TTT2_CHECK_TILING=1`).
- The TV scan buffer is blitted, letterboxed, to an SDL3 window
  (`runtime/src/host/window.cpp`, on the process's main thread).
- The Wii U GamePad's own picture is not drawn (`gpu::gamepad_view`):
  nothing shows it. In a fight (the touch screen's command panels: 18
  draws a frame), at the select screens (about 80) and in CUSTOMIZE's
  menus (about 150) the title renders it into a target of its own (854 x
  480); the renderer leaves out the draws into that target alone (no
  depth, no stream-out) and the copy to the GamePad's scan buffer, and
  logs how many it left out. The target is the GamePad's own when the
  title copies it to the GamePad but not to the TV, in that frame or the
  one before. In the main menus and in CUSTOMIZE > PAINT the GamePad gets
  the TV's own picture, so nothing more is drawn there; `title/paint.cpp` turns
  the view on while PAINT is open all the same (where the GamePad's touch
  screen is used), and `TTT2_GAMEPAD_VIEW=1` always (captures of it). Nothing
  the title reads comes from that target (no CPU read-back, no texture or
  copy from it: checked over menus, select, fight, customization), and
  `TTT2_GPU_AB`'s "gamepad-view" renders a frame again with it drawn: the
  TV's picture is the same to the bit.
- Upscaling: targets the size of the screen and its halvings (heights 720,
  368, 192, 96) get images 1, 1.5, 2, 3 or 4 times larger (display.ini's
  resolution or `TTT2_SCALE`, else enough to cover the display, 2 on 1080p
  and 1440p, 3 on 4K). Shadow maps, the GPU's texture-compression targets
  and the GamePad screen keep the title's size. Passes into upscaled
  targets scale the viewport, scissor and point size; pixel shaders see
  `gl_FragCoord` in the title's pixels; textures copied from upscaled
  targets stay upscaled, and shaders scale texel coordinates, size queries
  and texel offsets for them (`DrawConstants` carries the scale and a
  per-stage mask). Copies between images of different scale are filtered
  blits. At 1.5 a title pixel covers one or two image pixels: sizes round
  up (`scaled()`; an odd size ends in half a pixel), a mip level's copy is
  clamped to the image's level (whose sizes halve the rounded one), a
  scissor edge e becomes ceil(1.5e − 0.5) (the pixels whose centres it
  covers), a texel fetch reads image texel floor(1.5c + 0.5), and a size
  query gives level 0's size divided by 1.5, rounded, then halved to the
  level. At the whole scales each of these is the exact product (or
  quotient).
- Android also draws below the title's size, at 0.5 (640x360) and 0.75
  (960x540), by the same means; a texel fetch there reads image texel
  floor(s·c + s/2), the one under the title texel's middle. Its Automatic
  is the screen's size at most, 1920x1080 at most (1.5 on screens 1080
  pixels high or more, else 1). The launcher's Settings > Display >
  Graphics sets the resolution and 120 fps together (Low 960x540, Medium
  1280x720, both at 60 fps; High Automatic with 120 fps) and the first
  start picks one by the GPU its GPU check names. On a Snapdragon 732G
  (Adreno 618, Turnip) a fight runs at 50 fps at 960x540, 42 at 1280x720.
- Upscaler (display.ini's upscaler; FSR on computers only; `gpu/vulkan/upscale.cpp`,
  `upscale_motion.cpp`, `upscale_provider.cpp`): the TV image and its HUD
  depth buffer are drawn at the output scale (`upscale_to`), every other
  screen-sized target at the render scale. The upscaler's slot is the
  title's stretch of its finished 3D scene (the composite, as wide as the
  title's dynamic width) into the TV image, found by strict rules once a
  frame; FSR writes the TV image there in the stretch's place, and the HUD
  is drawn over it at the output size. FSR gets the composite, the scene's
  depth (not inverted, infinite far), motion vectors (the scene's depth
  reprojected with this and the last frame's camera from the title's
  constants, and with the stage's own step: the title's camera does not turn
  in a fight, the stage does, in its draws' world matrices, while the ground
  of an endless stage does not, so the top bit of the scene's stencil keeps
  which of the two each pixel is, and the title's own use of that stencil gets
  the other seven: it counts the surfaces of a Tag Assault's glowing partner
  and of the menus' beams of light there and draws them where it is not 0;
  then the fighters' velocity pass drawn again over it, which
  the title leaves out with its motion blur where its main thread or the GPU
  works 95 % of a 60 Hz frame or more, so `title/fighter_vectors.cpp` keeps
  it while the upscaler runs, and with it the stage's own people, whom the
  title skins with stream-out draws too but leaves out of that pass: a scene
  draw whose vertex buffer 1 was written by a stream-out draw of its frame is
  drawn again as well, against the vertices the same draw read a frame before;
  people farther off are flat pictures stepping through a texture's cells, which
  no vector describes: where such a draw changes its cell (constant block 8's
  texture offset jumps), its pixels go into FSR's reactive mask;
  render pixels, y down) and the jitter (FSR's
  Halton (2, 3) sequence, a viewport offset on the scene's draws and those into its depth buffer alone, on while FSR runs). It comes through
  AMD's FFX API: `fsr3` is the built-in FSR 3.1 (FidelityFX SDK 1.1.4 in
  `runtime/third_party`, its shaders compiled with shaderc the first time
  and kept in the cache folder's `fsr`), the same on Linux and Windows;
  `fsr4` is AMD's signed DLLs (the launcher downloads them; on x86-64 Linux
  through ffx-vk-linux, which the launcher's Get FSR 4 builds there: see
  [FSR 4 on Linux](#fsr-4-on-linux)) when they offer an FSR 4 for the GPU,
  else the built-in with a line saying why.
  The context is made at the start for the largest render size, with
  dynamic resolution (the scene's width changes without losing history);
  FFX's Vulkan backend reuses its views and descriptors three dispatches
  later, so a dispatch waits for the one three before. Where FSR does not
  run (no vectors in a frame, a failure) our bilinear stretch takes its
  place and its next frame starts without history; where no slot is found
  the title's own stretch draws. A cut starts it again too: the title's own
  word for it, or a jump of the camera (`camera_cut.h`: more than 1.5 m in a
  frame, but not up to 5 m with hardly a turn, nor where it goes on like the
  frame before's step: a camera flies through intros and menus with 1.5 to 4 m
  a frame, a cut is mostly 10 m and more). Extra frames (Frame interpolation, below)
  go through the same slot: their camera and world matrices come from the
  blended constants the replay draws with, their fighters stand as in their
  title frame, and the vectors go to the picture drawn last, whichever it
  was. All pictures share one history and one context, in the order drawn (a
  title frame, its extra frames, the next title frame): with a history for
  each phase, still scenes flickered more at 60 Hz (each history settles a
  little differently; in motion there was no difference to see), each took
  its own video memory (45 MB for FSR 3 from 640x360 to 1920x1080), and one
  had to start again whenever extra frames had been left out. The extra frames' jitter is a part of the sequence away from their
  title frame's. Unblended extra frames and those of a cut show their title
  frame's finished picture. The view window's replay stays out of it (the
  title's stretch, no jitter), and FSR's time counts in the rules that leave
  extra frames out. One screen, Fight Lab's COMBOT TUNING, shows its scene in
  a part of the picture, a monitor, and draws it last, over the interface: the
  same quad, viewport and textures, with other corners. An upscaler writing
  the whole TV image there covered the interface, so the slot is a quad that
  reaches the screen's edges (`Renderer::scene_in_part`: its corners, read as
  for the 16:9 box below). In a part of the screen FSR and GSR 2 upscale the
  scene into their own picture, which the title's quad then samples in place
  of the scene (`Upscale::part_pass`); with GSR 1 and bilinear the quad
  samples the scene itself, filtered. No frames are generated there
  (`extra_frames = fsr`). Logs: `ttt2: upscale: <implementation>, version <v>,
  <render> -> <output>` at the start and every 10 s `ttt2: upscale: N
  frames, X ms each on the GPU, M fallbacks; E extra frames as well, R that
  show their title frame's picture`.
- Neural rendering, DLSS 5's (display.ini's `dlss5 = on`, on RDNA 4 (AMD
  Radeon RX 9000 series) alone; `gpu/vulkan/nr.h` has the whole story,
  `plugins/nr/README.md` the plugin, [DLSS 5](#dlss-5) where it comes from):
  a plugin runs a network on the scene's own picture before the title's post effects,
  at the render size and so before the upscaler. It takes the upscaler's
  vectors and depth (`upscale_vectors()`: made once a pass for both), keeps
  its own GPU time out of the title's clock samples
  (`gpu::leave_untimed()`), and allows only generated extra frames. The
  fighters' heads get a second run (`gpu/vulkan/nr_heads.h`, `nr_heads.cpp`):
  the spheres the title tests hits on heads against (player +2168 + 8 * 24)
  go with the frame's commands (`title/fighter_heads.cpp`, `kHleFighterHeads`),
  each head's box is enlarged into a cell of a picture of its own (two side by
  side, two by two in a tag), with an instance, vectors and history of its
  own, and what the network changed there goes over the first run's by the
  distance from the head. A partner waiting outside follows the lead with his
  spheres though he is not drawn: his move (`Co_Change_Kam`) tells.
  A third run (`gpu/vulkan/nr_scenery.cpp`) gives the
  stage alone the network's natural look, on the title's finished picture
  (before the upscaler) at 480 rows: the fighters (the mask the vectors' pass
  leaves) are cut out of what the network is given and filled from round them,
  or it lights them with a glow that stays on the sky beside them. It runs
  in every second frame; in between the last change is moved along the
  vectors. Together 12 to 13 ms of the GPU a frame on an RX 9060 XT at
  2560x1440 (Mesa). Where the GPU steadily misses 60 frames a second the
  speed guard (`gpu/vulkan/nr_guard.h`) leaves parts out for the rest of the
  run, never the other way. A plugin that fails in play is out of the run too:
  `Renderer::neural_off()`.
- Frame generation (display.ini's `extra_frames = fsr`, computers only;
  `gpu/vulkan/framegen.cpp`): the frames between the title's made by AMD's
  FSR 3 frame generation from the finished pictures, in place of drawing the
  frame again (Frame interpolation, below). It is the FidelityFX SDK 1.1.4's
  in `runtime/third_party`, through the same FFX API as the built-in FSR 3.1
  and without AMD's swapchain: it writes images of ours, which present.cpp
  shows as it shows drawn ones, the real frame last, so the delay is the
  same. Its inputs are the upscaler's: the picture before the HUD (the
  slot's output, with GSR 1 a copy of the TV image; without an upscaler our
  own stretch makes it there), the
  finished TV image (where the two differ by more than 10 % in a channel is
  HUD, and this frame's pixel is taken as it is, so the HUD stays sharp and
  steps at 60), the scene's depth and the motion vectors with the fighters'
  own. AMD's shaders make one picture, halfway; ours take the place on the
  way, so 180 and 240 work too, one optical flow for all pictures of a frame.
  Nothing is logged and nothing drawn again. The fighters move in these
  pictures (drawn extra frames show the real frame's pose), but what has no
  vectors is guessed from the pictures: a fighter whose pose jumps within a
  frame (a hit) shows twice, half transparent, in that one picture, hit
  texts and sparks blend, swaying plants close to the camera double at their
  edges. A cut or a frame before it without a 3D scene: the pictures are
  this frame's own; no 3D scene (2D menus): none. GPU time of a title
  frame, drawn against generated (RX 9060 XT, a fight on Tulip Festival,
  2026-12-22; the title and all its extra frames):

  | Picture | 120, drawn | 120, generated | 240, drawn | 240, generated |
  |---|---|---|---|---|
  | 1920x1080 | 2.0 ms | 3.4 ms | 3.7 ms | 4.8 ms |
  | FSR 3, 640x360 to 1920x1080 | 2.7 ms | 3.2 ms | 5.0 ms | 4.0 ms |
  | FSR 4, 640x360 to 1920x1080 | 4.2 ms | 3.9 ms | 7.9 ms | 4.7 ms |
  | 2560x1440 | 2.5 ms | 5.1 ms | | |
  | FSR 3, 1280x720 to 2560x1440 | 3.9 ms | 5.0 ms | | |
  | FSR 4, 1280x720 to 2560x1440 | 6.3 ms | 6.2 ms | | |

  So at 120 it is no way to save GPU time, except a little with FSR 4; at
  240 it is one with either upscaler, as a drawn frame pays for the upscaler
  again and a generated one does not. Its share grows with the output's pixels and hardly shrinks with a simple
  scene. On a Raphael integrated GPU it takes about 14 ms at 1920x1080, on an Adreno 740 10 to 11 (with GSR 1 from 960x540): too
  slow, extra frames are left out as with drawn ones, and when a try ten
  seconds later finds the same, they are drawn for a minute, then a try of 32
  frames decides again, with twice the rest after each that fails, up to 16
  minutes (a log line each). Where its context cannot be made or the driver
  lacks storage image formats they are drawn for the whole run. On the command processor a frame's extra pictures
  cost 0.6 ms in place of 1.3 to 1.6 at 120, 1.5 in place of 3.3 to 4.1 at
  240. AMD's machine-learning frame generation (FSR 4, a Windows DLL for the
  Radeon RX 9000) is not used. Logs: `ttt2: frame generation: <implementation>,
  ...` at the start, `ttt2: frame generation: off: <why>; extra frames are
  drawn` or `rests for N minutes: <why>`, every 10 s its frames, GPU time and resets. `tests/framegen_smoke.cpp`
  checks and times it on a GPU without the game.
- Upscalers of one picture (`gsr1`, `bilinear`; every system;
  `upscale_spatial` in `gpu/vulkan/upscale.cpp`, `gpu/vulkan/gsr1.cpp`): in
  the same slot, with the HUD at the output size, one triangle drawn straight
  into the TV image in the stretch's place, so that a tiling GPU stores no
  picture in between. No jitter, no motion vectors, no history, none of FSR's
  device features, and the title's motion blur is left to the title (it goes
  off where the main thread or the GPU is late, as without an upscaler). Each
  drawn extra frame is upscaled on its own. With `extra_frames = fsr` the
  vectors and the fighters' pass are made as without an upscaler, only while
  frames are generated, and the TV image is copied before the HUD for the
  generation. `gsr1` is Qualcomm's Snapdragon GSR 1, its
  fragment shader as published (`runtime/third_party/snapdragon-gsr`) with a
  few words of its text changed when it is compiled: Vulkan's GLSL version, its
  uniform block and edge direction on, and two numbers held inside a half
  float's range (Qualcomm's precision; on faint edges infinity times 0 would be
  a broken pixel). Where the driver refuses it, the bilinear stretch with a line
  saying why. The picture's columns and rows are taken as they come. The
  title takes columns from its scene (down to 640 of 1280) where its two
  clock samples a frame say the GPU is slow, and a phone's always is: its
  clock is low while it has little to do. From 640x360 that left 320x360
  pixels. So with these and `gsr2` the samples of a frame are all of one
  moment (`gpu::leave_frames_untimed`) and the scene stays 1280 wide, while
  the GPU's own time is under 11 ms a title frame; over 14 ms the title
  decides again (`upscale_swap`). On Android an automatic
  output is 1920x1080 at most, and the swapchain is no larger than that. An
  Adreno 740 at 680 MHz takes 0.24 ms for GSR 1 into 1920x1080 and 0.09 ms
  for the bilinear stretch (`tests/gsr1_smoke.cpp`, which also counts pixels
  further from the bilinear stretch than GSR 1 may go: none). A fight's
  whole frame there (Tulip Festival, two of the title's fighters, 2026-12-22):
  7.0 ms at 1280x720, 8.2 at 1920x1080, 6.8 with GSR 1 from 960x540 to
  1920x1080, 12.0 with FSR 3 between the same sizes (FSR itself 4.3): FSR 3
  costs such a GPU more than drawing the larger picture. On an Adreno 618,
  to 1280x720: 18.4 ms native, 17.3 with GSR 1 from 960x540, 16.7 with the
  bilinear stretch.
- `gsr2` (every system; `gpu/vulkan/upscale_gsr2.cpp`, `gsr2.cpp`):
  Qualcomm's Snapdragon GSR 2, for phones and handhelds. One picture cannot
  tell an edge from its steps: GSR 1 sharpens those of a 640x360 scene. GSR 2
  gathers several frames as FSR does, in FSR's place in the slot
  (`upscale_dispatch`) with the same jitter, depth and motion vectors, so
  extra frames, frame generation, cuts and changes of size work as with FSR.
  Two fragment passes, Qualcomm's files with a few words changed in memory:
  the vectors with the depth's edges at the render size, then the picture
  and the history in one pass. Two settings are ours: the filter is held as wide as for a
  stretch of 1.3 (at 2 its weight goes through zero between the scene's
  pixels: a grid of dots on moving fighters), and a pixel takes the vector
  of the nearest to the camera of 3 x 3 (a fighter's outline smooth, not in
  steps). It has no sharpening. Where it cannot be made: GSR 1, with a line
  saying why. On the Adreno 740 above, 960x540 to 1920x1080, its first
  version took 7.8 ms a whole frame (GSR 1 6.8, FSR 3 12.0). A phone's
  device has one more feature for it, storage images of more formats (the
  vectors are RG16F).
- Android: the command processor and the retirement thread keep to the
  cores that are not the slowest (`host::keep_to_fast_cores`,
  sched_setaffinity; phones' kernels mostly lack the uclamp that
  `prefer_fast_cores` asks for). Left to the scheduler, the command
  processor ran on a Cortex-A55 and took 14 ms to record a frame while
  the GPU waited for it; on the A76s a fight went from 34 to 42 fps at
  1280x720.
- Android, few fast cores: where the cores above the slowest are fewer
  than three (a Snapdragon 732G: two A76 beside six A55), the title's
  render threads (its core 0) and the presenter's, display's and window's
  threads keep to the slowest cores, and the title's other threads may run
  anywhere (`host::place_thread`, by cpu_capacity). Left to the scheduler
  they shared the A76s with the three threads a frame waits for most (the
  title's game thread, its sound, the command processor); aside, a fight
  pre-rotated as played went from 44.6 to 46.8 fps on the screen (three
  runs each, interleaved), the game and sound threads as busy as before.
  With three or more cores above the slowest (a Snapdragon 8 Gen 3 has six
  above its two), fewer than four slowest, all alike, or
  `TTT2_FAST_CORES=0`, nothing changes.
- Validated 2026-10-02 with the Khronos layer (core, synchronization,
  object lifetime, thread safety) through boot, menus and a match: no
  errors or hazards. One warning remains by design,
  Undefined-Value-ShaderOutputNotConsumed: some depth-only passes use pixel
  shaders that also write colour, which Vulkan discards when no colour
  attachment is bound; trimming those outputs would multiply shader
  variants.
- Frame interpolation (`gpu/vulkan/interpolate.cpp`, when display.ini's
  `frame_rate` is above 60 (60 is the default on computers) and the primary
  display or the window's is fast enough: it must refresh at 5/6 of the rate
  or more, exactly (`display::least_refresh`, 100 Hz for 120: 99.98 Hz gets
  60; 150 for 180, 200 for 240), else the highest lower rate that fits
  (`display::fitted_rate`); [the game's Options](#graphics-settings-in-the-games-options)
  change it; `TTT2_FPS=60/120/180/240` over
  both, whatever the display): the title's logic, physics
  and hitboxes stay at 59.94 steps a second; between two of its frames the
  renderer shows K-1 more. The command processor logs each frame (register
  writes and operations with their arguments, nothing the guest can
  observe) and replays it after the swap; every draw's constant data
  (uniform blocks, buffer resources: camera, transforms, the characters'
  bone matrices, fetched by the vertex shaders) is copied into a
  GPU-visible record that the real draw reads too, and a replay blends it
  with the previous frame's matching draw, value by value where both are
  ordinary floats, except values that are small whole numbers (up to 4096)
  or 64ths (up to 64) in both frames: indices kept as floats and
  sprite-sheet cells step to this frame's value (blending the school stage
  crowd's flipbook cell drew the halves of neighbouring cells: legs above,
  bodies sunk into the ground; Norway's fire drew blobs in the sky). The
  limits matter: floats in the tens of thousands are coarse enough that
  moving values land on 64ths every few frames, and on infinite stages the
  camera's matrix holds such values, changing by hundreds a frame when it
  turns; stepping one of them while the rest moved threw the scene off
  screen in extra frames (black frames with only the HUD and hit sparks,
  the sky half black). Draws match by key (shaders,
  targets, vertex count and first texture): first those whose data did not
  change, then by how far their floats moved in all (integers and flags
  that changed count first), near their place among those with their key,
  and only draws that are each other's nearest pair, nearest pairs first.
  Things sharing a key come and go: a blinking cursor once paired every
  later menu sprite with its neighbour, and the Netherlands stage's tulip
  field (patches of one mesh, a world matrix each) gains and loses patches
  as the camera swings round; a new patch paired with the most similar
  other one was drawn halfway between the two, and each patch down the line
  then took its neighbour's partner (counting changes "large" by a quarter
  of their size could not tell a patch 3750 units away from a sway value
  crossing zero). A draw left without a partner is drawn where its frame
  has it, its blocks shared with paired draws (the camera's) blended as
  theirs are. Only depth-tested (3D) draws blend: menus and the HUD
  place parts of a widget with vertex data the CPU writes each frame, which
  a replay cannot blend, so they are shown as the frame has them
  (`TTT2_INTERP_2D=1` blends them too). Draws whose data mostly jumps (a
  different object, a cut) and frames where fewer than 80% of draws match
  are shown as they are. Replays skip anything that writes guest memory
  (stream-out writes, CPU-side surface copies; a stream-out draw that
  rasterises nothing, the fighters' skinning, is not run at all); render
  targets a frame reads before writing them start replays from their
  start-of-frame content, and the next frame sees the real frame's. A
  texture made anew where it is, in one frame, has no such start: the title
  tints a fighter's coloured parts so while it loads (the texture, from
  memory, times a colour into a picture of its own, compressed back over the
  texture and its smaller levels). A replay read the result and tinted it a
  second time (Combot's blue shoulders were black at 120 fps), so it leaves
  those draws and the clears of their targets out
  (`Renderer::note_remade`). With
  unblended replays (`TTT2_INTERP_TEST=1`) every extra frame equals its
  real frame pixel for pixel (checked through menus, character select and
  fights). Particles whose geometry the CPU rebuilds each frame and the HUD
  move at 60 Hz, and so do models skinned through stream-out: in fights the
  fighters are (point draws that write their skinned vertices), so their
  extra frames show the real frame's pose (frame generation, above, moves
  them). A frame whose swap comes while
  the GPU has yet to finish the previous frame's images gets no extra
  frames (the previous image stays up through their part of its slot): the
  title learns a frame is done only after its replays, so on a shared or
  overloaded GPU they would slow the game itself (measured: a fight on a
  desktop compositor taking ~80% of the GPU went from 46-51 to 55-60 title
  frames a second; the statistics line counts the extra frames skipped).
  Nor does one while the command processor has no time for them: it renders
  them too, on its one CPU thread, so a slower CPU kept it busy all the
  time and the game slowed down (issue #15; a fight with 16 µs more per
  draw, as a slower CPU: 46 title frames a second, now 59-60 with the extra
  frames left out of heavy scenes only). It goes by averages over 16 frames
  of its time without commands and of the replays' time per second of the
  frame's own work (which holds when a scene changes), keeping them while a
  millisecond would be left and taking them up again at three; the
  statistics line shows how busy it is. Nor while the GPU is too slow for
  them: over windows of 16 frames the GPU's own work per frame and the
  replays' time per second of it give what a frame with its extra frames
  needs; above 1/60 s less a millisecond they are left out (`extra frames
  left out (the GPU is too slow for them)`), taken up again with 2.5 ms to
  spare, and tried again after 600 frames, waiting twice as long after each
  try that does not fit (at most 7200). While they are left out the frames
  are not logged either, unless the view window or a GPU bench needs the
  log: the log costs the frame itself (the constants' and the carried
  targets' copies take the command processor's thread, which on a phone
  shares the fast cores with the title; a Snapdragon 732G fight at 960x540
  showing no extra frame ran 43.5 title frames a second at 120 fps logged,
  50.3 unlogged, 50.7 at 60). The unlogged frame's GPU time, scaled by what
  the log added to it, takes them up before the next try when they would
  fit (`TTT2_TRACE_INTERP=1` logs it).
- Android, a phone held across (its screen upright the other way): the
  surface asks for the image turned a quarter (currentTransform). Left to
  the system, SurfaceFlinger turns it on the GPU at every frame (client
  composition, on the GPU the game needs), so the renderer turns it itself
  (pre-rotation): the swapchain in the screen's own way, preTransform =
  currentTransform, written by a compute shader on the rendering queue that
  takes each texel from the picture turned back (texel centres: 1:1 stays
  exact); the display hardware then shows the layer as it is (DEVICE).
  Touch keeps the window's way round. And the swapchain is no larger than
  the picture (its height; the display hardware scales it to the screen,
  for free, where our copy to 2400x1080 cost the GPU ~3 ms). On a
  Snapdragon 732G (Low, 1200x540, a Practice fight as played, two pairs):
  the GPU 23.0 -> 19.2 ms a frame, the screen 39.4 -> 43.4 fps. Without storage writes to the swapchain
  the system turns it as before; `TTT2_SYSTEM_TURNS=1` and
  `TTT2_FULL_SWAPCHAIN=1` ask for the old ways.
- A swapchain that is refused (`gpu/vulkan/swapchain_asks.h`) is asked for
  again with plainer choices, each kept in the next: not written by a
  shader (the system turns the image; a compute queue leaves presenting to
  the rendering queue), as few images as the surface needs (three at
  least), FIFO. The log has a line for each refusal, and later swapchains
  begin where one was made. The first ask is the same everywhere. Android's
  loader makes the images with gralloc, and says VK_ERROR_SURFACE_LOST_KHR
  where that refuses them: shader writes need the usage GPU_DATA_BUFFER,
  which its mapper takes with a picture format only from gralloc 4.1, and
  the loader of Android 14 QPR3 and 15 refuses the swapchain for it (16's
  goes on). A surface that is really gone (the app in the background) is not
  asked again: the next one is waited for. With every way refused before
  the first picture, the Android app ends the game and the launcher says so.
- The title's motion blur over a jump of its camera: at some hits the title's
  camera stands near the fighters from one frame to the next without its own
  word for a cut, and its blur drew a fighter out over half the screen for one
  frame. The velocity pass of such a frame is left out, with and without an
  upscaler (`Renderer::blurs_a_jump`, by the upscaler's rule for a cut,
  `camera_cut.h`).
- The fighters' skeletons (`title/skinning_wait.cpp`): each frame the title
  gives every fighter's bones to a worker thread, whose job empties the
  fighter's matrices and fills them bone by bone; before it draws the scene it
  waits for these jobs, but asks its other worker, which knows none of them.
  On the console the job was always done by then. Here its thread can be held
  up for some milliseconds, and a frame was then drawn with some or all of a
  fighter's matrices empty or a frame old: the fighter in pieces, and in the
  next frame the motion blur drew what lay within a metre (its own limit for
  "put elsewhere") out over the picture. The worker that has the jobs is now
  waited for as well.
- Presentation (`gpu/vulkan/present.cpp`) runs on its own thread and on a
  compute queue (AMD's asynchronous compute, `TTT2_PRESENT_BLIT=1` for
  the rendering queue): a present there waits only for its own frame, not
  for rendering queued after it. A compute shader scales the frame,
  letterboxed, into the swapchain; a swapchain within 2 pixels of the
  frame's size gets it 1:1, centred (a window sized for the render size
  can come out a pixel short under fractional desktop scaling, and a
  0.999 scale would blur the whole frame). The mode follows the display
  the window is on, chosen again when the window moves to another display or
  its mode changes. On a display refreshing at a multiple of 60 Hz of at
  least 120 Hz with present waits (`VK_KHR_present_wait2`), the thread
  presents at every refresh in FIFO order, a few presents ahead of the
  screen (about 8 ms: 3 at 240 Hz, 2 at 120 Hz; KWin latches a commit
  about two refreshes before showing it, and tells late that it did), and
  counts refreshes one per present reaching the screen, plus, by time
  since the last present it waited for, any refresh the screen showed
  twice (once the next present confirms it: a single late wake-up is not
  one), part refreshes carried over (a display slower than reported by
  other than a whole factor) and, when it fell behind or the compositor
  stalled, the time that passed. Every 60th of a second of them is the title's vertical blank
  (`gpu::host_vsync`; the 59.94 Hz timer stands in when they stop for two
  frames, e.g. for a hidden window, or at once when presentation stops
  following the display, and the blanks it gives count against the
  host's when they resume), and each frame's images are due at fixed
  refreshes after the vblank its frame started from, the extra frames
  first and the real one last. So the title runs at the display's own
  rate (59.99 Hz on a 239.97 Hz display) and every image stays on screen
  for the same number of refreshes: measured in fights at 2x on a 240 Hz
  KWin desktop, 99% of images shown for exactly two refreshes (before,
  frames timed by the clock alone came 6 to 11 ms apart). The time
  between presents it waited for checks the reported rate: a display
  refreshing more than 2% faster (in two windows of 240 presents in a
  row) chooses the mode again with the measured rate; a slower one, or a
  compositor skipping refreshes, is already counted by time
  (`TTT2_DISPLAY_HZ` fakes a reported rate to test this). Presents that fail or do not reach the screen show the newest
  finished image at once, so the queue keeps moving; when the renderer
  replaces the presentation images (the TV buffer changed size) the
  thread lets go of them first. The lead from vblank to the first image
  is what frames needed over the last ten seconds, all but the slowest
  1%, raised at once when frames keep coming late (7-9 refreshes,
  ~30-37 ms, in fights). On other displays, including 60 Hz ones where
  presenting every refresh would only add its queue's latency
  (`TTT2_PRESENT_TIMED=1` forces it), frames get display slots one title
  frame apart (re-anchored when the title falls behind) at a lead after
  their swap and are presented at those times (mailbox). With
  interpolation the real image is shown half a frame later than
  without. Without a compute queue (an Apple M1, an Adreno) the GPU
  thread copies each image into a swapchain image right after its own
  work, in the queue's order, and the presentation thread only presents
  it at its time (`TTT2_PRESENT_LATE_COPY=1`: the copy at that time, the
  old way; `TTT2_TRACE_SCREEN` logs how many refreshes apart the images
  reached the screen). Where the screen takes fewer images than the title
  makes (Steam's frame limit in Game Mode: gamescope shows them FIFO, 59.0
  a second on a panel of ~118 Hz), an image with a newer one complete and
  due behind it is passed over, and when the presents the surface reports
  not yet on screen pile up, early copies stop and an image is left out:
  the delay from a press to the screen stays where it starts.
- Compiled SPIR-V and the Vulkan pipeline cache persist in
  `~/.cache/ttt2` (`$XDG_CACHE_HOME/ttt2`). A shader's key covers state its
  translation may not depend on (textures the title left bound to slots it
  does not sample, the other stage's links), so shaders that translate
  alike share a module, and with it their pipelines: a 40-second fight
  made 1,124 modules of 182 different translations and 1,115 pipelines,
  each compiled by the driver on a first run (now 182 and 168).
- A first use stops the gpu thread for the translation (about 0.05 ms),
  the GLSL compile when the SPIR-V is not on disk (about 5 ms) and the
  driver's pipeline compile when the pipeline cache does not have it
  (about 20 ms, some over 100): the frame is late. With display.ini's
  `async_shaders = yes` (off by default; `TTT2_ASYNC_SHADERS=1` or `0`
  wins) a draw of the 3D scene has the last two done on a few worker
  threads (`vulkan/jobs.h`; a quarter of the processor's threads, 1 to 4)
  and is left out until its pipeline is there, so a thing seen for the
  first time appears a few frames late instead. Translation and the
  lookups stay on the gpu thread; a module or pipeline carries its job
  until that thread has seen it done. What the caches hold is still made
  at once and nothing is left out for it: SPIR-V from disk, and pipelines
  the pipeline cache already has (asked with
  `VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED`), so with warm
  caches the setting changes nothing. A draw is left out only where that
  delays a part of the picture and nothing else; any other has what it
  needs made on the gpu thread at once, exactly as without the setting
  (`Renderer::draw` decides before it asks for the shaders). That is a
  stream-out draw (the fighters' skinning writes memory later draws and
  the title read); a draw of a replay (an extra frame draws what its frame
  drew, and leaves out what that left out: `DrawRecord::skipped`); a draw
  that is not depth-tested (the passes that make or compose whole images:
  blur, glow, copies, the menus' and the HUD's layers); a draw into a
  target that the frame before did not draw into (a scene's first frame,
  and pictures drawn once and kept, which would stay without it); a draw
  into a target that is written back to the title's memory (the title
  would read a picture without it), and every draw while the title reads
  larger targets back (`gpu::cpu_read_targets`: CUSTOMIZE's PAINT, whose
  canvas it reads and saves); and any
  draw once its frame has sent four new pipelines to the workers, or
  while as many are in the making as two a worker (a new scene needs
  dozens at once, and shows its first frame late rather than mostly
  empty). The rule is `may_leave_out` (`gpu/vulkan/leave_out.h`, with
  its test). What is left for the workers is
  what comes up inside a scene; measured (a Practice fight from an empty
  cache, a 6-core desktop, also pinned to 4 cores) that was a few frames
  of 35 to 40 ms, while the long frames (a scene's first, 1.5 s; new
  skinning shaders, 100 to 250 ms) are of the kinds that wait, so the
  setting gained nothing that could be told from run-to-run noise there.
  `TTT2_TRACE_SHADERS=1` logs each first use with its class and what it
  cost, every frame over 25 ms, and totals every ten seconds.
- **The shaders' record** (`shaders.rec` with the game's data:
  `$XDG_DATA_HOME/ttt2`, `%LOCALAPPDATA%\TTT2Ultimate`, on Android the app's
  files, which "Clear cache" leaves): every shader the renderer makes is
  appended as the title's own microcode (and a vertex shader's fetch
  shader) with the environment it was translated in, every pipeline as its
  two shaders and the state it bakes in, each once. Not GLSL or SPIR-V: an
  update of the game whose translation differs (every SPIR-V is new then)
  can still make them all, as can a graphics driver update. `ttt2
  --precompile` translates, compiles and makes all of them into the disk
  and pipeline caches on every processor thread but one, with no window
  and without starting the title (what the pipeline cache answers it has
  costs nothing), then what an older `pipelines.list` names (where versions
  before the record noted pipelines by their SPIR-V; nothing adds to it
  now), and prints the launchers' task lines; the launchers run it before
  the game when Settings' "Prepare shaders before playing" is on
  (display.ini's `precompile_shaders`, default on). On Android it runs in
  the app's `:shaders` process (`ShadersService`: the game program loaded
  there with the Vulkan driver the game takes, its lines followed by the
  launcher as the build's are), which the launcher also binds with
  BIND_IMPORTANT while it is in front: a started service's process alone
  is put in the system's background groups, on a Snapdragon 732G two of
  its slow cores, where 407 pipelines took 72 s; bound, it runs as the
  launcher does, on all eight, in 25 s (its threads share one pipeline
  cache, so each finds what another made: with one cache each, merged at
  the end, 141 pipelines were made twice, 32 s); with the setting off, the
  game itself makes the record's pipelines in the background at its start
  (four threads on the slow cores at a low priority, while the intro
  plays). Only caches are filled: a draw still uses what the renderer
  translates for it, so a stale
  record costs time, never a picture. It knows only what the game has shown
  on that device: nothing comes with the port. On a Snapdragon 732G
  (Turnip: 141 ms a pipeline, 22 ms a GLSL compile on the renderer's
  thread) the first play with an emptied cache stopped ~7 s in the menus
  and ~9 s while the first stage loaded; after Android's "Clear cache" and
  "Preparing shaders" (211 pipelines of the record: 51 s then, unbound)
  the same route found all 100 of its pipelines in the cache (6.6 ms in
  all) and stopped
  only where a warm start does. On a desktop (an emptied cache, the record
  of a run before) the first stage's frame took 61 ms instead of 1.13 s.
  With the traced light on it also keeps the light's forms of the shaders and
  lists of what each stage and each fighter needed ("Traced light", below);
  `--precompile` makes those too where `TTT2_RT_LIGHT` is set for it.
  `TTT2_SHADER_RECORD=0`: the game
  neither adds to the record nor uses it; `TTT2_SHADER_WARMUP=1` or `0`:
  Android's background making regardless of the setting.

### Traced light (experimental, off)

display.ini's `ray_tracing = low` or `high` (the launcher's Settings > Display >
Ray tracing; `TTT2_RT_LIGHT=1` or `2` over it, `0`: off) takes all of the title's own light out
of a stage and puts light by rays in its place, from the lamps the stage
shows. It needs ray queries (`VK_KHR_ray_query`, no vendor's extension) and
the stage's room; where either is missing the title's light stays, whole.
Off, no shader or draw is another; on a computer whose card can, the device
is made with ray queries all the same, as [the game's
Options](#graphics-settings-in-the-games-options) turn the light on while the
game runs (`Renderer::light_settings`; `TTT2_GPU_FORCE=rays` leaves them out). The room is
made on the player's PC from the player's own game (a file of one can be given
for tests: `TTT2_RT_LIGHT_ROOM`; it is never part of the repository).

- **The old light** (`latte/traced_light.cpp`) is found by the form of the
  title's shaders, not by a list of them: the vertex light (a colour attribute
  the vertex shader hands on as it is), light maps (a second picture times 2,
  the one that stays at its edge; where a stage says `plain_maps` also one that
  multiplies a surface's own picture times 2, as on the ground of Arctic
  Dream's village), what texture slot 11 throws (its own switch
  for a place beside it), the live shadow (slot 13), the mirror pictures (cube
  maps), and on fighters the key light, both fills, the shadow's colour and
  the ambient light from the vertex shader (constant block 8). Painted shadows
  that are laid over the picture are not drawn. A light added to the picture
  (a glow, haze) keeps its colour. `TTT2_RT_LIGHT_STRENGTH=0` shows what is
  left: only what shines by itself. `TTT2_RT_LIGHT_MARK=1` shows where the
  stage's light came from: blue the room's own, unchanged a field's, magenta
  a triangle close by, yellow the air, green the stage's people.
- **The stage's new light** (`gpu/vulkan/ray_light.cpp`): the room's tables
  hold, for points every few centimetres, how much of each of up to eight
  lamps arrives there and the light that walls and floor throw on. Before the
  stage's first draw of a frame our own drawing of the room gives each pixel's
  triangle; up to three short looks from there (to the chandelier, to one of
  the other lamps, around) say what the fighters stand in the way of; a filter
  over those three numbers alone, five pixels wide, on one flat piece, with no
  older frame in it; then the light, a word a pixel, which the title's shader
  finds by address where its vertex light was. What is not the room's nearest
  surface (glass, a leaf's edge) finds its triangle by a ray of 6 cm: the
  nearest to it that can be seen from there and has points; without one it
  takes the air's light.
- **What the title hides** (`gpu/room_light.h`, `ShownMeshes`): walls, flower
  beds and the front of a house that stand between the camera and the
  fighters fade away and are then not drawn. Our drawing of the room has to
  leave them out too, or all that is behind them gets the depth of the thing
  in the way. Every mesh of the room is known as the title's draw (indices,
  first vertex, place): one that was in view and was not drawn whole in the
  last picture is not in our next one. One that moves, or that cannot be told
  from another of its make, stays. They still throw their shadow into the
  stored light: they are there, only not shown. The end faces where two
  pieces of the stage meet have no light at all; they are known at load by
  lying in one plane and looking at each other (`RoomLight::mark_joints`),
  and take the air's light when one of the two is hidden.
- **The fighters' intros** (`gpu/studio.h`) are a stage of their own with
  no room: a fighter, black, and behind him a wall of LEDs with a moving
  picture. The title lights him by three lamps that do not know of it, one a
  white light from behind that stands for the wall. Here the wall is the lamp.
  Which picture comes is drawn by lot, so it is read off the title's own draw
  of the wall in each frame: its corners, its sheet of moments, the moment
  shown. Six lamps have the colours of its six parts, a mesh with those of its
  128 cells is what mirrors see, and what makes the bright line round a body is
  the grazing reflection of the wall there, by rays (`tl_graze`). The two lamps
  in front are where the title has them, now with a size and a shadow. The room
  is made in code before the first stage's; while an intro is on (the title's
  entry stage runs, or the wall was drawn in the last frame) it takes the place
  of the stage's, which stands ready behind it.
- **The select screen's fighters** (`title/select_models.cpp`) stand in the
  same black room with other lamps (`studio::kStand`): one over the middle,
  a little in front, that both teams share, so each fighter has his light from
  where the other team is; low behind each team's outer side one in its
  colour, which the other team does not get (the shares of the air's lamps,
  `Tables::seen`); a faint one from the camera. That the next picture is the
  select screen's comes with the frame's commands (`kHleSelectScreen`, sent
  before the swap), from the screen's first picture on, so the lamps are
  there before the first model. Its scene counts as no fight's: it neither
  ends the making of the coming fight's shaders nor makes the stage's light
  late. Without ray tracing the title lights them by three lights without a
  place, taken from the same table: `title/select_light.cpp` lends its light
  manager a set for each fighter while it writes that fighter's numbers
  (`sub_065A537C`) and for the shadows' direction (`sub_0517D234`), and puts
  back what was there at once.
  What shiny parts mirror (pixel texture slot 7) is a stage's cube map in a
  fight; here no stage sets one and the slot kept a menu's picture whose memory
  was long used again, so armour and leather had other colours each time. At
  each swap of this screen the slot gets a small cube made from the same lamps
  (`gx2::set_pixel_cube`); a fight's stage puts its own there again.
  Four fighters at once fill far more of the picture than two in a fight do,
  so High takes one ray of each kind for a pixel there and none for the
  edges' light (`kLightFew`): 15 ms a picture in place of 20 with four
  Tekken 8 fighters at 2560x1440 on a Radeon RX 9000 card.
- **The room turns** under the fight (the title circles its camera so): its
  place comes from the world matrix of any mesh known by its number of indices
  and first vertex (`RoomLight::marks`). The title draws some of the stage into
  its shadow map before anything else, so it is this frame's place.
- **What breaks**: a stage has a list by hand for each of its states
  (`Hand::broken`; Rosa Flamenco: the hall, and the yard below once the
  balcony's rail broke). Each is a whole scene with light of its own (the
  hall is still there above the yard, and its lamps shine out of it), traced
  one after the other, the second beside the first seconds of the fight. The
  marks are meshes that only one state has: the draws themselves say which one
  is lit, from the frame of the break on, and back again at a new round, in a
  replay or after a position reset. Pictures both have are on the card once.
  Pieces that fly are in no table: their draws are known by strip and first
  vertex (`RoomLight::loose`) and stand in the light's way from the next frame
  on; they have the air's light. Should the second place not be ready, the
  title's light takes over there, whole, and stays.
- **The air's light** (what moves is lit by it): a grid of points with nine
  numbers each for all that comes from around, and a list of the eight
  strongest lamps a cell. A corner holds every lamp that one of its cells
  leaves out, and the others take it off their lists there (`share_air()`):
  none is lost, none counts twice. Where nearly all light comes from one side
  the nine numbers would say less than nothing on the other: they are flattened
  just so far that every way keeps four fifths of its light. On some stages the
  title takes light away where a fighter faces the camera (its settings'
  "DrakLight"): not under ours (`tl_no_dark`).
- **Scenery far off** (`RoomLight::kFar`: houses with lit windows, chains of
  bulbs) keeps the title's own light in the title's shader, and is in the
  light's way like all else.
- **Fighters**: before the first one is drawn, our own drawing of the shadow
  map's casters says which of their triangles is at each pixel; from there go
  two rays to the chandelier's bulbs, one to another lamp (or the brightest
  burst of the stage's fireworks, drawn by what each gives there) and two short ones
  for folds and the floor, once a pixel however much lies over another there,
  and the same filter evens them out. The title's shaders read the four
  numbers. The chandelier stands in the key light's place, the light stored
  for points in the air in one fill light's, the brightest other lamp in the
  other's; skin, cloth, hair, highlights and rims are the title's formulas.
  The title has one highlight: it is that of the light, chandelier, other lamp
  or burst, whose own is the brightest at the pixel, by the exponent the shader
  itself uses (`tl_gloss()`: on skin, cloth and metal (1.08 - A) x 25 with A
  the alpha of the shine picture in slot 2, on eyes `NU_vReg_00.w`).
- **The stage's people** are in no shadow map of the title's. Its GPU writes
  their vertices before that map is drawn, in one order; a draw of the scene
  that reads them tells which writing is whose, and from the next frame on
  they are casters with the pose of that very frame, and lit as fighters are
  by one ray of each kind (`ray_people()`; `TTT2_RT_LIGHT_PEOPLE=0`: without).
- **Hair** has the light at its vertices, worked out by a compute pass and
  handed on by the vertex shader (`hand_on_light()`): no grain and no filter
  over its strands. What a shadow caster is (hair or not, how it is culled) is
  learned from its draw in the scene and used from the next frame on.
- **Odd materials** are told from the title's shader and the draw, never by a
  fighter's name. Hair: no ambient light and no highlight strengths of its own
  (on some stages all of a fighter's parts lack the ambient light). Fur (Kuma,
  Panda, Roger Jr.): its strands, which the title lights by its key light
  alone, get all the light. Parts that shine by themselves (lamps on clothes,
  eyes, blades of light, summons): only the old light's picture and shadow are
  taken off them. A solid one of 1,000 indices or more is no lamp (Angel Jin's
  wings; the title's own have 607 at most): it is lit like the body and glows
  only where its colour is strong. A liquid on the skin (Unknown's): its colour
  and shine, which ask no light in the title, are lit.
- **Mirrors**: a ray in the place of the painted cube maps. On the stage one
  for four pixels, before its draws; on fighters one from the title's own
  shader, only where the pixel is the one that is seen and the mirror
  would change it by more than a 64th of white (elsewhere the air's light from
  that side). Its light is worked
  out where it ends, without rays of its own. The alpha of the title's cube maps
  is a painted, blurred highlight that the shaders add to the lamp's
  (`tl_highlight()`): on eyes, metal and polished leather it is a lamp the ray
  meets, with a soft edge on all but the eyes (`TL_SOFT_LAMPS`). Skin gets none:
  its exponent is 2 to 5, and a lamp seen or not seen was a pale patch with a
  hard edge on it. The programs tell which is which: skin's (ten of the 122)
  read the exponent from the shine picture alone, metal's and cloth's mix it with
  `NU_vReg_00.w` by `NU_vReg_06.w`, an eye's has only the number.
- **Beams**: in place of the title's painted cones one for each lamp in the
  room's list, twelve steps through its cone at half size, as far as its light
  gets past the room and the fighters. At a pixel it shows as far as the
  nearest thing there by the title's own depth: hair is in none of our own
  pictures.
- **The stage's files** (`gpu/stage_load.cpp`): the room (triangles, places,
  materials, pictures) and its fireworks are read from the player's own game
  when the stage of the next fight is decided, on a thread of its own (about
  a second). `stage_files`
  reads the formats, `stage_scene` puts a `RoomScene` together, and
  `gpu/stages/` holds what no file says, a file for each stage: which models
  a fight shows, which are sky or lamps, where the lamps hang and how strong
  each kind is. CMake puts the files' functions in one list (`all_hands()`):
  a new stage is a new file and changes no other. Another version of the
  files is refused (their number of triangles).
- **It is made in the load screen** (`title/stage_light.cpp`,
  `gpu/light_wait.h`). The stage's number stands in the title's mode manager
  as soon as it is decided: at the stage screen's confirm, or in the load
  screen's first state in the modes that choose it themselves. That is 2.5 to
  4.5 s before the title reads the stage's first file (it loads the fighters
  first), which still says it too. The load screen's picture then stays until
  the room, the place behind its break and the shaders (next point) are there:
  it goes on moving, sounds are loaded meanwhile. Measured on an RX 9060 XT:
  all of it is there 3.5 to 6.3 s after the confirm, and the load screen,
  which takes 7.3 s anyway, is no longer than before (a player who skips its
  picture may wait up to a second or two). After 10 s of waiting it ends in
  any case and the fight begins as it can. A phone's GPU (an integrated one:
  `slow_chip`) takes far longer: an Adreno 750 made the Spanish bar's 1.96
  million points in 23 s, after which that fight kept the title's light. There
  the points are laid 2.5 times as far apart, all rays are 0.4 of a
  computer's and fewer still where there are more than 900,000 points, and the
  load screen waits up to 30 s. Nothing waits with the light off, on a stage without one, if it
  failed, online, or for the same stage again.
- **The shaders of the coming fight** (`gpu/vulkan/draw.cpp`, "ahead"). The
  title's shaders in the light's form take the driver 110 ms each, eight times
  what the title's own take, and a fight's first picture needs 50 to 100. The
  shaders' record (above) keeps for each stage and each fighter what was drawn
  with them, shaders and pipelines, the light's forms by the title's shader
  and what the light knows of the draw. In the load screen all of it is made
  on as many threads as the processor has but three, and put where the draws
  look for it. A fighter's lit draws are filed under the fighter, not under the
  stage they were first seen on, and what every match has (the set of the
  intros, the shaders that skin fighters) has a list of its own. What neither a
  list nor the next point names is made
  together, on the same threads, when the lit scene first asks for it: the
  draws are left out, and a picture that lacks some is not shown (`together_`,
  eight pictures at most; what a shown picture already went without does not
  hold a later one). Arcade decides its next match while the scene of the last
  one is still drawn: only a scene that begins after that ends the making.
  Measured, Hall of Judgement with an empty shader
  cache: the first two pictures took 6.7 s; now 0.18 s with the lists, about
  2 s without (before the next point).
- **Fighters and stages nobody played yet** (`title/unseen.cpp`,
  `Renderer::draw_unseen`). A list can only name what was drawn before. But some
  two seconds before the first intro all fighters, the intros' set and the whole
  stage stand in the title's scene, hidden. While the VS picture stays, the
  title's own render functions are called for the hidden parts, with "visible"
  answered for them; their commands stand between two markers
  (`pm4::kHleUnseen`), and the renderer reads from each draw's registers which
  shaders and pipeline it needs, begins them on its threads and draws nothing.
  First what the intros show, then the fight. A later draw whose key differs
  only by what other draws left in the registers finds the shader made here
  (`plain_key()`; `TTT2_CHECK_SHADERS=1` compares each such pair). Only with the
  light on (made ready while the test panel's switch has it off, too: it may be
  turned on in the fight).
  What is solid also **fades** for a moment: a fighter as the partners change
  places, and whoever or whatever is too near the camera. The title then draws
  the same parts blended and without their alpha test, and after a second a
  fighter counts as glass (`ray_see_through()`): other lit pixel shaders, which
  no register names beforehand. They are begun along with each solid part's
  (`unseen_fades_`). Without them the first tag-in of each fighter stopped the
  picture for 0.1 to 0.6 s.
  Measured on an RX 9060 XT, four fighters and a stage never played,
  empty cache: about 137 pipelines in 3.7 to 4.2 s behind the VS picture. In the
  next match, with other new fighters on another new stage, the second intro
  began with pictures of 123 and 50 ms (before: 0.9 s), the fight with 42, 174
  and 80 ms (1.7 s), the partner's first tag-in with 40 ms (0.4 to 1.0 s). Most
  of an intro's first picture, 0.1 to 0.23 s, is the title setting up hair and
  cloth, the same with the light off. Not found this way: parts of a stage that
  appear late, and hit effects.
- **Skinning has no pixel shader** (`Renderer::no_pixels()`,
  `latte::without_pixels()`). The fighters are skinned by draws that only write
  their vertices out. Such a draw's pipeline used to hold the pixel shader that
  happened to be bound and its inputs, so ten programs became hundreds of
  pipelines, a new one of 60 to 120 ms at many a tag. Now it holds an empty
  pixel shader and nothing of other draws; what older notes hold of them is read
  as that (`ahead_begin()`).
- **One stage at a time**: the stage decided last, or the first file the title
  reads of a stage in that
  list, says that it is wanted. The room of the stage before is let go once
  it is no longer shown, then the new one is made. A place that exists in
  another dress as well (`Hand::twins`) would be taken for this one by its
  marks: once the twin's files were read, the title's light is on.
- **What the card may read, and how long.** The tables name memory by address:
  the room's, but also the title's own (fighters' vertices in the stream-out
  buffers in video memory, their pictures), which goes in the menus after a
  fight. So: (1) the structures of what moves and their tables count for the
  pass they were built in and no other (`ray::ThisPass`, `ray_structure()`).
  The pass in which a stage's mark is seen first builds none, the light being
  off when its shadow map was drawn: nothing stands in the light's way that
  once. The title's shadow picture is filled by rays in such a pass alone
  too (`ray_missing()`): with the light off the title draws it itself. An
  extra frame uses what was noted in its own frame, or the title's light. (2) Who gives back a buffer or a picture the tables may name says so
  first (`ray_let_go()`, `picture_gone()`). (3) A room goes after the last
  submission noted in one of its frames' tables; every pass and lit draw notes
  its own there (`light_free()` waits for it, whoever calls). A field's tiles
  are named by the structure of what moves too, before the light of that pass
  is certain: it waits for the rays' last submission as well.
  `TTT2_CHECK_ADDRESSES=1` proves it at each submission
  (`gpu/vulkan/memory_watch.h`): an address in the tables that lies in no
  living buffer, or a structure that is gone, ends the program before the card
  sees it. `2`, on a processor's driver: what was given back cannot be read at
  all. A new build that changes any of this first plays two lit fights in one
  session that way: one fight alone never has anything old to read.
  On the processor's driver with `TTT2_SHADOWS=1`: stream-out buffers in video
  memory, as on a graphics card; without it they do not exist there, and
  nothing of theirs can be missed (`TTT2_RT_LIGHT_QUICK=2`: a very rough room,
  there before the fight begins; `TTT2_TEST_EXTRA_FRAMES_ALWAYS=1` with
  `TTT2_FPS=120`: every extra frame drawn, however slow).
- **Outdoors** (`Hand::sun`): the sun is the first lamp, 10 km off, its bulbs
  places on its disc, so all that is said of the chandelier here holds for
  it. The sky gives the light of its own picture times three numbers.
  `TTT2_RT_LIGHT_SUN=<heading>,<height>[,<strength>]` tries another sun.
  Leaves, petals and flat pictures of people (`RoomLight::kThin`) let through
  most of the light on their other side. Where vertex colours are paint, not
  light alone (`kPainted`), their hue stays.
- **What stages outdoors have in common** (`stage::Hand`'s lists, all empty for
  a stage that has none of it). By day nothing shines for having no light of
  the title's but the sky and what `shining` names; the picture of such a
  part is lit where its shader reads it. The less of the sky gets to a point,
  the more ways the last turn of the tracing takes from there (up to 16 times
  as many): through a gap few of them find it, and what they find lies on the
  ground as blotches and as steps from triangle to triangle. `sky_colour` says
  how much of a painted sky's colour counts, in the light and in what stone and
  metal mirror (water shows the sky as it is painted). A way up that meets nothing brings the sky's
  colour low down, not black. `shades`: light and shadow painted on layers of
  their own are not drawn, however small (known by strip and first vertex).
  `sheets`: one of many pictures on a sheet stands for all. `bodies`: flat
  trees and people have the normals of something round. `water` mirrors, is
  the surface one sees, and stops no lamp's ray. Its mirror ray asks for the
  holes in the pictures of trees, the title's own waves move what it found,
  and the sun is a soft glint in it. `cloth`: an awning lets a third of the light
  on its other side through, in its own colour, and its two sheets count as
  one. What comes through a leaf also counts where light is gathered from
  it (a lamp's glass does not: that is in the lamp's own numbers).
  `lids` and `under_lids`: ground under a model that the title may hide
  before its camera has its light worked out as if that was not there, but
  only where the lid is right over it, and without that lid's whole model
  alone: another wall that may be hidden some other time still stands then.
  The side of a hole under a lid counts as ground under it. A wall in both
  lists has its light where it lies inside another such wall worked out as if
  that one was gone: its end is seen when the title hides the other.
  So is an upright face of an under_lids part that is never hidden, inside the
  thick corner of a wall that is. Far parts keep the title's picture and
  the picture it mirrors. A layer blended over the ground takes the light of
  that ground at its pixel. Still parts that the title gives a key light of
  its own, as people have, take the room's light with the title's relief.
  `plain_mirrors`: the title raises what a surface mirrors to a power, made
  for small painted pictures; a real sky would turn deep blue by that, so it
  is undone before.
  Water that is `painted` as well keeps its darkness, not its hue alone (a
  puddle, a dark river), also where that stands in its light map. `clear`
  water has its bed lit through it. The title's own pond water mirrors by a
  small flat picture of the sky and the fighters: the traced mirror is laid
  over what the title makes of the water's body, by Fresnel's share for water
  (the title's own share of it is next to nothing). Ice reads its mirror picture twice, once for what is behind it:
  that gets a ray of its own. Glass and wet films are not in the picture of the
  room's nearest surfaces: such a part sends its mirror ray itself.
  `bright_mirrors` (Strategic Space): the title adds what a surface mirrors as
  the screen shows it, which washes out a bright room. Its program runs once
  without the mirror and once with it, and the difference goes on as light;
  a sheet of glass mirrors by its angle, both sides; a crack laid over the
  floor, whose mask is the floor's at other places, mirrors nothing and keeps the dark of its
  vertices.
- **Under clouds, in a cave** (`Hand::overcast`, `shown`, `curtains`): with no
  sun the first lamp shines from a ball of its own, and all else is as on
  other stages outdoors. Where far more light falls on one part of a place
  than on another, light and picture multiplied as the screen shows them would
  leave the dim part black: there the light is worked out as it is
  (`throws` 2.2) and shown to the power `shown` (1 / 2.2), and the `eye` is
  open so many times as long as the camera is lower than a height (`above`:
  else, over the same place); it closes at once and opens at once, or (`slow`) by
  6 % a picture, so that what falls through the sun into a dark hall is not
  burnt. A light's ray goes
  on past a one-sided sheet of the mesh it left (made for a curtain's folds);
  not where a wall is one sheet of rock with the day behind it.
  A sheet of sky the title adds to the sky behind it is a hole in that. A
  first lamp as large as a house (the open top of a shaft) reaches every
  triangle's list, as the sun does.
- **Lamps the title says little of**: `glows` is what a part throws whose
  whole face is a lamp, a ceiling of light; a lamp that is `flush` stands for
  a share of such a part and has no spot of its own in a mirror. `flares` are
  fires the title plays from a sheet of their moments: each has a share of its
  own like a burst of fireworks, and gives the light of the moment the title's
  draw shows. `pulses` are colours the title changes all the time (a material's:
  the pixel block 8, row 10): the glows that follow one have a share of their
  own, by rays that meet them, and one of their draws says the colour of now.
  `dull_lamps` are lit ones it draws no
  brighter than a wall, `lit` names one burning piece of a part by its place.
- **Lights that move**: `passings` are a train's lit windows, a row of bursts
  along its way, each so bright as much of the train is before it; the draws
  of its cars say how far it has come. `thrown` makes a lamp of the picture
  the title throws over a place from texture slot 11: place and way come out
  of the title's own matrix, one ray a pixel asks whether a fighter is in its
  way. `rides`: a second body that goes past the first one for ever (a hotel
  round a lift). It is parked 2 km below it in the same room, so that a place
  says which body it belongs to; rays from what stands ask it too, where it is
  now, or while the room is made at any moment of the ride. A lamp's `reaches`
  and `haze` are how far its beam shows and how strongly.
  Ours come once a pass wherever a place has such lamps: in place of the
  first painted one, else right before the finished scene is read.
- **Which picture it is** (`gpu/picture_time.h`): the swap raises the number
  of the picture, and only then are the extra frames of the one that ended
  drawn. All that the light remembers from picture to picture is noted by the
  title's pictures alone, under `picture_time().picture`; an extra frame
  leaves nothing behind (`light_pass(over)`). What moves is known one picture
  late: `Followed` has it a step on for a title's picture, between the last
  two for an extra frame, and what stands in the stage is followed there, as
  the stage turns with the fight. `TTT2_RT_STATS` says how far off that was.
  A train is forgotten when its stage begins anew, and when none of its cars
  is drawn where the camera would see them (`PassedBy`).
- **Arctic Dream's deep snow** (`deep_snow`, `gpu/deep_snow.h`) is no part of
  the stage's files: its blocks are known by their draws, lit as ground, and
  stand among what moves, one picture late, with normals of our own. The ice
  under it sends its own mirror rays (`field_mirrors`), but not while the snow
  lies on it.
- **Faults of the files**: a model that is another's mirror kept its normals:
  the reader turns those of one-sided parts that look into the wall. `faces`
  names flat things whose corners have the direction of another side. Triangles
  so far off that they have light at their corners alone share it with those
  they meet there (`join_corners()`), or their few rays show as a chequer.
- **A slip in a list** (a part the files have not, one no state of the stage
  shows, one of a kind the list can do nothing with) is said when the stage is
  loaded (`stage::slips`): the light works without it, and nobody would know.
- **What stays the title's**: `as_is` parts go on with the title's light and are
  no part of the room (paper lanterns that fly, puppets before a lit sheet). A
  skinned one has no vertex the title keeps where its file has it: it is known
  by its first rows of colours and coordinates.
  The sky's small parts, a moon on four corners, keep their look too.
- **Which mark is sure**: one is known by its indices and first vertex. What
  the stage draws at a second place as well is no mark (`only_sure()`), and a
  list that names nothing else is said by the loader.
- **Which state a stage is in**: what one state alone shows are its `marks`.
  A floor of equal tiles without end (`repeats`) has one of them for a mark:
  the one the eye stands over says where the stage is.
  Single parts too small for that can be named (`mark_parts`), and where a wall
  only goes and nothing new is shown, the pieces that fly off it say so
  (`torn`). Where they flew before the light of that state was there, it comes
  as soon as it is; where nobody saw them, the wall's own marks do, missed in
  eight pictures running (one that fades before the camera is not missed) while
  camera and fight are on the same side of it.
  Where none of them is in the title's shadow picture, `stands` names what
  both states show: that says where the stage stands before the first fighter,
  and the marks among the scene's own draws still say which state it is. What
  is drawn before them has the light of the state before, for one picture;
  where the title changes its set of settings in that picture as well,
  `settings` names a number of it, and nothing is late.
- **Ground that repeats and what moves** (`RoomLight::Field`): on such a stage
  the scenery goes and turns with the fight, only the ground's tiles stand
  still in the world, each where it is the nearest to the fight. No light can
  be stored for them. Each tile, and each part that goes its own way (sails, a
  train), has a structure of its own among what moves, is drawn and asked by
  rays like the fighters, and its finished light goes to the title's shader a
  word a pixel. Tulips the title fades before its camera are not in that
  drawing, only in the light's way.
- **The light that stands still** (`gpu/vulkan/room_tracer.cpp`) is then
  traced on the player's card: which lamps reach each triangle, how much of
  each arrives at each point (finer points where a lamp's shadow has its
  edge), three turns of light thrown on, the same for the bursts by the same
  rays, and the light in the air. Two and a half seconds on an RX 9060 XT, so
  nothing of it is kept on disk. It goes to a second compute queue in pieces
  of some 4 ms, or to the drawing queue with pauses where the device has no
  other, and the finished room is brought to the card by the same thread: no
  frame waits for it. Until then, and if any of it fails (one line in the
  log), the stage has the title's light. A room that is ready only when
  a fight has gone on for a second waits for the next one: no fight changes
  its light in the middle. The place behind a break comes after the room; if
  something broke before it was ready, or there is no memory for it, that
  place has the title's light, and gets the new one where the scene ends or
  its camera jumps. Tests: `TTT2_RT_LIGHT_LATER=<ms>` holds it back,
  `TTT2_RT_LIGHT_REFUSE=<n>` refuses the n-th memory for it (0: that for what
  stays), `TTT2_VIDEO_MEMORY=<MiB>` lets the card seem smaller.
  `TTT2_RT_LIGHT_QUICK=1` makes a rough
  room, for a processor's driver.
- **Fireworks** (`gpu/stage_fireworks.cpp`): the bursts that burn at the
  stage's clock, no others. Each has a share of its own at every point of the
  room and of the air, multiplied by what it gives at that moment. Fighters
  shade each other from them, but throw no shadow into the room in their light.
- **The title's motion blur over a jump of its camera**: at some hits the
  title's camera stands near the fighters from one frame to the next, and its
  blur, which knows no cut there, draws a fighter out over half the screen
  for one frame (so does the game without the light). While the new light is
  shown, the velocity pass of such a frame is left out
  (`Renderer::blurs_a_jump`, by the upscaler's rule for a cut, `camera_cut.h`).
  `TTT2_STRETCH_BLUR=1` leaves it in.
- Every number that leads behind an address is held inside its table, the
  file is checked whole when it is read (`gpu/room_light.cpp`), each ray is
  looked at before it is sent, each loop ends.

- The title adds pictures for the air in its lamps' light. A short list by hand
  in the room says which: painted beams go, haze and dust take the light that
  is at their place now.

`TTT2_RT_STATS=1` prints what the passes and the fighters' draws take on the
GPU; `TTT2_RT_LIGHT_RAYS` and `TTT2_RT_LIGHT_OPTIONS` (1
rays for close shade, 2 for the lamps besides the first) change them for a
test, `TTT2_RT_LIGHT_BURSTS` the fireworks' strength, and `TTT2_RENDER_SCALE`
draws at a size no setting has. The whole game runs on Mesa's processor driver (`VK_DRIVER_FILES` with lavapipe's file, about two
frames a second in a fight): a new build of this starts there, with the
validation layer, before it sees a graphics card.

## Presentation on a computer

`runtime/src/title/` changes what the title shows, not how it plays, and
makes everything from the Wii U game's own files at start-up
(`title::prepare_presentation`, about 0.35 s).

**The title's archives** (`title/archive.*`). `content/hdd/dataNNN.ofs`
indexes `dataNNN.bin`: chunks `ofsi` (each entry's name hash, the CRC-32 of
its name with the register starting at zero, and a word) and
`ofsd` (one big-endian offset per entry into the `.bin`'s payload at 0x100,
plus the end; entries are 16-byte aligned and the low four bits give the
entry's length modulo 16). Every entry is scrambled by XOR with four 32-bit
linear congruential streams, one per big-endian word of each 16-byte block,
seeded from the name hash (x = x * 0xBDE95 + 0x8EF345, four times) and
stepped once per block (w = w * 1531 + 5011); most Wii U entries are then a
zlib stream behind a 16-byte `NRCZ` header (size, flags). Textures are
`NTP3` (BC1/BC2/BC3 blocks in rows, or ARGB8), fonts an `NFH` glyph table
plus an `NTP3` texture, texts `NTXB` banks. At start-up the title puts
every entry of every index into one tree by name hash, the archives in a
fixed order and the update's data100 last, so data100's newer copies of a
few entries win (a French text bank among them). The VFS can serve an
archive with entries replaced or added (`vfs::set_archive_entries`, calls
adding up): a rebuilt index, new entries after the last one, and the `.bin`
assembled from pieces of the original and the new entries.

**Menu buttons.** The title's menus ask which button confirms and which
cancels (`sub_03483B78`, `sub_03483C08`); the answer is a word at +8 of the
system settings object built by `sub_0864107C` (from the PlayStation 3
version's system setting; 1 on the Wii U: confirm with A, the right button).
The port overrides `sub_0864107C` to keep the object's address and writes 0
(confirm with the bottom button) unless a Nintendo controller is in use, at
start and whenever the controller changes. The help bar's icons follow the
same word. Fights read the buttons themselves, so they do not change. So do
a few screens of Mushroom Battle and Tekken Ball (Mushroom Battle's stage
list and how-to-play pages, Tekken Ball's how-to-play pages and VS rules:
`sub_029D1C14`, `sub_029D777C`, `sub_029AFE28`, `sub_029BD6F4`'s states),
which take A to confirm and B to go back while their help bars follow the
word: the port overrides the pad reads they use (`sub_034840AC`,
`sub_034843A0`) and, for their call sites only, swaps A and B while the word
is 0 (as `sub_02277A68` does for the pause menus).

**Icons** (`title/font.*`, `title/draw.*`). Button icons are glyphs of the
main font (data003, glyph table 3A27BC43, texture 4FC9A19E) at private-use
code points that name a button by place (E024 right, E025 bottom, E026 top,
E027 left, four on for highlighted ones; E036/E037 + and −; 2282/2283 L R,
2286/2287 ZL ZR; 253C… the D-pad; E015-E023 Tekken button combinations). Two
textures are made: neutral (face buttons as the font's own four-dot Tekken
button pictures with that button's dot lit, Start and Select as arrows) and
PlayStation-style (symbols, L1 R1 L2 R2, Start and Select, a split D-pad and
coloured dots, drawn with 16 samples per pixel and the font's letters). The
renderer swaps them in (`gpu/replacements.h`): a texture whose level 0 has a
registered MD5 loads the current set as RGBA8 instead, and loads again when
the controller changes (`host::on_controller_change`: the kind of the last
gamepad pressed, SDL's PS3/PS4/PS5 and Switch types).

**Controller pictures** (`title/controllers.*`, `title/pictures.*`). The
player entry screen pictures each controller that joined: the GamePad's,
Pro Controller's, Wii Remote's and Classic Controller's, white on its stand
in the middle (320x220), lit red or cyan on a player's side (1P, 2P) and
small (168x104), in pages 12 to 18 of the screen's texture sets (data007
FB833313 and 82DCEE9A, alike but for some pages' texts). The GamePad's
pictures show the device on the GamePad (while every device drives it,
the one used last) and the Pro Controller's that on the first Pro
Controller: a keyboard, a PlayStation-style or an Xbox-style controller
(any other gamepad) drawn here, or, for a Nintendo controller, the
title's Pro Controller. The drawings are signed distance shapes, white
with grey lines like the title's; the lit ones are made from them as the
title's are, measured: outside, a glow of the side's colour (FC0000,
00D9F9) whose alpha falls from about 190 at the edge to none 14 pixels
out; inside, a tint (FF0000, 00FFFF) mixed in 46 % at the edge and nothing
26 pixels in. The small ones are the pictures at 0.465 of the size, the
body's thickness showing below in a pale blue grey, on a soft black oval.
The pages are made when a picture's device changes, drawn beside the
title's start (some tens of milliseconds), and swapped in through
`gpu/replacements.h` like the icons.

**Fonts** (`title/font.*`). A glyph table (`NFH`) holds the font's size in
pixels at +4 and the glyph count at +8 (little- or big-endian, by font),
then from 0x450 a 32-byte record per glyph sorted by code point: from +4 its
box in the texture (x, y), left bearing, top above the baseline, advance and
line height (64ths of a pixel), width and height, and the code point
(big-endian) at +22; the rest is bookkeeping (the glyph's place among those
of its code points' high byte). Texts are drawn with the main font
(24 px, 3A27BC43/4FC9A19E), a plain one (descriptions, 7C74E49A/099AF947)
and the Korean and Japanese gothic fonts (22 px, help panels such as
Controller Setup; B1277EE3/C4C9633E, 46B70814/335915C9), which have Latin
letters; only the main font has the icon glyphs.

**Texts** (`title/text.*`). An `NTXB` record is two bytes, the length in
characters, the UTF-8 text and the English original (each padded with at
least two zeros), then its key (padded to four with at least one zero),
which the next record follows; the bank's index points at records, so a
text can change in place. In every bank (data003's
and data100's), names of the Wii U's buttons (English, French, Italian,
German, Spanish: "the X Button", "bouton X", "X-Knopf", "+Control Pad", …;
Russian, whose texts are the PlayStation 3's and Xbox 360's: "кнопку
START", "кнопку SELECT", "кнопку BACK"; and our Russian translations'
"кнопку A", "кнопками A, B, X и Y", "крестовину") become the buttons' icons, which
are always shorter, and the prompt "PRESS THE + BUTTON" and its
translations show the Start icon (the Russian texts' "кнопку PS", the HOME
Button elsewhere, stays). An icon in a text is
a symbol no text uses that all four fonts have (£ ¥ ¢ ª for the right,
bottom, top and left buttons, ＼ ³ » for +, − and the D-pad), its glyph
changed in each: in the main font to the icon's box and placement, in the
others to a box over unused glyphs (Þ, Œ, …; unused ideographs and Hangul
in the gothic fonts) where the icon is drawn, scaled to 21 texels, into the
font's texture (one per kind of controller). The changed banks and glyph
tables reach the title through the archive overlays.

**Title screen** (`title/title_screen.*`). The logo is a video ending on the
still in the title screen's texture set (data007 76C7E3CF). The new logo is
that still subtitled "ULTIMATE EDITION" in the brush lettering of its "Wii U
EDITION". The old subtitle goes: rows below the "TAG TOURNAMENT 2" banner
fade to black (the kanji tucked behind it) and its stroke that curls up
beside the banner is removed (thin bright parts connected to the subtitle).
The lettering is black ink inside a rough white shape that runs round each
word; the port finds the white (bright, near grey, connected to the
subtitle), the shape it goes round (closed and filled), and in it the ink
(dark) and windows onto the logo behind (the rest, where wide enough to
have an inside). "ULTIMATE" follows Excentrian's design for this logo
(issue #9): its letters' boxes and spacing, and the outlines of its M and
A. It is drawn finely (4x4 subtexels to a texel, averaged down for smooth,
anti-aliased edges): U is WiiU's ink, T, I and E are EDITION's (ends cut
from a neighbour rounded off) and L is EDITION's I with its E's bottom arm,
each stretched over its box, set where mostly black and cleaned up (only
its largest part, small holes and notches up to a texel wide filled); M
and A are filled from the outlines, their edge roughened by smooth noise.
Letters stay a texel apart. Its white is five texels wide round the ink
without its whiskers (an opening by a disc of 1.5 texels), give or take
half a texel of noise, at least two round the whiskers, and fills the
shape's holes (distances: an exact Euclidean distance transform).
EDITION and the underline are pasted
back from the Wii U still (the shape's large solid parts and what lies
close to them, so that highlight specks of the logo touching it stay
behind), the line centred where the old one was: EDITION moves right, and
the underline grows by repeating a stretch of itself. Video frames (BT.601
limited-range planes passed to the renderer's plane filter) that fit
a * Wii U still + b (least squares over the logo, b from the black around
it, the fit explaining over half the variance) become a * new still + b plus
what the fit left (the fade from white and the light sweeping over the
logo), small differences dropped as coding noise and the rest blurred where
the stills differ; chroma moves by a * the stills' difference. The copyright
lines (700x32 textures) lose the three words before the last seven ("Wii U
EDITION" before "& (C) 2012 …") and are centred again.

## The picture's shape: no black bars

On a screen that is not 16:9 (ultrawide 21:9 or 32:9, 16:10 laptops and the
Steam Deck, 20:9 phones) the game draws a picture of the screen's shape:
the scene sees more of the world, the 2D layer (HUD, menus, Lumen's
screens) stays a 16:9 box in the middle. display.ini's `picture = fill`
(the default; the launcher's Settings > Display > Picture: Fill the screen
or 16:9); `16:9` keeps the 16:9 picture with bars, as before.

- **Shape and size** (`Renderer::set_picture`, renderer.cpp): the shape is
  the window's (the screen's when fullscreen; `host::picture_aspect`),
  clamped to 4:3..32:9; within 0.3 % of 16:9 it is 16:9 and nothing below
  changes. Wider: as high as the 16:9 picture at the render scale, wider
  (1280x720 at scale 1 becomes 1600x720 at 20:9, 2560x720 at 32:9; the
  scene's width costs that much more per pixel pass); higher: as wide,
  higher (1280x800 at 16:10). Screen-sized targets then have a scale by
  axis (`Scale{x, y}` in `Target`/`Texture`; x = y = the render scale on a
  16:9 picture): every place that scaled a size, a copy, a viewport or a
  scissor does it by axis, and the translated shaders get the x scale
  beside the y one (`DrawConstants::pixel_scale_x`, `texture_scale_x`;
  GLSL `tex_scale2`, `dc.wide`). The game's own dynamic width (its scene at
  960 or 1024 of the 1280 columns when its GPU clock says it is slow) is
  scaled the same.
- **The scene's view** (`title/wide_view.cpp`): a camera's update
  (`sub_0878CA8C`, r3 the camera + 0x10, every frame for each of the
  title's cameras) makes its projection (+0xA0) and view-projection (+0x60)
  from the camera's field of view and its shape (+0x50, 16:9). After it the
  projection's x scale is the y one over the picture's shape (Hor+: the
  16:9 middle shows what the 16:9 picture shows), or for a higher picture
  its y scale the x one times it (Vert+), and the view-projection's column
  scaled the same: for every camera the update makes for a 16:9 picture
  (shadow and reflection cameras of other shapes are left alone), and the
  fight's render camera (`*(*(*0x1084FEBC + 732) + 392)`). The intros, the
  round call ("ROUND 1", "FIGHT") and the customization screens draw the
  scene with other cameras than the fight's: widening only that one left
  them stretched 1.25 times across a 20:9 picture, and the view snapped
  wider as control was given. The scene's culling
  (`sub_050F54E4` reads both matrices), its draws and effects follow; the
  camera's logic, which places the camera, reads the field of view and
  +0x50, which stay: fights are frame for frame the same (the frame-locked
  fight log: places, health, moves, frames, hit events, buttons and the
  camera's eye, target, field of view and shape; 4380 battle frames).
- **The 16:9 box** (`Renderer::boxed`, draw.cpp): a draw into the TV image
  (the target the title copies to the TV's scan buffer) with a depth
  buffer bound is Lumen's 2D layer: its viewport and scissor go into the
  box in the middle at the render scale, `gl_FragCoord` counted from the
  box's corner. The scene reaches the TV image in a draw without a depth
  buffer (the upscale from its own target) and stays across the whole
  picture (but in COMBOT TUNING's monitor, a part of the layout: drawn in the
  box, inside its frame, showing the scene's 16:9 middle,
  `Renderer::show_scene_middle`), as does a draw showing a picture of the scene (a texture of a
  screen-sized target: the pause menu's frozen fight behind it). Screens
  with a 3D scene behind (the main menu's stadium, Arcade's intros, fights,
  win poses) fill; 2D-only screens (the Offline menu, character select, VS,
  GET READY) fill with their background picture stretched to the picture's
  shape (below), their menus and texts in the box; movies keep the box and
  black bars.
- **Over the whole screen** (`Renderer::whole_screen`, draw.cpp;
  `gpu/screen_cover.h`): a quad of the 2D layer whose corners reach the
  screen's edges (within 3 of its 1280 x 720 pixels) is part of the screen,
  not of the layout. Lumen draws with two vertex shaders (known by their
  microcode's hash: sprites and plain colour quads), both placing a vertex
  at its float4 at +0 times rows 8-11 of uniform block 2, so its corners are
  read from guest memory. A picture of the screen's shape (a texture of
  about 16:9, all of it shown, as big as the screen or zoomed past it: a 2D
  screen's background, the select screen's zooming in, cross-fades) covers
  the whole picture, stretched to its shape (2x as wide at 32:9, 1.11x as
  high at 16:10), but for one whose border is black or see-through all
  round (`screen_cover::dark_border`, the ring of texels or BC blocks at its
  edges read once per contents, `Renderer::dark_border`): a logo on black
  (CRIWARE's at boot) keeps the box, as stretched it would only be
  squashed. After a stretched picture, as after the scene's, the TV image
  holds a picture as wide as the screen this frame (`tv_wide_`, reset by
  the TV image's clear). Over such a picture a plain colour quad (fades,
  cuts to black, the dimmed backdrop of a dialog) covers the whole picture
  too: in a box it showed as a dark box with the scene or the background
  at full brightness beside it (the Arcade's VS screen -> Promotion Match
  fade, the cut between the two Promotion screens). Over nothing wide it
  stays in the box, the bars black (the title screen's and the namco
  logo's movies have a white fill behind them). Movies (the Y/U/V quad)
  keep the box.
- **Effects past the box** (`screen_cover::spills`): over a wide picture,
  an effect of the 2D layer reaching past the screen's edges is drawn at
  the box's scale but not cut at the box's edges, where it ended in
  straight lines in mid-picture: a texture made big (1.25 times its size
  or more both ways: "K.O.", "PERFECT", GET READY's words and glow, YOU
  WIN's letters flying in) or blended by adding light (the VS screen's and
  the select screen's streaks, and light added past the screen's edges by
  a band sweeping through: the streak behind "K.O."). The layout (drawn 1:1
  and blended over what is under it: panels and portraits sliding in)
  stays in the box, cut at its edges; bands from edge to edge go on
  (below). The quad's
  viewport covers the whole picture and Lumen's matrix, in a copy of
  uniform block 2 in the upload ring, is scaled by the box's share of the
  picture (`spill_into_box`), so every point lands where the box put it;
  only when the game draws it over the whole 1280 x 720 screen (viewport
  and scissors), else it keeps the box. A 120 fps replay keeps its frame's
  decisions (`DrawRecord`). The game's point sprites (the select and VS
  screens' sparkles) and other effect shaders stay in the box.
- **Bands from edge to edge** (`screen_cover::across`, `Cover::kBand`,
  `Renderer::out_of_box`): a quad of the 2D layer from edge to edge of the
  screen across the way the picture is wider (higher), part of it the
  other way: a bar or a line under a menu (the menus' bottom line, the
  Gallery's "CHOOSE YOUR CHARACTER" line, the GET READY tip bar), a shade
  along the bottom (one column of an atlas stretched across), a plain
  colour strip. Boxed, it ended at the box's edges with the picture going
  on beside it; stretched, its middle would stretch too (a title on a
  line). Over a wide picture (and the whole screen as viewport) it spills,
  drawn as one strip of three quads: the band as the box shows it, no
  further than the box's edges (`band_ends`), and beyond them its colour
  and texture coordinates at the box's edge, its texels there drawn again
  out to the picture's edges (whatever the sampler's clamping).
- **Fills made of tiles** (`screen_cover::tiles_across`, `Cover::kTile`,
  `Renderer::out_of_box`): Lumen fills an area with a pattern by
  drawing one piece of a texture again and again side by side (the PAINT
  screens' fine dots over the room: some 900 quads of 32 x 32 pixels, all
  one 32 x 32 cell of an atlas, which cannot repeat by itself as a texture
  whose sampler wraps would). Each tile is layout-sized, so the box cut the
  fill at its edges, the room going on undotted beside it. `whole_screen`
  keeps, per piece (texture, texture coordinates, size), how far its quads
  reached in this frame and the last (`Spread`; only boxed textured quads,
  so only on a picture that is not 16:9). A quad at the screen's edge
  across the way the picture is wider (higher), at least partly inside,
  whose piece has 8 or more quads together from edge to edge, enough to
  lie side by side all the way (not a row of icons with gaps), is a tile at
  the fill's edge: over a wide picture (and the whole 1280 x 720 screen as
  viewport) it spills as an effect does, and its four vertices are copied
  into the upload ring with copies of them moved by the tile's own size,
  side by side out to the picture's edges, joined into one strip by
  repeated vertices: the fill goes on at its own density and on the
  game's grid, not stretched. A 120 fps replay keeps the decision and makes
  the copies again from its frame's vertices and constants.
- **Overlay and touch**: the overlay's quads (Practice's panels, the added
  fighters' gauges, PAINT's pointer, the top view's window) go in the box,
  its solids across the picture through the widened camera. The
  presentation fills a swapchain whose shape is within 1 % of the
  picture's (`touch::fill`: no bars of a pixel or two), and the GamePad's
  touch screen is the box (`touch::box_in`, `host::note_picture`), so the
  mouse and PAINT's strokes land where they are drawn.
- **The on-screen gamepad** (`host/touch_pad.{h,cpp}`: the layout in
  millimetres and the fingers; `host/touch_pad_look.{h,cpp}`: how it
  looks) is the overlay's lowest layer, over the whole picture. Its
  pictures are drawn in code, from distances to shapes, at the size they
  have in the shown picture (`note_image_height`): one of their pixels is
  one of the picture's, on any screen and with any upscaler. They are made
  on a thread of their own when the pad is first shown and again when that
  size changes (Upscaling, Upscale to), some 60 ms on a computer at
  2340x1080, and reach the renderer together with their quads. A control's
  shadow and glow have to end inside its picture, or they are cut off
  square: `tests/touch_pad_look_test.cpp` looks at every picture's border,
  each control and each direction held, at three sizes.
- **The shape changing** (F11, the window resized): once the window has
  kept a new shape for 0.3 s, between two frames, the screen-sized targets
  are made again at the new size with their content scaled into them
  (`check_picture`, `rescale_target`) and the copies made from them are
  copied again. `TTT2_ASPECT=20:9` (or `2400x1080`, `2.22`; `32:9,16:10@118`
  changes it after 118 s) gives tests a shape; `TTT2_PICTURE=fill|16:9`
  wins over display.ini; `TTT2_TRACE_WIDE=1` logs the projection changes
  and each kind of 2D draw over the whole screen once.
- **What stays as on 16:9**: the game's staging. A partner tagged out by a
  Tag Throw backflips away and, when his move ends, is put away inside the
  fighter who came in (a fixed move length, not a test of what is in
  sight): on 16:9 he is out of the picture by then, at 32:9 he vanishes at
  the side. Changing that would change the tag's timing, so it stays.
  The throws' cinematic cameras pick their angle at random each time, on
  any shape alike.

## Practice: position reset

In Practice, 3 and − (Select) pressed together put both fighters back
where the stage put them, as Tekken 8's position reset does
(`title/practice.cpp`).
The reset is the title's own start of a Practice round: the mode manager's
kind (+444) is 4 or 5 (`sub_06ECB3CC`), and a round starts
(`GameMode::Impl::state_game_preinitbattle`, `sub_0726BDA0`) with the
situation set-up `sub_039C2DB0` for situation 15. Its Practice positioner
(`sub_04F21428`, for situations 12 to 15) places the fighters as the
pause menu's POSITION SETTINGS say (by default 1 m either side of the
stage's centre, x = -1000 and 1000; the settings object `0x108D1C60` has
the start type at +24 and REVERSE, the player on the right, at +100), and
every fighter starts over, standing. The port runs that set-up at the start
of a frame of `GameMode::Impl::state_game_battle` (`sub_0726DF8C`), then
the camera calls of the title's own Practice restart (`sub_04A28490`): the
round's start camera (`sub_05FBB480(camera, 0)`) and, with REVERSE on, the
2P camera (`sub_05FBC0A4(camera, 2, 1.0, 1)`).

3 is the title's button, after its Controller Setup: a fighter's buttons
are at +2032 (1 to 4 = 0x200, 0x400, 0x800, 0x1000 held, 1, 2, 4, 8 pressed
this frame; directions at +2036), and the GamePad's own buttons at +2052,
which stay 0 for the training dummy; the fighter a side has in play is its
first member at `0x1087FB60 + 4 * side`, or that one's partner (+172) when
+7808 is 0 (`sub_05C5EF14`). The battle state keeps running while the pause
menu is open; the fighters' frame (`sub_03ADB118`) stops. That frame arms
the chord in the input layer (`cafe::os::arm_select_chord`, with whether the
GamePad's fighter holds 3): while it is armed, VPADRead holds a press of −
back for eight of those frames (the fighter sees a button two or three
frames after the pad has it), and if 3 is held by then the press is the
chord's: the game never sees it, and the battle state takes it
(`take_select_chord`). Otherwise the press reaches the game late, also
when it was let go meanwhile. 3 and − in either order reset, and − alone
still reaches the game. The position reset also starts the frame data
panels' totals over.

## Practice: frame data

In Practice a panel for each side shows its attacks' damage and properties,
frame data, posture and distance, as Tekken 8's Practice does
(`title/framedata.cpp`). It is read from the fighters' state after each
fighters' frame (`sub_03ADB118`, so it stops with the pause menu), from the
fighter each side has in play (player structs of 10592 bytes from
`0x10884B50`). Measured with per-frame dumps of the structs in scripted
Practice rounds (Jun against Jun: hits, a GUARD ALL dummy, the Counter
setting on):

| Field | Meaning |
| --- | --- |
| +0, +8 | position x, z (f32, millimetres) |
| +96, +100 | health (s16; 180 for a solo fighter) and its recoverable ceiling (equal for a solo fighter; tag rounds not checked) |
| +136 | the fighter's own moveset (+272: the one in use; a fighter hit plays the attacker's reactions from the attacker's moveset) |
| +212, +280 | the move in play's frame (from 1) and its record |
| +444, +448 | the attack in play's base damage and hit level (the attacker) |
| +488 | the combo's damage so far as dealt, after the multipliers (the fighter hit; 0 again once it recovers) |
| +872 | posture, low byte: 1-3 standing, 5-7 crouching, 12/13 down, 14 juggled, 25 airborne (Tekken 7's simple move states) |
| +1152 | the frame's hit events, for that frame only: on the fighter hit 0x800000 an attack hit it, 0x20000000 it blocked, 0x80000 a counter hit (0x20000 one the Counter setting makes); on the attacker 0x200000 its attack reached. Bits 12-15 hold its reaction's state while it lasts: 6 the hit's frame, 1 after it, 7 from the frame it meets the wall (a splat; later wall hits add 0x400000), 8 the floor |
| +522 | the move in play's last frame before the fighter can act (16 bits; a hit or block reaction's too) |
| +1160 | bit 0x100: the fighter can act, lit from the first frame its move can be cancelled into another or the first frame back in its neutral move |
| +1180 | the last hit's base damage (the fighter hit) |
| +2704 | bit 0x10000, on the frame it was hit: a punish (hit during its own attack's recovery) |

A move record (0x70 bytes) has its hit level at +0x10 (the second byte: 1
low, 2 mid, 4 special low (crouching jabs), 5 high; 7, 8 and 11 only on
item moves) and its first and last active frames at +0x64 and +0x68
(Jun's jab: 10, as Tekken's frame data gives its startup). Frame advantage
is the difference of the frames each fighter needs until it can act again:
Jun's jab +8 on hit and +1 on block, as in Tekken's frame data, d+3 −3 on
hit and −14 on block. It shows on the frame the hit or block lands, from
both moves' +522 (the attacker's attack, the defender's reaction), and is
checked by counting until both can act (+1160), which corrects it where the
defender goes on through other moves (a knockdown: +27 on the hit, +53 once
Jun's f+4 victim is up); the two agreed on every other hit measured. The damage multiplier shown is the one the
title's own DAMAGE display shows (120% for a solo fighter, 144% for a solo
fighter's counter hit, else the dealt damage over the base). The Counter,
Punish and Wall badges light from those markers, the ones the title's HIT
INFO shows COUNTER, PUNISH and WALL HIT from (checked against a player's
counter hits, punishes and wall hits with Reina against Jinpachi), and stay
lit for the combo, as those texts do; Wall lights on the frame the state
turns 7 during a combo, so a first splat counts as well as later wall hits.
No marker for CLEAN was found, so that badge stays dim. The
practice settings object (`0x108D1C60`) holds Action 1 at +4 (4: GUARD
ALL), the HUD Information rows at +48 to +76 (COMMAND HISTORY, HEALTH GAUGE,
DAMAGE INFO 1 and 2, COMBO INFO, HIT INFO, ATTACK PROPERTIES, HIT ANALYSIS;
1 = on) and Counter at +80; the panels stand above the hint line along the
bottom, where DAMAGE INFO 2's bars also go.

COMMAND HISTORY is on to begin with: the practice settings' defaults
(`sub_04F1F270`, r3 the settings: as the game starts, for the pause menu's
DEFAULT) set it on, and as a Practice round starts (`sub_04F2544C`, after
the saved settings were copied in) the port sets it on again, its pause
menu value too (the menu fills its values from the saved settings before
the round starts and reads them back as it closes). It can be turned off
for the session. Its row in HUD Information has the default cursor and
entry texts of a row whose default is on (HEALTH GAUGE's), so ON is green.
COMMAND HISTORY shows an input history after Tekken 8's in place of the
title's bar along the bottom. The title turns its bar on with
`sub_04F1EDAC` (r3 the practice HUD at `0x108D1D50`, r4 1: bit 0 of its
+4 set, then the bar started by `sub_04F1BB34`), from the settings word as
a round starts (`sub_04F2544C`) and from the pause menu's value as it
closes; the port makes it never turn on, and the word, which the pause menu
shows and sets as before, turns on the port's history instead. The
player's fighter (the side the GamePad drives: +2052, its raw buttons) has
its buttons at +2032 (1 to 4 held: 0x200 to 0x1000; pressed this frame: 1
to 8) and its direction at +2036 (bit n for numpad direction n, forward
being 6 as it faces); each fighters' frame either adds a frame to the
newest row or starts a row, and the overlay draws the last 27 in a column
along the left edge, from under the 1P name tag, with the main font's icons: the bold arrows at `0xE008` to
`0xE00F` (numpad order, 5 skipped; `0xE000` on the thin ones) and the
Tekken button pictures at `0xE014` + the buttons held (1 in bit 0 to 4 in
bit 3).

ADV. COLORS colours the fighters by frame advantage, as Tekken 8 does: from
a hit or block until both can act again, the fighter ahead blue, the one
behind red (by the advantage the moves give until one of them can act,
then by which one can). The title draws a fighter in a colour it multiplies
the fighter's with (four floats: red, green, blue, alpha; white leaves it
as it is, alpha below one fades the hair), which it gets from
`sub_04E1A0FC` (r3 the fighter): the fighter's own at +7840, or, with HIT
ANALYSIS on, a blue one (0.2, 0.4, 0.8 at `0x1030CD70`) while the fighter's
+1161 byte is 0. The port returns one of its own two instead for the
fighters it colours (1.7, 0.2, 0.2 and 0.25, 0.4, 1.8), until a quarter of a
second after the last fighters' frame, so not once Practice is left.

The position reset has a hint of its own at the bottom right, on the
line where the title puts its hints (Defensive Training's "Select +
button: Start", at the left: 23 pixels high at y 643 to 666 of the TV
image): Select's icon and 3's button picture from the main font's texture
with the port's icons for the controller in use (neutral or PlayStation,
`font::neutral_icons`/`playstation_icons`), "+" and "Reset Position" (in
the language shown) in the label font outlined as the title outlines its hints. The panels and
the top view stand above that line (their bottom at y 634, whether DAMAGE
INFO 2's bars are on or not; those bars share the line). The title's own
hints stay where its HUD movie puts them: their place is in that movie's
data, not found (its text is kept as glyphs, not as a string).

The panels are pictures over the title's image (`gpu/overlay.h`): quads in
the TV image's 1280 × 720 coordinates from one RGBA atlas, which the
renderer draws over each presentation image (`gpu/vulkan/overlay.cpp`, an
instanced draw blended right after the TV scan buffer is copied in), so
extra frames have them too and nothing reaches guest memory; TTT2_CAPTURE's
TV captures are saved again with them. They last a quarter of a second
unless shown again, so they go when the fighters' frames stop. The atlas
holds the panel, the title's own: the main menu's player box (data007's
menu textures, an NTP3 of 800 x 116 in BC3, drawn by the title as light
over the scene, black round it), cut into a nine-slice whose edges keep
their size (the top left corner's cut and inner step, the bottom right's
notch) and whose middles come from a plain stretch of rim. What the
texture's edges reach without crossing the rim's line (brighter than 60;
the glow round it is as bright as the glass inside) is outside, the notch
closed where its glass ends (it meets black there); the outside's glow
becomes light (its brightness the cover, its colour at full strength), the
inside dark glass at 72% and the rim opaque, all at four texels a pixel,
filtered, so the outline cuts smoothly on larger screens. 2P's has its
colours turned to their opposites (the teal rim red). Without the texture
a box drawn in its likeness stands in. The panels sit in
from the screen's sides under the fighters, and the glyphs of the title's Japanese gothic font (labels)
and main bold italic font (values), neither of which has a space glyph: ASCII, Latin-1, Latin Extended-A and
Cyrillic, for the panels' words in each language shown (`words::` in `framedata.cpp`: the game's own HUD words
where it has them). A label too long to leave its value room is drawn smaller; the flags' row (Clean, Counter,
Punish, Wall) closes its gaps, then shrinks, where a language's words are longer.

The pause menu's ULTIMATE SETTINGS row takes the place of TOUCH SELECT, which
opens the GamePad's Easy Input screen. The pause menu is a Lumen movie
whose script calls native functions by name (registered by `sub_04F26xxx`
for Practice's own, `sub_085Bxxxx` for the menus'). Choosing a row it
switches frames (`MenuDelaySwitchFrame`, `sub_085A7C38`, the frame's name
at r4: `FramePracticeEasyInput` for TOUCH SELECT); entering one it puts the
focus on a row (`MenuContainerSetFocusName`, `sub_085AA2D8`: r3 the row,
r4 the menu); rows show and hide by `MenuSetVisible` and
`MenuSetFocusable` (r3 0/1, r4 the entity's name). ULTIMATE SETTINGS is HUD
Information's frame (`FramePracticeMenu01-09-04`, reached through ADVANCED
SETTINGS) borrowed: TOUCH SELECT's switch goes there instead, and while it
is ULTIMATE SETTINGS its header, its eight rows' labels and descriptions
(practice texts 1039, 669, 670, 674 to 679, 824 to 847; SLOW MOTION in
ATTACK PROPERTIES' row, FULL GAUGE in HIT ANALYSIS') say its own, and its
rows' values are its settings.
(ADVANCED SETTINGS itself has no spare row: its frame holds its five.)
Those values are
select values (`SelectValuePracticeMenu01-09-04-NN`, names at `0x1031C9C8`
on, 0x24 apart; cursor 0 ON, 1 OFF) that the title fills from the practice
settings' HUD words as the pause menu opens (`MenuSelectValueSetCursor`
through `sub_04F9FB6C`) and reads back (`sub_04F9FB8C`): the port sets
them as the frame comes and again once its focus is set (the title may
refill them from the HUD words in between), reads them every battle frame
while it is up (a pause menu closed from it is gone before the port could
read them after) and gives HUD Information its own back. A value is drawn
green at its row's default and yellow otherwise by its entries' styles
(entries of 40 bytes from the pointer at +348, the style at +36; +368 the
default cursor): a row whose default differs from its HUD Information
row's (COMMAND HISTORY's is OFF, the panels' on; COMBO INFO's and HIT
INFO's ON, HITBOXES' and TOP CAMERA's off) takes the styles and default of
a row whose default is the one it needs, and gets its own back when HUD
Information next shows. The title's practice code reads the menu's values
back through `sub_04F9FB8C` as the pause menu closes (and applies the HUD's
parts from them); while the rows are ULTIMATE SETTINGS', it gets HUD
Information's own values, as they were when the submenu opened, so a pause
menu closed from the submenu does not turn on DAMAGE INFO 2's bars with
ADV. COLORS, nor turn off COMBO INFO and HIT INFO with HITBOXES and TOP
CAMERA (the menu's script shows the values through its own native). Its back, to ADVANCED SETTINGS' frame, goes to
the pause menu's own instead, with the focus on the ULTIMATE SETTINGS row
(`MenuItemPracticeMenu01-13`); entered as HUD Information again, its rows
show again. Texts are rewritten in the loaded banks in guest memory (found
once by a scan of MEM2 near the menu and practice banks' keys, ~105 ms at
the start of a Practice round) while needed, and put back after: the row's
description (menu text Manu_1669, which other menus may show) while
Practice runs, the submenu's while it is open; a text can only take the
space of the one it replaces. The row's label, longer than TOUCH SELECT's
space, is set on the row itself whenever the pause menu's frame comes up
(`MenuEntitySetText`, `sub_085A9978`: r3 the text, UTF-8, r4 the
entity's name); the pause menu's labels come from the movie's own data,
not through the script (`MenuEntitySetTextID` is not called). The texts
are in each language shown (see Language), each within that language's
space; one that does not fit is English's. SLOW MOTION's 1/2 and 1/4 take
the place of the ON word of the language shown (ON, OUI, EIN, SÌ, SÍ,
ВКЛ).

HITBOXES draws where the title tests attacks against bodies. Each fighter
has 14 spheres on its bones (+2168, 24 bytes each: the centre, the radius
at +12 and again at +20, its square at +16), placed every frame from its
bone matrices (`sub_03C74F50`, bones from the table at `0x101F51A4`),
large (a hip's 440 mm). An attack tests line segments, at +2072 (24 bytes
each: two ends; at most four, their number in the byte at +1158 on the
frames they are tested), against the other fighter's spheres
(`sub_039C0948` → `sub_039C0508`, each line against each sphere by
`sub_039C006C`: hit when the line passes within the radius; the extra
radius `sub_039C0460` adds is 0 for fighters of equal size). The move's
hitbox bones (its record's +0x60, four bytes) give the lines: a point at a
fist or a foot, a forearm or a shin from a bone to the next. The eight
spheres at +2504 (16 bytes: centre, radius, scaled by +1652) are the
fighters' push spheres, not drawn. The port draws the spheres as 3D solids
in the fighter's side's colour (red where a line crossed them, for a third
of a second), the lines as thin capsules in front of everything, fading,
through the camera that renders the scene: the camera manager
(`*(*0x1084FEBC + 732)`) keeps it at +392, a camera holding its eye,
target and up at +0x10, +0x20, +0x30, near and far at +0x48 and +0x44,
aspect at +0x50, its projection at +0xA0, view at +0xE0 (row vectors, the
view looking down its −z; the default Practice camera has none of its
rotation) and the two multiplied at +0x60. The overlay (`gpu/overlay.h`)
takes the solids with that matrix: the renderer casts each pixel's ray
through its inverse and finds the capsules' surfaces exactly, shading them
by their normals (lit from the camera, brighter at the edge, rings at even
heights and angles), the bodies' nearest surfaces only (their depths in a
first pass, then their colours where those are nearest, blended once),
the lines last, without depths.

SLOW MOTION (OFF, 1/2, 1/4) holds the battle's frame (`sub_0726DF8C`,
which runs the fighters, their pushing and knockback, the camera, effects
and the HUD) on all but every second or fourth frame while the fighters
are in play, the title showing the same scene in between, as Smash Bros.'
training mode steps its frames. Holding only the fighters' frame
(`sub_03ADB118`) made them wiggle: the rest of the battle frame went on
moving them (pushing apart, knockback) at full speed. The pad steps with
it (`os::set_input_step`): VPADRead shows a change on every second or
fourth read only, with every button pressed since (one pressed and let go
in between as held for that read), and the frames that run are those after
such a read, so no press is lost (Start opens the pause menu at 1/4; on a
held frame it went unseen). The stepping lasts a quarter of a second
unless set again each battle frame, so the pad goes back to usual when the
battle's frames stop; the pause menu, run from the battle's frame too,
keeps its speed, as frames are held only after one whose fighters ran.
Its row (ATTACK PROPERTIES') has three values where that row has two: its
select value's entries (a vector at +348/+352/+356, 40 bytes each) are the
port's three while the row is ULTIMATE SETTINGS', the row's own put back
before its looks (the title frees them). An entry's text is the menu's
text kind and id at +32 and +36 (the value as drawn, with its arrows and
its colour in the text's control codes: U+FFF2 and two code units, FF20
FF20 green at the row's default, FF20 FFFF yellow otherwise; read through
`sub_045590E0`), or, with both 0, its own string (inline at +4 up to 15
bytes, else at the pointer at +20, its length at +24, room at +28): OFF is
the row's own green OFF, 1/2 and 1/4 its yellow ON's text with the word
changed. (What the port called the entries' styles are these text ids.)

TOP CAMERA shows the fight from straight above in a window between the
panels while the main camera stays as it is: over the fighters' middle,
their line across the window with 1P's end on the left (up, the way away
from the default camera), high enough for both with a metre round them,
with the render camera's own projection; it eases there (a sixth of the
way a frame following the fighters, a tenth rising or sinking as they part
or close in), placed at once when the window comes up. The title draws its frame once;
the renderer draws it again (`gpu/overlay.h`'s window, `Renderer::
view_constants`): the frame interpolation's log of the frame is replayed
once more after its extra frames (`begin_replay(0)`), every draw reading
its recorded constants, in which the camera's view-projection matrix (as
the camera holds it, or transposed, in the block's byte order, within the
first 4 KiB of a block: a few blocks a frame) is replaced by the one from
above; the TV image that replay ends in is kept, and the overlay shows its
middle half in the window, the solids drawn over it through the matching
matrix. The renderer looks for the cameras of the last few frames the
port showed, as the frame it replays may be one or two behind. Logging
the frames and recording their constants, which interpolation does
anyway, run while the window is on at 60 frames a second too
(`Backend::logs_frames`, asked at each swap). Carried targets get the
frame's start back for the replay and its end after, as for the extra
frames, and every other target the frame wrote is copied aside before the
replay and put back after it: later frames may read one without writing
it first (the pause menu keeps the picture of the scene it opened over,
and showed it from above). A replay in which the camera was not found
(a frame rendered from the pause menu's camera, as it closes) keeps the
window's last picture. Only frames that showed a new window are replayed
(`overlay::window_generation`): not a held slow-motion frame, nor the
pause menu's first frame, which takes its picture of the scene (replaying
it on Fallen Garden left a 256 x 256 corner of the stage's work target, in
its purple, in that picture). The title culls its scene for its own camera, so
what that camera could not see is missing from above (the floor is
whole); 2D effects the CPU places on the screen stay where they are on it.
(Writing the matrix into the render camera itself at the end of each
battle frame, `sub_0726DF8C`, turned the main camera instead; the title
then culled for it too.)

Easy Input crashed with an added fighter: it keeps each fighter's four
GamePad move slots in a table of 59 (`0x108638F8`, read through
`sub_02774188`, written through `sub_027741EC`), and both stop the title
(a store to address 0) on a larger select id; its state machine
(`sub_0239AA84`) loads them (`sub_0239CBD4`) once the screen asks (bit 0x2
of `0x108516EC`). Practice no longer opens it, and wherever else it opens,
added fighters get empty slots of their own (not saved), so it loads for
them too.

## Input delay

The Wii U game acts on a fighter's buttons two frames after it reads them,
in every mode; Cemu's "Reduce input lag" graphic pack takes that away by
loading 0 in its place (`li r7, 0` at `0x02EF885C`). The port leaves it
out by default (`title/input_delay.cpp`). Each frame a fighter's input
(`sub_03F536C8`) puts the pad's buttons at the front of its side's queue
in the object at `*0x107B391C` (`sub_02EF7DC8`; per side a deque of
words at +4 + 24 * side) and takes the buttons of as many frames back as
the object's first word says (`sub_02EF8828`: it drops the oldest until
that many and one are left and takes the oldest). That word is set by
`sub_02EF9010` when a mode starts (`sub_06ECC76C`, `sub_06EDCD8C`) to the
title's default, which only `sub_05C5D7B0` reads (the word at
`0x107CDE3C`, 2 in the game's data), and by Practice's Input Delay setting
(`sub_04F24EFC`: 1 to 5 bars give 15, 10, 8, 5 and 3 frames from the
bytes at `0x1031C658`, off the default). The port replaces what
`sub_05C5D7B0` returns with display.ini's `input_delay` (no: 0 frames;
yes: the game's own) or `TTT2_INPUT_DELAY`, so with 0 a fighter acts on
the buttons of the frame they are read in, and Practice's bars still
delay as they say. The game logs `ttt2: input delay: 0 frames in place of
the game's 2` when a mode first asks; `TTT2_TRACE_INPUT_DELAY=1` logs each
delay the queues get.

## Arctic Dream's deep snow

Arctic Dream (Finland) has snow on the ground that the fighters push down
as they move through it and that fills in again behind them. The Wii U game
keeps all that runs it (`title/snow_field.cpp`): the update each frame
(`sub_083F8B54`, handing the blocks to its SnowField360 worker threads), the
draw (`sub_08381DEC`) and the stage's SnowfieldSettings. Its setup
(`sub_08381794`, special 5) has nothing where the snow's blocks are built:
after laying out its memory it loops over the 6 x 6 blocks and gives up at
the first, so the snow is off on a Wii U too. The port keeps that loop from
running (the grid's rows, `*0x109188CC`, read as 0 for it) and builds the
blocks itself before the worker threads start (`sub_083F8B34`), with the
title's own mesh (`sub_04FA4050`, three buffers), cell pool
(`sub_083F90B8`) and draw settings (`sub_04FA3414`): 14 x 14 cells of
3000-unit blocks (the sizes from `0x109188AC`-`0x109188D4`), each vertex's
snow, the cells' corners and bounds. The title's draw of such a mesh
(`sub_04FA3018`) draws only meshes without indices, of 48-byte vertices
(position, colour, texture coordinates twice), and the update writes
64-byte vertices with indices: while a block is drawn (`sub_083F8BB4`) its
mesh has, in place of the buffer drawn, those vertices as one triangle strip
over its cells (`+208` = 0; 2 would be quads), or, for a block at rest
(every vertex as high and coloured as the others), one quad, from the
default heap (the meshes and the update's jobs, `+19448`, come out of the
title's graphics heap, which has no room for more). The draw takes room in
the renderer's buffer for the frame, which the game's other draws share:
drawn as quads, 50 KB a block, some 20 blocks in a wide shot filled it and
the game stopped at an assertion (`sub_089B8100`) in the next draw that
asked. The snow is drawn 4 units above where it lies: far out, the stage's
own flat snow lies where the snow does at rest, and the two took turns in
front. The blocks' meshes have the picture of the stage's own snow
(`0x10020148`), read at all its sizes (`sub_04FA543C`, which the title gives
the full size alone): a mesh without a picture is drawn with the one the
draw before it used, and that was the ice of a piece broken off the ground
where a fighter had just landed.
The shader of these meshes shows a vertex's colour as it is, without the
scene's exposure (0.5) or its light, and the title's colour for snow at rest is
white: a burnt white disc in a village at night. The colours are drawn at 0.37
(`kLight`), where the snow meets the stage's own without an edge; the traced
light puts its own in their place.
The worker threads look for the bodies that stand in a block
(`sub_05580234`) and copy their matrices through the title's one current
matrix (`0x10947640`; `sub_08A00408` puts one there, `sub_08A003BC` takes it
out), which the draw's thread uses at the same time. The falling snow, turned
to the camera through it (`sub_05407B74`), then got a body's matrix, and its
flakes became long lines from one point. The worker has a place of its own for
it.
The update runs on the draw's thread. display.ini's `deep_snow = no`
(the launcher's Settings > Display > Deep snow; Android's default, and its
Low and Medium graphics) or `TTT2_DEEP_SNOW=0` leaves the snow off
(`TTT2_DEEP_SNOW=1` turns it on over the file); `TTT2_TRACE_SNOW=1` logs
the blocks built and, every 300 frames, the blocks drawn.

## Fighters as models on the select screen

A fighter picked on the character select screen stands there as a model, in
place of the big picture (`title/select_models.cpp`): he comes out of a white
flash while his picture fades, shows himself with his taunt, looking at the
camera, and then goes into his stance, looking at the other team. The VS
screen before the fight changes to the four of them as well. The title loads a
fighter's files from the pick on (`sub_0715F33C` asks the loader for the
picked records' slots every frame), so the model is there about a second
later and nothing more is loaded for it. What the title does not do on this
screen is draw a scene: its draw (`sub_0715ECB8`) passes the flags 59, where
every other mode with fighters passes -1. The port passes -1 too while a
model stands there.

- **Slots**: bit 0 is the player, bit 1 the member (0 player 1's first, 1
  player 2's first, 2 player 1's second, 3 player 2's second). A slot nobody
  is picked for holds the title's dummy. Mokujin and Combot, who fight with
  others' moves, are lent some here (`lends_moves`).
- **A picked fighter** is put into the situation CUSTOMIZE shows fighters in
  (kind 27), alone: the title's set-up for all four (`sub_039C2DB0`) wants all
  four there. `sub_041CF4B4` resets the player and reads the record,
  `sub_041CFB0C` places the fighter and starts the first move. Then each frame
  runs as a battle's does, for this fighter alone: the move (`sub_0414FA10`),
  the pose (`sub_065D9FC0`, with the look of head and eyes), the model's place
  (`sub_0348FEF0`). A model is skinned and drawn while the player's +996 is 1.
  He stays unseen for his first 20 frames.
- **His hair and clothes** hang on chains of bones that the title swings after
  each frame, in the task that also loads the models (`sub_03905B54`, from
  `tk::Characters`), and only while a byte says that the fight goes on: +560 of
  what `0x107AB0CC` points to. The fight's frame alone writes it
  (`sub_039C8FCC`; the main menu and CUSTOMIZE run that too). With it off the
  pose puts all those bones where they were modelled, and a fight left by the
  pause menu leaves it off: Lili's hair stood out behind her like a board on
  the next visit. The port sets it in each of its frames. A fighter who is
  placed asks for the chains to come to rest there (`sub_05E4AC4C`: 20 steps
  at once, `sub_05E4AD34`, with the floor at 0, `sub_05E4AE24`), as the title's
  own set-up does.
- **His shaders**, with ray traced light: the first time somebody is shown the
  driver takes half a second to two for them. In his third unseen frame he is
  drawn as he will stand there, in a picture whose whole scene is "unseen"
  (`gpu::kUnseenSelect`; see `title/unseen.cpp` above) and which is not shown.
  They are made on the light's own workers, and his art stays until they are
  there (`gpu::select_ready`), 5 s at most. The VS screen does the same, with
  one picture for all four. The title leaves draws out while it is behind (one
  frame in eight on a busy computer's load screen), and with them that picture:
  what asked then asks again in the next frame, until a draw has taken its
  number (`title/unseen_ask.h`, unseen_ask_test). Before, the four waited for
  it in vain, longer than the screen lasts, and it kept its flat pictures.
- **How he shows himself** (`show_moves`): a fighter from Tekken 8 with his
  animation of that game's select screen (`T8_select_l`, `T8_select_r`, which
  the importer adds to his moves; none in packs made before 0.12.0). Else his
  taunt, by name (`kTaunts`; most of the title's fighters have none). Else his
  part of the team intro, `<xx>_slm` on the left and `<xx>_srm` on the right,
  who has a gesture (the partner's, `_sls` and `_srs`, mostly stands still;
  of an added fighter those are taken first). `gesture` looks through a move by
  how fast head, hands and feet go, and it is shown from just before the
  gesture until half a second after it. Kazuya and a few others have a pose
  alone: he is shown in his stance and goes into the pose. A move starts later
  than its first frame by the player's +256 (4096 a frame), from which the title
  makes the frame number (+212) and the time (+248) anew every frame. The screen
  waits for the last one to finish, 8 s at most; a button skips that, as always.
- **Into his stance** (`blended_pose`): with the title's own blend between two
  moves (`sub_06899470`, state at the player's +2992), which goes from the pose
  the last move ended in. In a fight it takes 4 to 16 frames (`sub_06897260`;
  +516 is a length asked for), here 36 with a soft start and end (its count of
  what is left, +3064, is written before each frame). What a move has done to
  his place, height and turn ends with it at once: that is measured by his chest
  in the first frame, given back, and taken away over the same 36 frames. His
  body's turn and where he looks go with it. A pose with the chest or an arm
  turned nearly the other way round than in the stance isn't used if there is
  another (`opposite`): any blend goes through half a turn in a few frames.
- **His stance** is a move of one to twenty seconds that a fight starts again
  where it reads the pad (`sub_04154294`). Nothing does here, and it stood
  still on its last frame: the port starts it again at its end.
- **His voice** (`title/select_voice.cpp`): what the taunt says in a fight, once
  the announcer has called the name (the calls are played with a handle, which
  tells when they are over). The sound bank of his voice is asked for as the
  match does it, into the list the match uses for his slot, and given back when
  the screen gives back its own sounds. The poses are silent. A shout brings its
  face with it (0x82F9); Noctis's taunt says his without one (0x82FA) and
  starts a face animation with a row of its own at the same frame (0x82F7),
  which the port runs when the voice is said. No other face row runs here.
- **He looks at the other team** (`settle`): the title's look turns more than
  head and eyes. The upper body goes with them, by up to 40 degrees and over
  some 40 poses, and a move's first poses are a blend with the move before. A
  body turned by what one pose without the look shows was up to 51 degrees off,
  mostly open to the camera, and a neck that turns 25 to 35 degrees (Raven,
  Gigas, Fahkumram) did not get round to the others. So he goes through his
  whole stance unseen, looking at them, until nothing changes any more, and his
  body is turned by what his chest lacks to 49 to 66 degrees off the camera.
  The look (`sub_03BF7FE0`) does nothing while the opponent's model is not
  there: until then a fighter in his stance is his own opponent (`pose`). It
  also takes the eyes' target from another place than the head's: the
  opponent's head bone as it is in the world. With him further to the front the
  eyes went up to 26 degrees (their limit) back towards the camera. For as long
  as a pose is made that bone is where the head's target is. Where he looks to
  depends on his side and row, not on his place: from far back the other team
  is nearly where the camera is.
- **Where he stands** (`title/select_room.h`, select_room_test): the first of a
  team in front, the second behind and further out, each as far from the others
  as they need, so that nothing of one goes through another. It is measured on
  his skin (`takes_room`): the title has a fighter's meshes in one buffer, with
  four bones to each vertex (`skin`), and 3000 to 4000 of them are posed as he
  was in the poses he was placed by, 12 of his stance and 16 of what he shows
  himself with. How far he goes to the other team is kept by height and depth,
  how far to the camera and away from it by height and across, in cells of 4
  cm. Two are clear of each other side by side or one behind the other. The
  first ones stand as near to the middle as they let each other, up to half of
  half the picture from it; the one who reaches further than that goes back,
  and so does everybody who is not clear of somebody nearer. While he shows
  himself he may stand further out and back, and comes to his place with the
  way into his stance; who stands behind him makes room for that long. While
  his partner is still being chosen, the art of whom the cursor is on stands
  beside him, in front of the scene: further out it would cover his face. Until
  then he keeps as far in as a first one gets, the other team's first makes the
  room, and what is missing he goes back (`One::beside_art`). It is
  measured in his ninth unseen frame: before the third the title has no skin of
  him, before the fifth hidden swords and wings are not put away. Hair and
  clothes are taken as they hang then; a sword he only has in what he shows
  himself with (Clive, Noctis) is not in it. A tall or broad one stands further
  back, a short one higher (`place`; wings and spikes by `kBroader`), and
  nobody's eyes are higher in the picture than the line under the names
  (`kEyesAt`; player 1's second has the player's plate there as well): who
  would be stands that much lower.
- **The camera**: the scene is drawn with the camera manager's current one, one
  of its list; `sub_060AEC38` makes one current and makes its matrices. It is
  5.8 m in front of the first ones.
- **The names** (`take_arts`) are parts of the arts' clips. The select screen's
  stay where the title has them, over the fields of the team bar. The VS
  screen's go over the fighters' heads; two that would be over each other give
  way by half each (`names_apart`). A part has its place at +56, and that
  counts only with the flag +204 (`sub_08C4F320`; +205 is the colour's); its
  picture's ends are at +120 and +128. The movie flashes through other
  fighters' names first and makes the part anew each time, a copy of the one
  before with the place it was put to. Some names have two such parts, the
  first one of the flashes (player 1's second, the fighters who came later):
  what the port put is kept for each by its depth, or each takes the
  other's place for its own and the name leaves the picture in a few frames.
- **The background** is the screen's own, a picture over the whole screen that
  would hide them: the renderer puts it behind the scene
  (`gpu/vulkan/backdrop.cpp`), with whatever the title draws before it (a ghost
  battle's rank panel, on the VS screen).
- **The picture's effects** (sunbeams, glare, brightness) are the stage's, and
  the coming one is loaded behind the VS screen: the title's own reset
  (`sub_04E92274`) takes them out for this picture, and they are put back.
- **The random numbers** the fighters' moves draw (+540, a move's variant) come
  from the title's: they are put back after each frame here, so that what
  comes after, the random stage for one, is what it is without the models.
- **The VS screen** (`sub_06F27EB4`, its movie's frame) lasts as long as
  without them. As soon as all four are loaded they stand there in their
  stance; is one late, the pictures stay. The title has set the fight up by
  then: the players' records are kept and put back when the screen is over, so
  the fight begins as without the models. It sets the fight up once more when
  the stage is loaded, half a second to more than a second later. What that
  made is what is put back, and the four go on as they stood in the picture
  before (`Kept::shown`): placed anew they began their stance once more in the
  middle of the screen, heads and eyes straight ahead, into the camera. Every
  such screen begins with nobody placed (`reset`), whatever the select screen
  or the match before has left.
  The screen can be over before anyone stands there: the pictures come 128
  frames after its movie starts, + ends it at once, and the title counts its
  240 frames from the first even while the movie waits for its pictures (they
  were once 2.7 s late from a busy disk). The players are therefore lent only
  when somebody is there, and the end is counted from the first draw after its
  last frame, at the latest with the fight's first draw
  (`title/versus_picture.h`, versus_picture_test). While they are lent the
  fight's counters (`sub_052FBDC4`: life bars, names, timer, DAMAGE) are not
  drawn; before this they were lent from the movie's start and in such a fight
  never given back, so it had none of them to its end.
  Both screens end with a fade to black (`*(*0x10872CB8 + 208)`, +20 is 1
  while it runs), and with it the scene (`faded`): the black is gone in the
  next picture, and the four were there once more in full light.
  Two things of the coming fight are made ready behind it, and both had to
  learn of the models: a fighter who stood on the select screen still has the
  vertices of there, so the unseen drawing gives every fighter its stand-in
  (`unseen.cpp`), or the fight would make all his shaders once more in its
  first pictures; and the stage's second place, the one behind a break, is
  taken over while the models' lamps are on (`light_made`), or the load screen
  would wait 10 s for it in vain and the fight be without the traced light.
- **Where it stays as it was**: online, in Team Battle's select screen (its
  teams stand there as small faces) and in the title's demonstration.

display.ini's `select_models = no` (3D Fighters on Select in the launcher's
Settings > Display and in DISPLAY SETTINGS) or `TTT2_SELECT_MODELS=0` leaves
the select screen as the Wii U game has it (`TTT2_SELECT_MODELS=1` turns the
models on over the file). A change in the game's Options counts from the next
select screen on.

## Graphics settings in the game's Options

The main menu's OPTIONS has a row GRAPHICS, and DISPLAY SETTINGS four rows
more: display.ini's settings, changed while the game runs. The parts:

- **The menus' file** (`title/menudata.cpp`, `add_graphics_menu`; entry
  `0x4615C394` of data100, the one Solo Ghost Battle's row is in). GRAPHICS is
  a frame `FrameMode007-06-01` made from GAME OPTIONS' (`FrameMode007-01-01`,
  interface `IFMainMenuL`), with its own rows, values and lines; its row in
  OPTIONS is DISPLAY SETTINGS' over again. DISPLAY SETTINGS
  (`FrameMode007-04-01`) gets its rows between PLAY STYLE and DEFAULT, so that
  the title's three keep the row numbers and names their scripts go by; the
  lines under the rows are found by number (`StaticMode007-04-0<n>`), so
  DEFAULT's is renamed. The title compiles a script that is Xtal source in
  place of bytecode, so the new scripts are source. The interface has twelve
  bars, but its information bar begins below the tenth: `kMaxSettingRows`.
- **The way to the port**: the scripts call `lib::MenuDebugPrint` (the native
  `sub_085ABCE0`, empty in the title) with `graphics open|tick|close|default
  <screen>`. `title/graphics_menu.cpp` hooks it. On each tick it reads the
  values' cursors (`MenuSelectValueGetCursor`), so moving them, and the frame's
  look, stay the title's: a value that cannot be chosen is passed over, a
  locked row's is put back. Locked rows can be gone to, to read why; their
  colours come from `MenuMenuItemTextSetColorEx` and
  `MenuSelectValueSetColorEx`.
- **The rows** (`title/graphics_rows.cpp`, no game and no renderer:
  `tests/graphics_rows_test.cpp`): which there are on each system, their
  values, when they are locked, and the texts in seven languages. What the
  card can comes from `gpu/graphics_can.h`. A variable of the environment that
  counts in place of a setting locks its row and is named.
- **A change** is used 0.35 s after the last one, or when the screen is left:
  `display::change_file` reads display.ini again, changes that setting alone
  and writes it (a file that cannot be read or written is left alone: the
  change then counts for this run, the line says so, and it is written with
  the next one that can be); `display::request` hands the run's settings with
  that change to the renderer. What the launcher has saved meanwhile stays in
  the file, for the next start. A Resolution above Upscale to takes that along,
  as in the launcher; a smaller one gives the player's own back.
- **The renderer** (`gpu/vulkan/live_settings.cpp`,
  `Renderer::apply_settings`) takes them on the command processor's thread
  between two frames. Sharpness and shaders in the background are read anew
  each frame. For another size, upscaler, picture shape or frame rate
  `change_picture` hands over the last extra frames, waits for the GPU, stops
  what goes by the size (frame generation, the upscaler), makes the
  screen-sized targets again at the new size with what they show
  (`rescale_targets`; the title may show a picture for minutes without drawing
  it again), and starts the parts as the game's start does. The log says how
  long that took. The traced light starts and stops by itself
  (`light_settings`): low and high from the next picture, on from the next
  match, off from the next picture, its memory given back some frames later.
- **Neural rendering** goes off and on in a run whose device was made with it.
  Off, its instances go (`neural_forget`), as they do for another size; on, the
  next fight frame makes them anew, a halt of about 0.8 s. An instance left
  standing for eight seconds and run again kept the GPU busy for ten seconds a
  frame in two of 22 tries; why is not known, and a new one has never done it.
- **The device** is made with what the settings can need, whatever they are at
  the start: on computers ray queries and FSR's optional features where the
  card has them. A driver that refuses is asked again without FSR's, then
  without the rays, then without both.
- **Added fighters' detail** (`fighter_detail_settings`, title/roster.h; to and
  from improved only with the next start: "Its improved models" under [Added
  fighters](#added-fighters)) and deep snow count for what is loaded next, the fighters on the select screen
  (`select_models`) from the next one on.
- **FSR 4's files on Linux** (`host/get_fsr4.h`). Choosing FSR 4 without them
  starts `<launcher> --get-fsr4`: the launcher's program becomes the
  importer's `get_fsr4.py --progress` (see [FSR 4 on
  Linux](#fsr-4-on-linux)) without a window, at the lowest priority and with
  half of the processors, whether a launcher is open or not. Where the
  launcher is (its AppImage, else its program) it writes to
  `$XDG_CONFIG_HOME/ttt2/launcher-program` at each start. A thread of the game
  reads what the getter says (`@step`, `@progress`) for UPSCALING's line and
  goes by its exit code: 3, the PC lacks what the build needs; 4, a download
  failed; another, the launcher's own Get FSR 4 has the reason. Choosing
  another upscaler ends it (SIGTERM), and so does the end of the game: nobody
  reads its output any more. An AppImage that unpacks itself for want of FUSE
  does so where the open launcher did, so it is told not to clean up
  (`NO_CLEANUP`) while that folder is there. The renderer looks for the files
  once a second while FSR 3 stands in for want of them, whoever gets them, and
  starts FSR 4 when they are there and no fight runs (`Renderer::fsr4_came`:
  the picture halts for 0.15 s).

`TTT2_TEST_SETTINGS=<seconds>:<name>=<value>[,...][;...]` makes such changes
at those times without the menu, saving nothing.

## Jin's transformation

In the title a team of Jin (select id 9) and Devil Jin (27) tags as any
other, and transforms only on up-back and Tag: `Dj_jzTransf` (50 frames,
with a shock wave on 10 to 43) calls the partner through
`Co_Change_Kam`, who takes the place with `Dj_ChgIn_trans` (30 frames).
With game.ini's `tag_transforms = yes` (`title/transformation.{h,cpp}`)
Tag itself transforms, for every team of two of Jin, Devil Jin and Angel
Jin whose movesets both have the two moves, in the normal tag's frames.

A fighter's next move comes out of the current move's cancel rows
(`sub_0414E7E4`: 32 bytes a row, direction, buttons, requirements, extra
data, first and last frame, the frame the current move is left at, the
move and an option; direction 0x8000 ends the list). Where the title
chooses a row to a tag-out (`Co_StChgOut*`) on the Tag button, the port
returns a row of its own to `Dj_jzTransf`, so Tag keeps its place among
the inputs and everything the title checks first (the partner's state,
throws, Tag Assaults) still counts. From a run the row to `Co_runchng`
stays and its exit is replaced: he stops first, as for a tag. The rows
belong to the moveset at +140 of the fighter, which is not always the
one of the current move (+272): when a stun ends the title looks at the
stance's rows in the same frame. A Tag pressed in a stagger is answered
by the attacker's moveset (`sGrd_hara_Chg`), which may lack the
transformation; there the port ends the list early (the own stance, move
0x8001) and gives the stance's list, which the title asks for next, the
row to `Dj_jzTransf`.

The normal tag, measured (its first frame is 1): a hit he reels from by
frame 10 stops it, the partner reels from a hit from 26 (open from 21,
still out of reach), attacks from 31, acts from 46, stands idle from 56.
`Dj_jzTransf` gets that with move properties (+0x50 of a move: 12-byte
{frame, id, value}) in memory of the port's: 0x822A (the port's own,
`continue_move`) leaves out 26 of its frames, all of them while he
doubles over, spread over the first 11 so that he does not jump; 0x80FA
sets where he can be hit (0x842 as one who tags out, in place of the
move's 0x1052, which guards; 0xA000 nowhere). Its shock wave hits nobody
(+0x10, +0x64, +0x68 of the move at 0; the burst seen on the opponent
was that hit's, the lightning on him stays): in the title it holds
whoever stands near for 60 frames and cannot be guarded, which would
give the quick transformation a free combo and keep the opponent from
hitting the partner in the frames a tag leaves open. `Dj_ChgIn_trans`
gets 0x8261 (attacks from) and an earlier end. The movesets are patched
in memory when first needed (the title reads the file again for every
match), so without the option nothing differs from the title's.

A launcher with Tag takes another way out. X has an automatic row with
the requirements 47 (it hit and Tag was pressed) and 481 (the partner can
come in) into a move of its own, XChg (`Dj_shoryu_S`, the EWGF, into
`Dj_shoryu_SChg`); a row of XChg at frame N holds the action 0x8246
(0x8244 or 0x8248 in throws): place << 8 | 22, which calls the partner
into `At_ChgInStdAuto`. He is there on N+1 and free on N+21, measured,
whatever N is (5 for the EWGF, 1 to 112 for others). The port leaves X and
XChg alone and takes over the call itself where the title runs it
(`sub_03AE86A0`: the conditions of its row hold then, and it does not
matter which frames the move shows, some skip a few); the next time the
title asks for XChg's next move it gets the row to `Dj_jzTransf`, which so
starts on N+1. 14 frames of it and 6 of `Dj_ChgIn_trans` follow, all of
those with effects among them, and the other form is free on N+21 too.
Both timings are in one property list: the value
of 0x822A has the frame to go on from after a tag in its low half and the
one after a launcher in its high half.

Where the title has both members in play at once (a Tag Assault, a tag from
the ground, a broken Tag Throw), only one is drawn (`OneBody`, after every
fighters' frame): the one in charge (+7808), from where he is there or the
two pass each other; `sub_069DF470` collapses the bones of the other, as for
Noctis's warp. The lightning of `Dj_jzTransf` (property 0x801D, the
fighter's own effect on a bone) strikes at the change, one frame later: it
strikes where the bones were last. In a Tag Assault (+7820 on the one who
called) the title has the two up to a metre apart, and gives the caller the
charge back while he still rises from the blow that bound the opponent. So the
new form takes the old one's place (the place the move began at, +0 and +8, and
the one he is at, +20 and +28), the caller is kept at the partner's while the
partner is drawn, and is drawn again when he makes a move of his own or the
partner leaves.

The Tag Throw and the Tag Crash need moves the title has not. The port makes
them as a moveset is loaded (`sub_040D1DA4`, which turns its links into
addresses): a copy of the table of moves with eight more behind it, all from
the player's own two movesets' clips, and the words +0x1A0 and +0x1A4 of the
moveset changed to it. A cancel row made there also needs its last half word,
which the title works out in that same function (1 and 0x40: no button asked
for; 0x100: the target is an alias), or the row never fires. The partner comes
in by two more rows of `Co_Change_Kam`, for kinds of call (requirement 480)
the title does not use. The victim's side of the throw (`Co_2pt_GrpM_y`) is
the title's: caught on 1, open to the escape until 15, thrown on 70 with its
damage. The thrower's is `Jz_Dj_Mix1chg`'s punch, the change on 33, the other
form's blow, and a partner's run in, to be free on 127 as the title's partner
is. The blow is `Jz_Dj_Mix5` for Jin and the straight punch `Dj_gyakurp` for
the winged forms: their blow in the string (`Jz_Dj_Mix2`) goes upwards, while
the victim flies back. Angel Jin's importer brings the first punch's clip. The
thrower lets go of the victim at the punch, where the title's notes that a
throw is under way (a side's combo, +96 and +144, from `sub_04E184D0`) would
go and the damage would end the combo it makes; they are kept until it lands
(Practice gives the health back where a combo ends). In the
crash the partner is called to the caller's own place: Jin dives as any
partner does (`Co_ChgInHelpNew`), a winged form rises in `Dj_UDown_OKI`'s clip
with that dive's hit and frames (the clip goes 1 m back, so the hit reaches
nobody who stands off; his attacks out of the air do). These moves run their
clips faster by leaving frames out (0x822A).

The scenes round a fight are chosen in `??_Direct`. The title has its own rows
there for partner 27 or 9 (`jz_dj_srm` with the partner hidden; `jz_dj_win`,
in which the one turns into the other on frame 149); nothing in it knows
Angel Jin. For his teams the port hides the one not in charge in every such
scene, with or without the option. A win is played in three parts by the two
movesets: the winner's pose (`??_wem_1`, the partner waiting in `??_wes_1`),
the partner's (`??_wes_2`, the winner waiting in `??_wem_2`) and both side by
side (`??_wem_3`, `??_wes_3`), which the title sets 2 m apart. The scene counts
the parts: with the partner's left out it never ends. So the winner is drawn
in the first part and the other form from the second on, with the lightning at
the change, and in the third the other form stands in the middle of the two
places.

## Player name

Offline, the Wii U game calls the player "Player" (in its language:
Joueur, Giocatore, Spieler, Jugador, ...) on the main menu's player panel,
the select and versus screens and under the fight's health bar. That is
the text common 1599 of the language's text bank (in a bank a text's key
follows its record; table 1 numbers the records), which the local player's
name (`sub_021ECCFC`) returns when the player is not online (online it is
the network account's name), through the thunk `sub_020044AC` to the text
getter `sub_04D49F5C`. The title asks for it every frame: the menus' name
objects (`sub_05816540` by the player's id, then `sub_0581677C`) and the
records filled at start-up (`sub_02262AE8`, `sub_058168E8`) copy it with
`strncpy` into 20-byte fields (a 16-bit kind follows at +20), and a mode's
records copy those fields whole (`sub_0380470C`: 62-byte blocks). Other
uses of the text (the tuning data dialog, `sub_025043DC`) are not the
player's name, and the bank's PLAYER 1 and PLAYER 2 are other texts.

`game.ini`, beside display.ini (`runtime/src/host/game_settings.cpp`,
`host::game::file_path()`: display.ini's folder on both systems, read once
when the game starts), may give another: `player_name = <name>`, one
`key = value` per line, `#` starting a comment as in display.ini, the later
of two lines counting and other keys left out with a warning (the
launcher's Settings write the file and keep what they do not know). The
name loses the spaces and tabs at both ends, each character outside
printable ASCII (a UTF-8 sequence, or a byte that is not one) becomes `?`,
and it is cut to 16 characters (`host::game::kMaxNameLength`: with at most
19 bytes a 20-byte field keeps its terminating zero, and every Latin font
of the title has all of printable ASCII, not all of Latin-1); empty, it is
the game's own. `title/player_name.cpp` puts it in guest memory as a text
of a bank (its length in characters, big-endian, in the two bytes before
it) and answers `sub_020044AC` with it when called from `sub_021ECCFC`
(lr `0x021ECDD4`) for text 1599, so every place above shows it and the
records keep it; nothing else changes (a save written meanwhile loads as
before without the file). The game logs
`ttt2: game: player name "<name>" (from <file>)`, `game: player name the
game's own (from <file>)` or `game: defaults (no <file>)`, and a line for
each line of the file it leaves out or changes.

## Language

The European Wii U game has its texts in English, French, German, Italian
and Spanish, and the Russian texts of the PlayStation 3 and Xbox 360
versions; the port adds Polish, its own translation (below). `game.ini`'s
`language` (`host::game::kLanguages`: en, fr, de, it, es, ru, pl; none:
English) chooses the one shown. `main.cpp` reads
game.ini once before the title runs and makes the language the console's
(`cafe.language` of `UCReadSysConfig`, `os/system_config.cpp`: 1 English,
2 French, 3 German, 4 Italian, 5 Spanish, 10 Russian; the console stays a
European one in the United Kingdom) and the port's (`title/language.h`),
and logs `ttt2: the console's language: <name> (cafe.language <n>)`.

The title loads every language's text banks (data003: each part of the
game, online, common, practice, menus, tutorial, has ten banks, their byte
6 the language: 1 Japanese, 2 English, 3 English again, 4 French, 5
Italian, 6 German, 7 Spanish, 8 Korean, 9 Chinese, 10 Russian) and shows
the language at +4 of its system settings object (`sub_0864107C`: 1
Japanese, 2 English, 3 French, 4 Italian, 5 German, 6 Spanish, 7 Russian),
which it sets from `cafe.language` (0 to 5 through a table; 10, Russian,
it takes for English). With game.ini's Russian the port sets +4 to 7 as
the object is made (`presentation.cpp`). The pictures with words (the
select screen's movie and textures, data007 entries 6 to 21) follow the
language too; the copyright lines of the title screen are one picture for
all.

The Russian banks lack the texts only the Wii U has: Practice's bank has
none, and the menus', common and online ones lack their Wii U screens'
(the main menu's SPECIAL GAME MODE row, Tekken Ball, paint ...), which
showed blank. `text::fill_missing_texts` rebuilds each such Russian bank
(served through the archive overlay, its language byte kept) with every
record it has and, for the 1,471 numbers it lacks, English's records with
our own Russian: `title/text_russian.inc`, the port's translation of each
such text by key (`text::russian_texts`; UTF-8, the game's control codes
as `\u` escapes; about 1,030 records, only keys and our Russian, none of
the game's texts). Where ours would say what a record of the player's
Russian banks says (a mode's name, a menu's, a term the game uses
elsewhere: about 40 entries), the entry names that record by key with
our markup around it, `■{common_82}`, `{common_911:upper}` (in capitals),
`{common_375:capital}` (a capital first letter only), and
`text::with_references` puts in the player's text of that record (spaces
at its ends dropped) before the markup check; an entry naming a record the
banks lack stays English, and the port logs `ttt2: Russian text <key> left
in English: it names a record the Russian banks lack`. A record the table
has no entry for gets the Russian text the bank has for the same English
text under another number (SELECT, CONFIRM, ON, OFF, COMMAND LIST ...), if
any; the rest (song titles, a stage's name, texts of icons only) stay
English. A text goes in only with its English record's markup
(`text::markup`: after the button names become icons, the control codes
with their arguments (as the title's table of them at 0x102F619C says:
two for U+FFF2, a colour's two halves, none for U+FFFF, one for the
others), the line breaks, the icons and the symbols ☆【】↑↓, in order); one
that differs (the player's banks decide, and another version of the game
may differ) leaves the record English, and the port logs `ttt2: Russian
text <key> left in English: its markup is not the English text's`. A bank
is its header, three tables and its records: table 1 one entry per record
by number (offsets of its header, English text and key, its number), table
2 the English texts' hashes (and lengths), table 3 the keys', each
pointing at a table 1 entry (4 + 16 per entry from table 1), then the
records (the text's hash, its length in characters, the text, the English
one, the key). A rebuilt record keeps its English record's index entries,
with its own text's hash (`text::text_hash`: for each character c, h =
T(h) ^ c, T a linear map of the 16 bits) and length.

The port's own texts (ULTIMATE SETTINGS, SOLO GHOST BATTLE, the frame data
panels and the position reset's hint, the customization's messages) are a
`language::Text` each, in every language offered (English where one has
none), chosen by `language::in_current`; non-ASCII characters are written
as `\x` escapes (the Russian table above as UTF-8). A text written over one
of the title's fits that text's space in that language's bank (in Russian,
for the texts the Wii U lacks, our translation's).

**Polish**, which no version of the game has, runs as English
(`cafe.language` 1; `kLanguages` marks it `added`, and the log line says
the port's texts go over English's) with our Polish in English's place:
`text::put_polish` rebuilds each English bank (byte 6 = 2; served through
the archive overlay like the Russian ones) with, for each record, our
Polish of its key (`title/text_polish.inc`, `text::polish_texts`: only
keys and our Polish, as for Russian), else our Polish of another record
with the same English text in the player's banks (the first one in the
banks' order that has an entry), else its English. An entry without a
text pins its record to English: it takes no other record's Polish of
the same English text, and gives none (a name or a track title whose
English another record shares, one we translate). The markup check is
the Russian one without the line breaks: our Polish may break its lines
where Polish needs, and the record's table 1 word then says its own count
of lines (bits 4 to 7, at most 15; the title sizes text boxes by it). One
whose markup differs stays English and is logged `ttt2: Polish text <key>
left in English: its markup is not the English text's`. The Polish texts
name buttons in Polish (przycisk A, przycisku A, przyciskiem A, krzyżak,
...), which `text.cpp`'s button names turn into the icons as they do the
English names. The plain font (7C74E49A) drew one of its icons over Ź,
an unused glyph until Polish: its boxes are now `£ ¥ Þ Œ ＼ Ř Ý`, none of
them a letter of any language offered. The port's own texts
(`language::Text`) have a Polish place too (in the English records'
space where they go over the title's, as Polish runs on English's banks).
The fighters' intro and win subtitles (title entry 917395eb, one
container of language banks per line, the English bank at entry 1) are in
Polish too (`title/subtitles.h`, `roster.cpp`'s `prepare_subtitles`, which
serves the file in its place): a line whose container has a Polish bank
of its own at entry 10 (its language byte 11; the importer writes it for
an added fighter) shows it in entry 1's place; the title's own lines show
ours (`title/subtitles_polish.inc`, by entry, `N.k` for the k-th text of
an entry that has several) with the English line's timing; any other line
stays English. A bank's index (table 1) marks the lines said in its own
language, a flag (0x8) in each record's word, and the title does not show
a marked line: English's marks the lines of the fighters who speak
English, so English players get no subtitle there. Nothing is said in
Polish, so the served English bank has the flag cleared on every record
(`subtitles::in_polish`): every line shows, ours or, where there is none,
English's. The log says `ttt2: subtitles in Polish: <n> of the title's
lines (ours), <m> of added fighters (<s> said in English shown too)`. The
movies' lines are files of the same kind, a language container per movie
whose banks hold one timed record per line, all in data003 and read at
start-up: the Fight Lab story's (entry 9dc7a6fa, its two parts), the
fighters' ending movies' (entry b84749b2, a movie per fighter id * 2, the
odd entries and the endings without words empty) and the opening movies'
(entry dc9d9d2f, the Wii U edition's opening and its epilogue). Every
language plays the same story movie, its captions (places, the time skip)
in English in the picture; English's bank leaves those records empty and
the others fill them. With Polish `presentation.cpp` serves each file of
`subtitles::movie_files()` with each record of the English bank in ours
(`title/subtitles_story_polish.inc`, `subtitles_ending_polish.inc`,
`subtitles_opening_polish.inc`; `movie` / `movie.record`; a line may break
in two as the English ones do), captions included, with the English
timing, the English line's closing line breaks (in every language they
lift a line over a title in the picture) and the flag cleared as above
(the endings of the fighters who speak English, the opening's English
line); the log says `ttt2: <file> in Polish: <n> of <m> lines ours (<s>
said in English shown too)` for each (`m`: the records with words in
English or in another of the title's languages).

Four more kinds of text get our Polish. The arcade texts without a key
(data003's first part, #3578 on: its English bank and its second English
bank hold the same texts and its French to Spanish banks none; the title in
English loads them, though none was seen on screen in its arcade mode) take
ours by their English text only, from a keyed record with the same English
text (`put_polish`; the log says `ttt2: Polish: <n> texts without a key in
ours by their English text`). The Tekken Supporters
mode's dialogue is a language container of its own (entry b094f830, read
at start-up, keys `supporters_N`): `text::container_in_polish` runs
`put_polish` over its banks and serves it with the rebuilt English bank at
its end. The customization items' names and the texts saying how an
item's move is done are in the item databases (data053, one binary XML
file per fighter, a child per language under each `<Item>`; an added
fighter's CUSTOMIZE reads the one of the fighter its shop list is of):
`title/item_names.h` rebuilds each with the `<English>` and
`<English_tech>` names in ours (`title/item_names_polish.inc`, by the
64-bit FNV-1a hash of the English text, as the repository holds no game
text; the markup check as above), the string table in its first-use order
(with nothing of ours a file comes out byte for byte as it was); the log
says `ttt2: item names in Polish: <n> names and <m> move texts ours in
<k> databases`. Practice's command lists (data018, one MVLT file per
fighter; an added fighter's from its pack) hold each move's command in
nine languages but show every language the English name: with Polish the
title shows the English command. `title/command_list.h` rewrites the
English command's phrases, the words between its glyphs, line breaks and
input symbols, with ours (`title/command_phrases_polish.inc`, by the 64-bit
FNV-1a hash of the English phrase), glyphs and spaces kept, the new strings
after the old ones (the demos name their inputs by number, so the rest only
moves up). A title line (a list's heading) has an empty English command and
its text in the names: its English name with its phrases in ours (its frame
squares split them too) becomes its command, shown under the English name
as French shows its own; the log says `ttt2: command lists in Polish: <n>
phrases ours in <c> commands and <t> title lines of <k> lists`. Where ours
names a move, a stance or an item as the English text does, these two
tables hold no name but a reference to the English text, `{A+N}` (its
bytes from A, N of them): `text::with_english` fills it from the player's
English, the text the hash was of, and a reference that does not fit keeps
the English text (counted in the logs). A Tekken 8
fighter's list keeps Tekken 8's own Polish in its Chinese place, which the
title never shows (its character.ini says `command_languages = ja en fr it
de es ru ko pl`): `roster.cpp` serves the pack's list with that text in
place of the English command and ours only where Tekken 8 has none; a Tekken 7 fighter's (Tekken 7 has
no Polish) takes ours as the stock lists do (`ttt2: <code>'s command list
in Polish: ...`). `TTT2_TRACE_TEXTS=1` logs each text the title asks for
(`sub_04D49F5C`: the part's number and the text's, and where from) the
first time, to find which texts a screen shows.

Some words are pictures in each language's lettering: the mode banners of
the select screen (data007 layout 3dbb1771, set 23caec22) and of the
players' entry screen (794ffcd9, fb833313), the fight's cards of a prize
and of ranks (7c26a748, 7c8ef99a), the fight's labels of a promotion's
chance and a demotion's risk (data003 set 7c476bde, one texture per
language in one file: the title picks the English), and the plates of
Tekken Ball's courses and Mushroom Battle's stages (data055 891f12cc /
96ae8716, cbdd64fd / c732455a). With Polish, `title/polish_pictures.h`
draws them again with our Polish of the records they show, in the English
pictures' own lettering (`title/lettering.h`), on a thread while the title
starts: chrome letters are cut from the English pictures themselves (each
face eroded until the faces part into as many letters as its English text
has; W from two V, Ż from the German pictures' Z and Ü dot), the new word
set on their baseline, condensed to fit (then smaller), aligned as the
English letters were, with the black edge and shadow drawn again by
distance as measured on the picture replaced; the fire-coloured card takes
those shapes in its colours by row and depth. The cards and labels in an
upright sans are cut from their pictures in every language and from the
rank plates (dark letters on wood, used only for letters no bright picture
has: k, y): each picture read by its text (faces eroded, or letters that
touch parted at their thinnest neck), its lines' baselines, small letters'
and capitals' heights, stroke weight, letter and word spacing and dark
edge measured; the new lines are set at four times the size in the
replaced picture's measures (letters scaled per kind, their stems
thickened or thinned to its weight; u, p, l, d, v, w, y, s and z made from
others), then painted with its face colours by row and depth inside the
faces, its edge colour by row and its glow by distance. The textures
replaced are listed by their English contents (size, format and the MD5 of
level 0: `polish_pictures::replaced()`), so their replacements are
registered (`gpu::add_texture_replacement`) before any file is read; the
drawing reads the files and starts on a thread of its own once the
presentation is prepared (about 10 ms at start-up, the drawing about 0.7
s beside it), draws only on a texture that is as listed, and a texture
that loads before it is done waits for it. Nothing of the game's is in the
repository, and other languages are untouched. The log says `ttt2: Polish
pictures: <n> of <m> drawn in <t> ms`, and why a picture stays English
(`TTT2_TRACE_PRESENTATION` lists how each was fitted).

Japanese (`cafe.language` 0) is not offered: the title's Japanese menus
draw, but the port's own texts have no Japanese (the frame data panels'
atlas has no faces for it), and its texts name the Wii U's buttons
("Aボタン", "十字ボタン") with no rewrite to the icons.

## Paint without a GamePad

CUSTOMIZE > PAINT draws on a fighter's clothes where the Wii U GamePad's
stylus touches its screen; the pad's buttons only pick tools, and nothing
else draws. The title's input library (`sub_08DCE6F4`, its touch pad
`NU::InputTouchPadDrc`) reads `VPADRead(0, …, 16)` and puts each sample's
`VPADGetTPCalibratedPoint` (the picture as 1280 x 720, y down) into its
queue; the paint screen (`tk::CustomizeRealtimePaint`, the `DRC_paint_mc`
layouts) draws a stroke along the touched points that fall on the model.
The port reported a GamePad (VPADRead succeeds, `GX2GetSystemDRCMode` 1)
whose touch screen was never touched, so the mode opened and drew nothing.
In this mode the title draws the same picture on both screens (the
captures' TV and GamePad images are identical, tool rows, pickers, the
thumbnail shot and its questions included), so the window shows all there
is to see and touch.

The port gives it a touch screen from what a computer has
(`title/paint.cpp`, `host/window.cpp`, `host/touch_screen.h`):

- **The mouse**: its left button held over the window's picture touches
  the picture's point under it (the window's points times the display's
  pixel density, through the same letterbox as the present path, nothing
  on the black bars). A touch screen's taps (a Steam Deck's) arrive as such
  clicks.
- **A gamepad**: the right stick moves a cursor drawn over the picture (the
  overlay's pointer layer, a ring that fills while it touches) and ZR
  touches. Full deflection crosses the picture's height in 1.25 s, the
  speed growing with the square of the deflection for fine strokes. The
  cursor shows from the stick's first move (at once when a drawing tool is
  chosen and a gamepad was used last) until the mouse moves.

Only while the paint screen is open: the customize manager
(`**0x107A71EC`) holds the paint object at +0x6A7D8 (behind
`getRealtimePaintStatus`, `begin/endRealtimePaint`: `sub_0250373C`,
`sub_02503A78`, `sub_02503AB8`), whose word at +60 is the mode's state (1
in CUSTOMIZE's menus, 4 the first question, 5 the paint screen, 8 a moment
as the paint position is taken, 7 the thumbnail shot and its questions)
and at +68 the tool row (0 pen, 1 eraser, 2 history, 3 PAINT POSITION).
In states 5 and 8 the mouse touches; the stick's cursor also needs a tool
other than PAINT POSITION, where a touch draws nothing and the right stick
turns the camera, so the title keeps the stick there. With a drawing tool,
gamepads' right sticks and ZR reach the title no more, nor does the
keyboard's ZR (it has no stick to move the cursor, so it touches nothing).
The cursor is drawn where the touch just given to the title is (after the
update that moves it, not one update behind). Elsewhere the mouse does nothing and the stick and ZR are the
title's. Nothing is set: these inputs work only where the title would
otherwise wait for a GamePad, so the launchers have no setting for them.
`TTT2_TRACE_PAINT=1` logs the state and tool as they change.

The strokes are drawn on the GPU into 256 x 256 RGBA8 targets (256 KiB),
which the title reads with the CPU to keep them on the model and save
them. Larger than the renderer copies back by itself (64 KiB), they never
reached guest memory, so the strokes vanished as the paint screen closed
(the thumbnail shot, the menus and fights showed none). While the paint
object's state is above 1 (from PAINT's first question to the thumbnail
shot), `title/paint.cpp` asks the renderer to copy back colour targets at
the title's size of up to 256 KiB too (`gpu::set_cpu_read_targets`);
elsewhere nothing changes. The painted slot then saves with the rest of
the customization (`08_NNN_0.BIN`) and shows in fights.

## Solo Ghost Battle

The Offline menu has SOLO GHOST BATTLE below GHOST BATTLE: Ghost Battle
(mode kind 12) fought one on one (`title/solo_ghost.cpp`,
`title/menudata.cpp`).

**The row.** The title's menus are MenuToolKit files read once at start-up
(entry `4615C394`, the update's copy in data100 winning over data000's):
BX01, a binary XML (a header with the offsets of the tag and attribute
name tables at its end; per element a tag, a text, attributes {name's
number, text} and children), whose event handlers are children holding
compiled Xtal scripts. The Offline menu is frame FrameMode002-01 with menu
MenuMode002-01: eight rows MenuItemMode002-01..08 (ARCADE BATTLE, GHOST
BATTLE, ... PAIR PLAY), each with an OnEnter script that asks the mode
manager for a mode, and per row a description StaticMode002-0N and an empty
value StaticValueMode002-0N, which the menu's scripts find by the cursor's
place ("StaticMode002-0" + place + 1), as they find the rows' icons in two
arrays its OnLoad script fills (an append each: `02 02 00 VV` loads the
icon's number, `43 01 02` appends it). At start-up the port writes the file
again with a ninth row, MenuItemMode002-09, at place 2: a copy of GHOST
BATTLE's (the same OnEnter script) with its own label (the `text`
attribute, without GHOST BATTLE's `textid`; in the language shown, from
the game's GHOST BATTLE and SOLO, as its description and the fight
corner's mode name are), an append more after GHOST
BATTLE's in both icon arrays (the script's code size, at +8, and the word
holding the code's size less one, 66 bytes after the code, grow by 14), and
a description and a value at place 2 (the later ones renamed a number on),
the description with its own text. A file not as expected is left as it is.

**The session.** The rows' scripts call `ModeManager::Impl::requestChangeMode`
(`sub_0738E098`: r4 the mode, r5 its argument; the Offline entry is 17,
whose flags GHOST BATTLE's row gives as 9, bit 8 making Ghost Battle,
`sub_028A28D4`, in `sub_02E50960`; the main menu is 16). The menus stay
made, with their cursors (a container's children at +160/+164, the cursor
at +172; entities by name through `sub_04545920` from
`*(*0x1084FEBC + 744) + 4`), so a request for the Offline entry with flags 9
is a Solo Ghost Battle when the Offline menu's focused row is the new one;
the pause menu's CHARACTER SELECT asks for the Offline entry with the same
flags, the row still focused. Every request for the Offline entry or the
main menu sets the port's flag anew; hooks act while it is set and the mode
manager's kind is 12.

**The player.** The select screen's Tag/Solo popup (states 1 and 2 of the
select's cursor, `sub_033E3DC8`) asks whether the mode is Mushroom Battle
(`sub_02C23554`, from `0x033E3EA0` or `0x033E3EC4`); if so it gives the
cursor SOLO (`sub_033E1010(cursor, 2)`: its style at +0x821C) and is done
in the frame it opens, before the popup draws (only in states 2 and 32,
`sub_0298E654`), and each pick is then committed twice, the game's solo
team (`sub_033E265C`). The select's help bar asks the same
(`0x033E5E44`) before offering PRESET TAG. In Solo Ghost Battle the port
answers yes at those three calls.

**The ghosts.** A ghost is a band file's record of two GOST blocks, its
fighter's and its partner's (fighter +20, rank +24, the player's name
+0x1118, the recorded inputs). Before the fight `sub_06EEF064` copies them
into the CPU side's member blocks (`sub_04DCAD34`, `sub_04DCAE7C`), puts
the first member's fighter in the partner's place when the partner's
fighter is not available (`sub_06EE94D0`, called at `0x06EEFA98`), and
writes the side's second record (mm+428[side + 2]) from the partner's
member copy, over the stage set-up's solo pair. The ghost cards
(`sub_028A2B8C`) show the ghost's fighter alone under the same rule
(`sub_06EE94D0` through the thunk `0x028AA478`, return address
`0x028A2BE0`). In Solo Ghost Battle `sub_06EE94D0` answers "not available"
at both places (the strong ghosts' draw, `sub_028A2DA8`, asks too and keeps
its answer), and the partner's block is a copy of the first member's
(`sub_04DCAE7C` runs `sub_04DCAD34`), so the second member's rank, which
the side's rank uses, is the ghost's own. Name, record, rank and recorded
play are the ghost's; records, ranks and rewards are Ghost Battle's.

**The name.** The title's texts come from `sub_04D49F5C` (r4 the bank's
number << 24 | the text's), looked up every frame. The fight's corner asks
for common 144, GHOST BATTLE (`sub_033DB714` at `0x033DBFE0`,
`sub_033DAEAC` at `0x033DAF6C`); in Solo Ghost Battle it gets SOLO GHOST
BATTLE (in the bank's form: its length in characters before it). The
select screen's GHOST BATTLE title is a picture and stays.
`TTT2_TRACE_SOLO_GHOST=1` logs the session's start and end.

## Added fighters

`runtime/src/title/roster.*` adds fighters from character packs (folders in
`$TTT2_CHARACTERS`, else `$XDG_DATA_HOME/ttt2/characters`, else
`~/.local/share/ttt2/characters`), made on the
player's machine from their own games by `tools/characters/`. This repository
holds no part of any fighter.

**Where it fits.** A fighter is a select id (0-58; the 63-entry code table
at `0x107C57F4` adds 59-62, the practice dummy, an empty dummy and the
Fight Lab's two mobs; 63 means "random" or "none") with a three-letter code,
character records (`0x107B4220`, 139 x 84 bytes: id, costume slot, place in
the UI order, motion row; 139 means "none") and a motion row (`0x105A51C4`,
68 x the keys of its motion pack, moveset and movelist). Added fighter k
(its pack's `slot`; a pack naming none takes the first free one) takes ids
the title does not have: select id 64 + k, records 140 + 2k and 141 + 2k
(held by the port, not in the title's table), a motion row (the rows no
fighter names, 58, 64, 61, 62 and 65, then rows from 69 on, whose keys the
port puts in the spare row 63 while `sub_075DA0C8` reads them) and a select
grid cell 62 + k. The title's per-fighter tables have 63 rows, so the
functions that would read past them for an added fighter, or turn its id
into 62 or "none", are overridden: the record accessors (`sub_033D502C`
and the functions around it), the code table's reader in the character
loader (`sub_044BE1EC`, run with a stand-in: Paul's code slot holds the
added fighter's code meanwhile, and the player gets the real id after), the
readers of tables indexed by id (given the donor's id, or the donor's row
lent the added fighter's entries while they run), and the match set-up's
id bytes (side struct +640, a member every 4288 bytes), which twelve setters
cap at 62 (the port writes the picks back after them and before the VS
screen reads them through `sub_06EEAEE4`). At start-up, after the title
registers its own fighters (`sub_065C3128`), the port registers each added
fighter's code with the title's key registry (`*0x107A3FB4`: per code, the
keys of its body files and part packs by type) and chara master
(`*0x107A71E8`), the way the title registers its own.

**Its play record.** The player's rank, wins and losses with each fighter
are a row of the player's profile: 63 rows of 76 bytes by select id (profile
+9216), saved with it; the profile's other saved fields (the player's totals
among them) follow the table. A profile is also a side of the match set-up:
picking a team copies each member's row into the member's block
(`sub_04FA571C`, the id capped at 62), a fight counts in the block, and
`sub_04FA5928` writes the block back to the row of the member's id byte. For
an added fighter that was a row past the table. The port keeps an added
fighter's row itself, in a file of its own, `<save folder>/records/<code>.bin`
(76 bytes, the title's layout; `title/record_store.h`), named by the pack's
code because select ids move when packs are added or removed: the member's
block is filled from it at the pick, taken back into it after a fight (the
title's own write-back runs on ZAKO B's row, which is then put back as it
was), and the menus are answered from it: the natives
`ProfileGetCharacterRank`/`Wins`/`Loses` (`sub_085B1D30` and the two after
it) and the select screen's plates (`sub_06F48E08`, which finds the fighter
from its UI position, Paul's for an added fighter: at its two questions the
answer is a row nobody is shown with, ZAKO B's or ZAKO A's, holding the
added fighter's row until the plates are done). The title's save is not
changed: it loads in a build without this and the other way round.

**Its cell.** The select grid (`0x107B7668`, 32-byte cells: fighter, the
cells the cursor moves to, column and row) has 62 cells; it grows over the
following, unused grid of the PlayStation 3's smaller roster. The added
cells sit at the free ends of the top row (columns 0-2 and 19-22), then in
new columns beyond the rows' ends (-1 and 23, then -2 and 24), then in
a new top row (row -1, from the '?' column outwards; `kRowCells`), which
the grid has only while a fighter's place is past those 19 cells: the
cursor's place on the screen is computed from the column and row
(`sub_06F4D7B8`: 48 pixels a column, 65 a row, both signed; nothing else
reads them), and the importer puts each cell's picture in the grid's
layouts at its column and row: a copy of a row-1 panel, whose card sits
6 units above its place where a top-row panel's sits on it (so a cell in
the top row is placed that much lower), drawn after the panels of its
row and the rows above (each row's panels cover the bottom of the row
above them). For the new row the importer moves the
title's three rows (and the band under them) down a row into the space
under the grid, stretches the '?' panel over four rows and drops the
"CHOOSE YOUR CHARACTER" banner (`art.four_rows`; the new row's empty cells
show the background); `shared/grid.ini` (`grid = rows`) tells the port,
which then moves the '?' cell up, the cursor's row 1 down 65
(`0x10531388`) and the button guide (one object every menu shares, placed
by `sub_04DC6A48`) down 40 while the grid is on screen (the fights' select,
and the menus' grids that are scripts, known by the menus' current frame:
`script_grid_shown`). Every row is a
ring left and right and every column a ring up and down, in column and
row order, as the title's own cells are
(rebuilt from the cells' columns and rows, this reproduces the title's
links exactly). A slot with no fighter has a random cell nothing moves to;
with the new row the title's top row has lost its '?' (the title knows its
three '?' cells by their index, so there is none to add): the cell after
the last added one stands in its place, joined like any other, and a
cursor that moves onto it rests on the '?' above instead, remembering that
it is at the lower place, from where it moves on along the title's top row
(`select_grid.h`, `sub_033E4704`; on a '?' the cursor is one frame over
the whole column);
the grilles over the top row's ends are hidden where a cell sits.

**Its files.** The pack's files reach the title as entries added to data100
(`vfs::set_archive_entries`) under keys of its own code (the CRCs of
`<code>.xml` and so on, and of `<code>/parts/<kind>` for its part packs);
whatever the pack leaves out is copied from the donor, a TTT2 fighter the
pack names. A pack: `character.ini` (format, code, donor, sex, slot, chr_tones),
`<code>.xml/.nud/.nut/.bon` (item database, model, textures, skeleton),
`<code>.moveset/.motion`, optionally `<code>.mop/.havok.xml/.mvl`, its sound
banks, costume parts in `parts/<kind>/<index>` (the kinds are the title's own
file types: model, texture, bone, mop for springs, anim for the animation of a
held thing), its shop list `shop.bxml` and its own pictures in
`art/`. The title's entries that several added fighters change (layouts, the
big portraits' container, the HUD's pictures, the colour palettes and grid,
the select screen's name calls, the subtitle file) are made by the importer
for all installed packs together, each fighter at its number, in the folder
`shared/keys/` (`<key>.bin` a changed copy, `<key>.add` textures appended to a
container; a copy of a sound bank stays raw, in the original's archive). The
port loads only packs whose `format` is its own (`kPackFormat`, the importer's
`pack.PACK_FORMAT`) and never a pack's own `keys/`: the earliest packs carried
title entries made for them alone there, whose texture pages, joined before
`shared/`'s, moved every added fighter's pictures one place. A pack without a
`format` line is format 1, or 0 when it has such a `keys/` folder; both sides
read numbers (`format`, `slot`) as ASCII digits only, else as none. An older
or a newer pack is skipped with a warning and keeps its number for its
re-import, `shared/` is made for current packs only, and `launcher.py status`
reports such a fighter as `outdated` (or `newer`, which the importer does not
replace). A current pack's `revision` (none: 0; the port ignores it) below
`pack.revision` (`pack.REVISION` for changes every fighter gets, plus a
definition's `REVISION` for its own) is loaded but misses what importing the
fighter now gives: `launcher.py status` reports it as `update`. Numbers go to packs as the port gives them (`pack.placed`): a pack
without a code of three lower-case letters or a donor has none, named slots
count below 128, and of two packs of one code the first by number is
loaded. Each frame the
game skins the vertices of the models on screen (both fighters, some stages'
animals) into one of four stream-out buffers (80 bytes a vertex: position,
normal, tangents and a per-vertex state its skinning shader carries from
frame to frame), and in a match's first frame those of all four fighters,
which is the only time a tag partner's state is set up; a partner that does
not fit there draws black from its tag-in on. The buffers are sized for the
title's fighters (20,000-34,000 vertices, 7 MiB each), so the port makes them
four times as large (`sub_08977AE8`'s configuration; five times with Improved
fighters, below), which also holds what a player puts on all four, up to
25,000 vertices each (a polygon that gets no room is drawn all the same, from
what lies in the buffer, as triangles over half the screen; the log says so,
`sub_089780D8`). The importer keeps an added fighter
under 42,000 vertices (leaving out added 2P colour layers if it must;
Noctis, whose model holds all his summoned weapons and his trousers, is
decimated from 89,000 to about 49,000: every vertex is skinned and drawn
every frame, shown or not, and at full size he took three times another
added fighter's GPU time). The stage, the models, their textures and those
buffers (112 MiB of it) share one heap of the title's,
`nuGraphicsAllocator/Mem2`, 384 MiB (584 with added fighters, below), and what
does not fit there is silently not drawn. The importer sizes a cloth's textures by its surface (0.8 texels
a mm like the title's own, `convert/sizes.py`; one that shows half or less of
a picture it shares with others gets that part alone) and halves those with the
most bytes for their surface until a fight loads 9 MiB a fighter at most, a
texture both halves of a costume draw counted twice (`convert/model.py`
`TEXTURE_BUDGET`): in 384 MiB the fullest stage (Dusk after the Rain) had
10 MiB left with four such fighters at the end of its loading, and Germany
lost its houses with 20 MiB a fighter; in 544 at least 144 MiB stayed free. The
effect files and effect models a match copies in (the common ones, the
stage's and each fighter's) share the resource manager's 20 MiB pool
(`sub_08A7ED8C`'s size) with textures that are loading and much else, and
the effect library registers them in pools made for the title's fighters
(200 effect files, 200 models, 500 textures; past a pool's end registering
fails silently, and the stage registers last). A match loads four fighters'
effects (a solo fighter's partner slot loads it again), so with added
fighters both get room for four loads of the heaviest installed pack's
`alo/` folder, counted at start-up (`title/effect_room.h`; at least twice
the pool and three times the pools, the fixed sizes before): two of Clive
(193 effect files, 162 models and 10 MB of copies a load) stopped the game
at the fixed pool and, given more pool, left the stage out. And the CPU's play (`sub_039A6214`) reads a table of 67
fighters by the player's motion row with no bound, past which added fighters
from place 5 on lie: the attract demo crashed on Lidia, so it gets the
donor's row meanwhile. Mushroom Battle's and Tekken Ball's fixed hit
reactions (a mushroom's stagger, the ball's hits) come from seven static
tables of 66 by motion row (`sub_02A83CDC` .. `sub_02A8418C`), asked with
the hit fighter's opponent's row and no bound: past them the reaction's
pushbacks were null and the fight crashed (`sub_0414EDCC`), so the getters
are asked the donor's row for an added fighter's (its moveset keeps the
donor's reaction moves at the donor's numbers).

**Their graphics memory** (`title/graphics_room.*`). Every texture and
vertex buffer of the title, and the buffers its fighters are skinned into,
lie in one heap of 384 MiB ("nuGraphicsAllocator/Mem2"), which the graphics
library's start (`sub_087F1D74`) asks of the default heap. What finds no
room there is left out without a word from the title; the log says it
(`sub_089ED224` giving 0 for this heap), and when MEM2 itself is full. A match loads four fighters, a solo
match its two twice, so Clive alone against Clive alone (four bodies and
four times his effects' textures) stood on Dusk after the Rain with only its
lanterns, in Barcelona without a floor, and on the Riverside Promenade
without player 2. With added fighters the heap is therefore made 584 MiB
large: between the request and the heap's making (`sub_08982284`, r4: +8 the
block, +12 its size) the block is given back and the larger one taken. The
room comes out of MEM2 itself. The default heap has 1013 of its 1024 MiB;
before the graphics heap the title takes 101 (60 of them the resource pool
with its effect room), after it 238 at its fullest, a match of the four
heaviest while it loads, so 290 MiB were never asked for. Nothing else has
to know: the GPU imports all of MEM2, addresses stay below 0x50000000, a
phone's memory for it is one block already, and all of it is resident in
either case. Four fighters with more on than CUSTOMIZE allows (about 500 swinging
bones each, 302,000 vertices in a match's first frame) leave 115 MiB of it
and 72 of MEM2, four Improved ones (349,000 vertices) 25 and 59. 320 MiB stay for the rest of the title; where the effects' room
has taken more of MEM2 the heap grows by less, and the log says so when that
is too little. Without added fighters the title's request stays as it was.

**Its detail** (`title/fighter_detail.*`; display.ini `fighter_detail`, the
launcher's Settings > Display > Added fighters' detail; reduced is Android's
default, which each of its Graphics presets sets). What an added fighter
costs is its vertices: measured in a Practice fight, Kazumi and Master Raven
skin 73,000 a frame (5.8 MB of stream-out), Clive and Miary Zo 108,000,
Asuka and Law 21,000; the shadow, 256 x 256, scene and velocity passes then
read every one again (and on a PC the command processor copies them back to
guest memory: 40 % more of its time); their draws, textures and the logic
thread's share stay near a stock pair's. An added fighter's outfit, face and
hair are 2-4 times a stock fighter's visible model, and its summoned
weapons and creatures are skinned while out of sight (collapsed, or Kazumi's
tiger below the floor; the title has no test that would skip them: its
skinning loop takes every polygon of a model's groups). With
`reduced` the drawn model files of each body (`<code>.nud` without the
donor's bare-body cuts `*_O_OBJ`, which a default costume never draws, and
the default costume's parts `parts/model/900.nud` and `901.nud`; an outfit's
`<code>.nud`) are served with the vertices that can go without changing their
shape: brought towards a stock fighter's 13,000 drawn (2P colour layers
included; stock fighters measured 7,900-15,400 in Practice mirror matches,
Asuka 12,000), counted without the meshes out only while summoned (skinned to
a summon's bones alone, from character.ini's `weapons` and `rest_summons`) or
parked below the floor (Kazumi's tiger), which give up twice the body's
share, but no further than a bound of 1 mm both ways: no point removed lies
more than 1 mm from the triangles that stand for it, and no triangle that
changes more than 1 mm from its own polygon's first surface (decimate.c's
surface rule, measured at points spread over the triangle against a grid of
the first triangles; a corner whose removal changes no triangle, half of a
card of two, is measured against what is left of its polygon there). It
holds in two bent test poses as well, in which every bone turns: the
skeleton's joints by their own angles and every other bone (the links of a
cloth or hair chain, the fingers, the face's, the twist helpers) by 45
degrees about its joint. At rest a chain lies flat and straight, where its
rows could go within any bound, and the reduced chain then could not bend
with the full one (Master Raven's back ribbons lost half their rows: in a
fight their edges cut across and their backs showed through). Nor may the
texture slide along the surface by more than 1 mm (each removed point's UV
against the UV the new triangles give at its nearest point on them, in mm by
the texture's density round it): an alpha-tested hair card's strands are its
texture, and with the card's shape within 1 mm they slid 5 mm and more
(Clive's fringe over his eye in the intro's close-up). 1 mm is below
a pixel at the closest the game shows a fighter (an intro's face at 1440p:
about 0.3 mm a pixel); at 2 mm cards and thin cloth began to change their
outline. The bound stops every added fighter before the budget. They
are decimated together (the seams between head, upper and lower body stay
closed) by the importer's own `convert/decimate.c` (compiled into the
runtime) after decimate.py's generic preparation in C++ (points, a polygon's
wedges, cards, the TTT2 skeleton's bent elbows, knees, shoulders, hips,
wrists, ankles, waist and neck for the folds). Each part gives up a share of
the body's: the face 0.7 but never below 3,000 vertices or half its own (a
stock face has about 2,400, so a Tekken 7 face stays whole), the hair 0.85,
a beard 0.7, the fingers 0.5 (wedges whose most weight is on a finger
joint), the eyelids and eyes nothing (any weight on a lid or eye joint: the
blink and the look stay). No rule is relaxed to reach the budget. (The
second version did: the folds' step twice as wide, twice, then the
features' corners free with flips up to 90 degrees and the corners' normals
test off, and no error limit at all. Tekken 8 models, which the importer
has already decimated, have locked or feature points at most of their
points, so what could still go was their smooth skin and their cloth: skin
40-58 mm off, legs as prisms, a torso as a flat box, open cloth shrunk along
its outlines into holes and long triangles turned into spikes, the
"skeletons" a player saw on a phone.) A collapse keeps a vertex whole, so
every vertex written is one of the file's own. A 2P colour layer (a polygon
1 mm over another's surface, its own UVs) is a wedge of its own on the
triangles it covers, so its border stays a seam, and is rebuilt over them.
Bodies within the budget are left alone (Gon). The 24 imported fighters
keep 75-98 % of their vertices drawn at rest, 93 % of all of them (the
Tekken 8 fighters 90-98 %: Clive 41,900 -> 39,500, Miary Zo 48,200 ->
47,100, Azazel 55,900 -> 54,900; the others 75-98 %: Kazumi 24,800 ->
22,900; all 24 862,000 -> 801,000 with their summons, where the second
version's relaxed rules came to 433,000), the summons held to the same 1 mm
(Noctis's weapons, a hard edge at every point, stay whole). The index needs
every entry's size when it is made, so such an entry keeps the file's size,
the lighter model padded with zeros
(the title reads a model by its header's offsets); a thread of low priority
makes every body's at start, or when the player first chooses Reduced in the
game's Options (0.3-4 s a fighter on a PC), the title's first
read of one it has not reached yet makes it there, and both keep it in
`$XDG_CACHE_HOME/ttt2/fighters` (a folder per body named by its files'
names, sizes and times). Clive's `unblurred` meshes are looked for in
both of his models, as the game's Options can change the detail between two
fights (`fighter_detail_settings`). Only how many vertices draw a mesh changes: bones,
animations, moves, hit lines and hurt spheres are the skeleton's and the
moveset's. `ttt2 --reduce-fighters PACKS [OUT]` reduces every pack and says
how it went.

**Its improved models** (`title/improved_models.*`; `fighter_detail =
improved`). A pack may hold a second, sharper set of its bodies' files in
`improved/`, with the same names below it: `improved/<code>.nud`, `.nut` and
what else of the body differs, `improved/parts/model/900.nud` with
`improved/parts/texture/900.nut` (and 901), and each outfit's
`improved/<outfit>.nud` and `.nut` with its own halves (904 and 905 for the
first, 908 and 909 ..). With improved the
archives' index gets those files' sizes and their reads those files; what
`improved/` lacks comes from the plain ones. A model finds its textures by
their ids, so the two sets are never mixed: a body is taken from `improved/`
only when every `.nud` and `.nut` the pack has of it is there too, and one
with only some of them is left plain with a line in the log. A file that would
be the plain one again is empty there: it counts as there, and the plain one
is taken (5 MB of model for each body of a Tekken 7 fighter). The parts of the
wardrobe (hats, glasses) are the title's own items and have no improved ones.
The index is made once, at the start, with every entry's size, so improved is
fixed for a run (`fighter_detail::improved`): a change to or from it waits
for the next start, which the game's GRAPHICS says in the row's line, while
reduced and standard change with the next fight. A pack without `improved/`
is drawn as with standard; the importer's `launcher.py status` says so
(`improved`), and the launcher counts the ones an Update or a new export
would give them.

Two things of the title limit what `improved/` may hold. A colour picture (a
material's first texture) is at most 1024 texels on a side: before a fighter
is drawn the title colours each of them on one canvas of 1024x1024
(`sub_06A5EC24`: the picture drawn onto it width/1024 by height/1024
canvases large, then every level packed again from it into the texture's own
memory), so of a larger one only the first 1024x1024 texels are left, four
times over. The normal, shine and mask pictures are not drawn on it and may
be larger. And the colours of player 2's cloth (`colours.json`) are one set
for the fighter, in the palettes all packs share, so the improved pictures
have to be made with the plain ones' colours: fitted anew at another size,
two of a fighter's groups can change places, and a golden strap turns olive.

The importer makes both sets from one reading of the fighter's game
(`convert/model.py` `convert`, `improved.py`), and the plain one is byte for
byte what it was. While a body's materials are made, each cloth's texture is
noted down with the size it may have in an Improved fighter and what makes it
at that size (`TextureBank.finer_at`): 1.6 texels a millimetre of the surface
it is drawn on, twice the plain ones' (`sizes.FINER_TEXELS`), never more than
its own game's, colour, player 2's mask and shine at most 1024 a side and the
relief at most 2048. What of them fits in the 24 MiB a fight may load of a
fighter (one of them for the bare skin the wardrobe adds) is decided as for the
plain set (`fit`), and only then are they made, at the size they end with; faces,
hair, eyes and skin stay as they are, and a texture that comes out as the
plain one is not packed twice. A Tekken 7 fighter's model already has every
vertex of its game's and stays. A Tekken 8 fighter's, and Noctis's, has given
vertices up to its budget (`decimate.py`), so it is reduced once more from the
model as it was loaded, to 80,000 vertices, with the plain model's layers of
player 2's colours. It is drawn by the plain model's skeleton and springs.
The chains a cloth swings on are found on the vertices it has, so on more of
them they come to lie elsewhere (a joint of Reina's jacket 77 mm away): the
improved cloth takes its skin weights from the plain model's surface under it
instead (`cloth_like.py`) and swings as that does. With another number of
chains than the plain model, or a layer too many for its vertices, only the
textures are improved. The wardrobe takes the costume
out of both bodies alike, each piece of the improved one into the half the
plain one's nearest cloth went to (`wardrobe.pieces_like`; by its own count of
vertices Reina's jacket changed from the upper half to the lower). An outfit's
improved textures are at most 16 MiB, because a pack of more than 500 MB does
not go into a `.fighters` file (the fullest, Kunimitsu with her nine outfits,
has 415).

They cost an import a quarter to two thirds more time (Kazumi 84 to 127 seconds of
one processor, Reina 182 to 226, Noctis 79 to 131; Kazumi with her nine outfits
587 to 831) and hardly any memory, and a pack about half as much disk again: 27 MB
beside 53 on average, 190 beside 186 for Kazumi with all her outfits.

**What Improved fighters take of the graphics memory.** They have up to 24 MiB
of textures and 80,000 vertices each, where Standard's have 9 MiB: with the
title's own 384 MiB the Historic Town Square stood without its houses. The
heap every added fighter's run has (`title/graphics_room.*`, above) holds
them: of 544 MiB 68 were left at the least (Clive alone against Clive alone in
Barcelona), 74 with the four heaviest on every one of the 34 stages, ray
traced or not, the same after twelve matches of one session; of today's 584
12 more, the larger skinning buffers taken off. Of MEM2 the rest
of the title then needs 281 MiB (a texture file is there twice while it
loads, as it is packed and unpacked). Only the buffers the fighters are
skinned into are larger for them than for Standard's, from the same choice
(`fighter_detail::improved`, which reads display.ini when the added fighters
are set up, before the title's first instruction). The graphics card holds
55 to 125 MiB more for them than for Standard's in the same fight.

**Its voice.** A fighter has sound banks (raw NUS3BANKs in the sound
archives): shouts, damage voices, KO screams and the announcer's call of its
name (`se_Chr_<code>`), win quotes (`se_Dwi_<code>`), intro lines
(`rm_Dst_<code>`) and the long win quote one win pose streams
(`rm_Dwi_<code>`, found by key in a table of 63, `0x105C5180`, as the intro
lines are in two others; a fighter with none there streams from a file with
no name, which the title reports as an error). The first two are found by
bank ids (`sub_07A5CAC8`, `sub_07A5CAA4`) whose keys `sub_07A5D01C` gives.
The title has a bank object for each id below 264 and only four ids with no
bank (1, 122, 233, 253), so an added fighter has one bank (its shouts, then
its win quotes: `se_Chr_<code>` with `chr_tones` in `character.ini`), and a
fight load (`sub_079660FC`, asking each member's ids) binds one of the four
to it: an id is given to another fighter only when no fighter list holds it
and its bank object holds no bank (the title unloads a match's banks when it
ends), so a fighter always loads its own bank on a newly bound id, and a tag
match's four fighters fit. The sound library also refuses a bank whose
project id (in its `BINF` chunk) a loaded bank already has, so every added
fighter's banks get ids of their own (1000 + 4 x its number + the bank's
kind; the title's are 0-461). Moves do not name tones: a shout or damage voice
is a number in the fighter's voice list (`0x107D44EC`, by select id, copied
at start-up by `sub_0796F300`), which holds sound ids, and the sound table
(`sub_079E5B1C`, 8506 x {tone, bank id, group, flags}) gives each id its tone
and bank. A move's shout n (`2 << 24 | n`) is the n-th entry of category 5
(the entries whose 16-bit mask has a bit of `0x105DEFDC[5]`, 0x20;
`sub_0796F4C0` counts them, `sub_0796F218` finds the n-th; n past the count,
like the 999 most moves of both games carry, plays nothing), a damage voice
n the (count - 1 - n)-th of category 6, and both games number shouts alike
(short, medium, long, then the others), so the importer fills the donor's
tones by its voice list: shout n gets the Tekken 7 fighter's shout n, and
shouts past the donor's count are tones appended to the bank
(`character.ini` `voice_extra`; the last two of a Tekken 8 fighter are the line
of Tekken 8's select animation, one for each side of the screen,
`convert/voice.py` `append_select`), which the port adds to the fighter's voice
list (answering `sub_0796F4C0` and lending the list and its counts to
`sub_0796F218`). An entry also names the face that comes with its voice (word
+8: 0x4000 | k, animation k + 1 of the face animations in the fighter's
moveset); an added one has the face of the donor's last shout, unless the pack
gives its tone one of its own (`character.ini` `voice_faces`, `<tone>:<k>` for
each, `title/voice_faces.h`; what is broken there is left out). The added
fighter's bank keeps the donor's layout, so the port gives it the donor's voice
list with its ids pointing at copies of the donor's sound table entries (an
extended table, new ids above the ones `sub_079E5CD0` remaps) whose bank is the
id bound to it and whose win quotes
come after its shouts. Win quotes are played by tone of the se_Dwi bank
(property 0x82f9, value 0x0E003000 | tone, `sub_07753DA0`: the port adds
`chr_tones`). The select screen's name calls are tones of the shared bank
se_Slt_StartChar (`sub_079E5D64(id, 1)`); the shared folder adds every
fighter's to a changed copy of it. Between matches the title releases its
fighters' cached bank files (`sub_07967F58`); the port releases the added
fighters' then too.

**Its mouth** (`convert/talk.py`). In TTT2 a line does not move a face: an
intro or a win pose has one property row that says the line (0x8300, or 0x82F9
for a win quote) and one (0x82F7) that plays a face animation of the motion
pack, made for each other. An added fighter's poses are its donor's, so their
mouths said the donor's text. The importer gives every line a face animation of
its own, appended to the pack's, and points the pose's row at it: the donor's
face but for the mouth, which a track moves. It lasts as long as the pose does,
or as the line where that is longer. Tekken 8 has a face for every line
(`tekken8/faces.py`): clips of the fighter's animation bank for the intros and
the win poses, the select animation's own for its line. Its 180 joints are
brought onto TTT2's 31 by what they do to the skin these carry, and the mouth
is shut where no voice is heard. Nothing in the moveset says at which frame of
such a clip the line starts (the scene shows only its end), so it is where the
mouth's opening goes best with the voice's loudness; a clip that goes with it
nowhere is not used. In a line the eyes and their lids stay the donor's, whose
pose turns the head; in the select animation they are Tekken 8's too. Tekken
7's lines, and those of Tekken 8 without a face that fits, get a track made
from the sound as the finished bank holds it: the jaw follows the voice's
strength between 500 and 1600 Hz, and the lips go with the jaw as in TTT2's own
talking faces (`convert/lips.py`): the middle of the lower lip a little more
than the jaw, its sides less and rolled inwards, which makes it a curve, the
corners late and by a third. They went by the shares that correct a scream for
another jaw (all of the lower lip 0.9, the corners 0.6) and the mouth was a
wide square, on TTT2's own faces too. How far a face's corners go depends on
where they rest, in both games: so the opening is looked at from the front on
the finished model, and three corrections are found with which it has the shape
TTT2's have. The clips hold steps, cloth and blows too, and some nothing else: only
what is as periodic as the fighter's own shouts are counts as a voice, else the
mouth stays shut. A few blows sound like a voice all the same: the clips in
which nobody speaks are named in the fighter's definition (`WORDLESS`). Jun and
Lars keep their eyes shut for one to three and a half seconds of their intros,
and the lines that start at once were said with closed eyes: they are open
there, with a blink (`awake`). Tekken 7's own intros are longer than TTT2's six
seconds. Negan's words come at the end of his and were never heard, so the
quiet seconds before them are left out of the clip (`LINE_CUTS`,
`voice.shorten`). Tekken 7's own face numbers in fight moves (0x84C2) are left
out: the donor's pack has other faces there, and without the row a shout brings
its own.

A shout brings the face its entry of the voice list names (`voice_faces`,
above), an animation of the moveset's own face MOTA. Two kinds of a Tekken 7
fighter's shouts are lines with none that fits, and get one there: a voice
played without its face (0x82FA) in a move left without the face row it had
(Noctis's taunt, which the select screen shows), and a long whistled one
(Negan's taunt), under which the mouth stays shut. The line of a Tekken 8
fighter's select animation is one, so its two faces, one for each side of the
screen, are appended there (`convert/face.py` `add_voice_faces`), and each side
says the line by a tone of its own that shares the other's sound.

Nothing has to keep a streamed line and its face together. A pose's rows start
both in its first frame (the face player is the player's +7940: +12 the
animation, +16 its frame). Both teams' intro lines are prepared together before
the first intro, and a win line is loaded at its row while the title's thread
waits for it (`sub_077CC6EC`). Measured in the sound the game makes, over 17
lines, TTT2's own fighters' and added ones' on both sides: the line's first
sample comes when the face is at frame 1.0 to 2.3. By the clock the second
team's comes later, 110 to 580 ms after its row against 20 to 35, because the
first frame of their intro takes that long; the picture and the face stand
still for it too. So a face made for a line starts with the line's first
sample, on either side.

**Its subtitles.** An intro or win pose streams a line (property 0x8300,
`0x0D000000 | n`: tone n of rm_Dst, `0x0D001000 | n`: of rm_Dwi) and shows a
subtitle with its own begin property 0x8180 (`id << 8 | k`, `sub_04D32E08`):
entry `id * 30 + k` of title entry 917395eb, a table of language containers of
text banks whose only bound is its count (`sub_04D32CA8`: past it, or an empty
entry, nothing is shown). The donor's poses an added fighter plays kept the
donor's k, and so the donor's text; the importer gives each fighter lines of
its own under its select id (line n for rm_Dst tone n, 10 + n for rm_Dwi tone
n) with the text its source game shows for the clip on that tone (kept in the
pack's `source/subtitles.json`), points each pose's 0x8180 at the line it
streams (a pose whose clip has no text shows none), and the shared folder holds
the file with the count raised to cover every added fighter's id
(`convert/subtitles.py`). The entry the title shows follows the game's
language (game.ini's `language`), so each line has a text bank in every
language its source game has a text in: an import reads English, French,
German, Italian, Spanish, Russian and Japanese (Tekken 8's text banks; Tekken
7's subtitle files, which the hidden Tekken 7 reads and the importer saves per
language), and every language entry without a text of its own shows the
English one. Polish is entry 10 (the title leaves 10 to 15 unused; the
port shows it with game.ini's Polish, see Language): Tekken 8's own Polish,
which an import reads with the others, and for a Tekken 7 fighter (Tekken 7
has no Polish) our translation of each of its lines that Tekken 7 has in
English (`tekken7/polish.py`, by fighter code and the line's key), which
needs nothing of Tekken 7: such a pack lists `pl` whenever it has English,
and Tekken 7 is never asked for it. A pack keeps the languages it was read in (character.ini
`subtitle_languages`): a pack of an earlier version, which has English only, or
a Tekken 7 fighter's made while Steam was not running, is offered as an update
(one made before Polish too, its update needing no Steam for it),
as is one whose file in some language the hidden Tekken 7 had not read in time
(the helper answers `late` for it, unlike the game's "none", which is saved as
an empty file): nothing is saved for that language, so the update asks again.
Russian needs no glyphs of the port's: the subtitles' font (46b70814) has
Cyrillic. The characters the port draws as button icons in that font
(presentation.cpp's carriers, `»` among them) are never kept: guillemets become
straight quotes.

**Its pictures.** The 2D screens find a fighter's pictures by its UI
position, its row in tables of 59 (from the select id through `sub_06F0A484`
or from a record through `sub_06F0A4A4`): labels of per-fighter sprites in
the Lumen layouts of data007 (`face_<code>`, `chara_face_yoko_<code>`,
`p1_chara_waku_<code>`, whose animation ends on the fighter's name), keys of
portrait textures, frames of the big select portraits. An added fighter has
no row of its own, so the port gives it Paul's (0) and, while the code works
on it, Paul's row of each table holds that fighter's entries (label names,
keys, the big portraits' frames 118 + 2 x number); the functions that ask put
Paul's back when they return. The
select screen asks for both team members first and sets their pictures
after, so there each member's pictures follow its own question (told apart
by call sites), and moving between Paul and the added fighter resets the
member's cached position. In fights the HUD draws names and faces from its
texture container by numbers from a table by UI position (`0x1035AC88`), the
position from the record (`sub_033D555C`); the shared folder adds three textures per
fighter after the container's 259, and Paul's numbers become a fighter's while
the HUD draws it.

**Its costume.** The select screen's costume chooser lists a fighter's
costumes from rows by select id (`0x103B4B84`, read by `sub_0580D690`, 59
rows) with a picture each, from a texture container whose key is in another
table of 59 (`0x10161590`), then five customisation slots; the added
fighter's place in that table is past its end, in unrelated strings, and a
key nobody requested makes the chooser assert. The added fighter has one
costume: the list function reads its row (the donor's costume 1) in the
place of Paul's, its pictures (the pack's `art/costumes.nut`, else the
donor's) have their key lent to that place only while the chooser's
functions run. Opening the chooser loads the fighter's saved customizations
(`sub_02669380`, which asserts an id below 63: the title's save has one
file per select id, 63 of them, in a full directory). An added fighter's are
the port's own file, `<save folder>/customize/<code>.bin`, in the title's
layout (ten 4096-byte records and the slots' pictures, 256,400 bytes;
`title/customize_store.h`), named by the pack's code because select ids move
when packs are added or removed: the load request never reaches the save, the
buffer's update (`sub_02669BAC`) fills the buffer from that file or leaves it
empty, and the save (`sub_02669264`) of a buffer that holds an added fighter
writes that file, a temporary file renamed over it, and nothing else. The
donor's file is not involved. The chooser's builder (`sub_033E3460`) then
lists, after the costumes, the slots that file has filled (the title lists
all five, filled or not), each with the slot's picture or, for a slot without one
(written by `tools/characters/customize_slot.py`, a developer's tool), the
fighter's first costume picture; confirming one goes the title's own way
(`sub_033E3208`: the record into the match set-up, which the fight's loader
hands to the character manager), on the fighter's first body. The developer
switch `TTT2_TEST_SAVE_SLOT=<slot>=<code or #id>:<record text>` stores a
record into a slot and makes the title's save call once, for testing the
saving before a menu calls it.

**Its wardrobe.** A human-sized fighter, from Tekken 7 or Tekken 8, is given the title's own
Customize outfits at import (`convert/wardrobe.py`, whose opening text says
how the title dresses a fighter and what is done to follow it): the outfits
of its donor (women Jun's, men Lars's: every shop row of the donor that
dresses the upper body, the lower body or the whole of it, read from the
player's game; there is no list of garments or of fighters), re-posed to the fighter's joints, with
the donor's bare body cut the ways garments leave it showing, its skin
textures in the tone of the fighter's own face, the neck drawn into the
fighter's own head and its top ring bound to the bones as that head's rim is
(or the seam opens when the head bows), and arms, legs and trunk made as thick as the fighter's
where its own outfits bare enough skin to measure that (Akuma's arms are
half again as thick as Lars's, Noctis's a sixth thinner; a limb within an
eighth of the donor's is left as it is). The fighter's own outfit becomes
the default items' parts, so a garment in a slot replaces that half of it,
and a costume for the whole body (equip slot 7: Santa's, the swimsuits, Link's)
both halves.
With nothing equipped the fighter must look and move as it did before the
wardrobe: a part's spring bones are its own (the body's springs never move
them), so each piece carries the body's spring entries for the chains it
holds (its `pi` file), whole chains with the chains tied to them; and its
skeleton keeps every bone at the body's index (all the body's bones up to
the last spring bone it needs: a chain bone at another index is posed from
the wrong bone, long needles out of Reina's jacket). Such skeletons list
many spring bones, and the title counts those of a fighter with all it wears
in eight bits: 252 and more crashed the fight while it loaded (Miary Zo's
255, Geese's Houou outfit's 257). The port lifts that
(`title/spring_bones.*`: `sub_0398E3C8` makes a fighter's spring tables in one
block of the resource pool, for (n + 4) & 0xFC bones; past 251 the block is
given back and one for all of them made, a bone's room in it that of the bone
with the most ties and capsules instead of what all its spring files hold
together: 90 to 170 KB where the title's rule would take 1 to 3.4 MB). Seen:
a match of four with 523, 520, 497 and 490 of them. The importer still keeps
the fighter's own body and a shop row's garments under 400
(`wardrobe.WORN_EXTRA`), which leaves about 120 for the hair, hat and
ornaments worn on top: a body that would go over keeps its outfit whole as
before the wardrobe, and a shop row that would is left out (a costume for the
whole body counts neither own piece; the largest, Princess Zelda's, has 128 of
its own and every fighter has room for it). The hair stays with the body, so a definition
can list its hair's chains last (`CLOTH_ORDER = 'hair_last'`: Miary Zo's
lower piece keeps 47 spring bones instead of 105, her stock outfit 197).
A coat's side hung from the upper arm's
helper turns with the arm and, with the arms lowered in CUSTOMIZE, crossed
the body like wings; a definition can hang such chains from another bone
(`CLOTH_PARENT`, bind kept: Katarina's from the chest). A coat's sleeves,
short chains on the forearms modelled along them, draped to hang straight
down in the T-pose stood out sideways as torn flaps from the lowered arms
and left the forearms bare in a fight; a definition can keep the chains
of the arm joints it names as modelled (`CLOTH_SLEEVES`: Katarina's
forearms).
A Tekken 8 face goes 45 to 60 mm further down the front of the neck than the
donor's neck reaches up, so there the bare neck is not drawn to the face's rim:
it stays and runs on 4 mm under the fighter's own neck, bound as that is
(`Under`; drawn down to the rim it folded, a strip of skin at the collarbones).
Round a shoulder the trunk's girth gives way to the arm's (`Girth.shoulders`):
the trunk is made broader away from its own axis, which at the arm is along the
arm, up to 80 mm on Akuma, and that stood up as a ridge round the upper arm of
every garment and of the bare chest (Akuma, Claudio, Shaheen, Geese, Miary Zo).
A garment whose own bones are numbered like bones of the fighter's body
(three of Lars's tops and Leroy's hair; Princess Zelda's costume and every
woman's hair) gets free numbers for them, 700 to 799, in its skeleton and its
springs (`renumbering`). A few parts name members of the title's common
packs that have to be changed so; the changed copy is in the pack's own,
numbered 3000 and up.
Two of the costumes, Zelda's and Link's, bring hair, a tiara or a hat of
their own. The title draws no head item under them; an added fighter's hair
is in its body model, so the costume hides those meshes (`without_hair`: the
item's `Hides`, which leave out every mesh whose name holds the text), and
what it wears on the head is laid on the fighter's skull as far over the skin
as on the donor's (`Wig`).
The donor's held things that need its own packs (Jun's umbrella, Lars's
sword and his scouter: `own_things`) are copied into the pack as they are,
with their bones, textures and, for the umbrella, the animation that folds it
(`parts/anim/<n>.gyb2`, the game's file type 10); so is their shop row.
A definition's one option is `WARDROBE = False`: no garments for that fighter
(Angel Jin: a top would take his head). The rules leave out the rest by themselves: a fighter not
of the donor's size (a joint more than 200 mm from the donor's: Gigas,
Fahkumram), one whose body is not an upper piece, a lower piece and a face
(a Tekken 7 preset outfit in one piece keeps its body whole and shows as it is).
Those have no garments, but a shop list as the others do, of the worn things,
the effects, the rage and the aura: their CUSTOMIZE opens. Only a fighter
imported on its stand-in has none. A Tekken 8 costume is one mesh, so the
wardrobe step makes it two (`split_piece`): each polygon's islands (a
jacket, a boot, a buckle, an arm's skin) go whole to the half of the body
that holds most of their weights, a coat with its tails to the chest, a belt
to the hips; only bare skin that runs through the waist is cut, and a 2P
colour layer goes where the cloth under it went. The lower piece's skin ends
where its own cloth ends (`_waistline`): the hips' weights reach the navel,
and a belly left with the trousers showed through the hem of a top worn over
them. A Tekken 8 torso also lies some 3 cm further forward on its joints than
the title's, so where the fighter's own outfit bares the waist all the way
round, the source's bare body and garments are moved onto that waist
(`Waist`: the difference measured direction by direction, running out to
nothing at the neck's root and under the hips); otherwise a garment worn with
the fighter's own other half is cut through by the bare belly. The source's
trousers and skirts are also held against the fighter's own upper piece
(`Beneath`), ring by ring and direction by direction round the hips and each
leg: under a coat they are drawn in to 8 mm inside its first layer (Lars's
jeans stood through the seat of Leroy's, Claudio's and Shaheen's coats, 850 to
2100 cm2 of them; now 0 to 25), never tighter than the fighter's own trousers,
and over a bare belly they are made wider to cover it (Josie, Geese). That is
their shape with every top. With preset outfits it is the first one's coat,
as a saved slot is worn on that body. The head, hair, worn
head items, weapons and summoned things stay in the body model, so they
show with any garment. Azazel has no garments by the size rule (a joint two
metres from Lars's). Two things had to give way for this: Miary Zo's snake
parent bone is numbered 597, not 599 (598 and 599 are the swaying bust bones
of the women's tops), and a texture file's textures now end on 16 bytes when
another follows (the title walks the file rounding up; a 4 x 4 texture
before the copied skin textures stopped the fight from loading). A pack without a shop list cannot be
entered in CUSTOMIZE: the cursor passes its cell and the importer draws its
face grey in that grid (in `shared/`, which every import makes again). The
pack also gets `wardrobe.txt`, one line per shop row with the row's record
text (its items by equip slot and its default colours), for the developer's
tools below; the game does not read it. The garments came with
`pack.REVISION` 9, everything else that is worn with 16: every pack made before
is offered for an update.

**Its worn items.** Every pack's item database, a giant's too, keeps the
donor's items that need only the title's common packs, under the donor's
labels and indices: all glasses, upper and lower accessories, hit effects,
rage and auras (`itemdb.kept`, a rule over the donor's database by the place
an item is worn in and the packs its Groups name; `itemdb.WORN` are the
places). A hit effect takes the whole place of the default character effects,
which is where a fighter's own effect ids live (its fireballs, its trails),
so each of the kept ones is given the fighter's ids and files, all but the
hit effect itself (id 0; `itemdb.with_own_effects`). Rage and aura are places
of their own and replace nothing of the fighter's.

An item's model is put on a joint by an Offset, made by hand for each of the
title's 59 fighters. Its scale is its translation's too (the item sits at
`t * s` from the joint; a joint's own scale does not count), which `places.Part`
reads and writes. As the donor's, they put things up to 230 mm off an added
fighter's clothes or 190 mm inside them, and glasses below a man's eyes. `convert/places.py` moves them, by what the title's own Offsets were
measured to keep between its fighters: a thing on the back, chest, hips or
forearm keeps its gap to what is worn there, along the direction in which it
lies against the donor (the gap's 10th percentile over a 6 mm grid, which the
title keeps within 15 to 25 mm); glasses keep the height of the eyes, the gap
before nose and brows and the gap beside the head, which gives their size; a
halo keeps its height over the hair; the grip in a hand moves with the hand's
length; and only a giant's or a dwarf's things change size. The fighter's own
glasses are not drawn under shop glasses (`Hides`: the title leaves out the
meshes whose name holds a text while the item is worn). Two places hold for
one item: over a garment of the wardrobe, which is cut for the donor and
fitted by the joints, the donor's own Offset is right (its second part,
OffsetB, is the title's for a garment marked bulky); over the fighter's own
outfit the measured one. The title chooses between them itself: an Instance's
second Model section is the one loaded while an Instance its ModelBConditions
name is worn, here the own outfit's piece under the item. A body in one piece
(a giant, a preset outfit) has the measured places only. A definition's
`EYES` says where eyes are drawn that are not at the eye joints (Gon's).
An aura has no place but a size: the title has each in those of its
fighters, and a giant gets the files of the title's fighter with the
nearest trunk (`places._auras`: Gigas Jack's, Azazel Ogre's).

The places are measured in the bind pose, which hides two things of Gon's.
He stands with his chest 30 degrees further forward than his head (read from
the standing move, `places.head_back`; the others 16 at most), so his large
head is over his back and a flag's pole went through it: what is worn on the
back leans back by that angle, and sits lower if that is not enough. And his
head is skinned to another bone than everybody else's (`Body.head_joint`):
the title's glasses name one that does not turn with it.

**On its head.** The same donor's hats, masks, animal ears, hairstyles, front
hair, sideburns and hair accessories go on the fighter's own head
(`convert/headwear.py`, called by the wardrobe for each of its bodies; bodies
whose heads are the same share the parts). The donor's head is mapped onto the
fighter's by its shape (most skulls meet within 1 to 2 mm; one that is not a
person's in shape, `MAP_ERROR`, gets none). A hat keeps the fighter's own hair:
a copy of it is an item's second part, pressed towards the skull under the hat
and as it is below the rim, where its springs still swing it. A tail tied high
does not go through a brim: it hangs from below it, whole, its chain's root
bone moved (and, where that is not enough, turned down) with it. Own glasses
stay under a hat they do not cross; a horn or a headset that crosses it is
hidden, as is a scarf tied over the head. Ears, sirens and tiaras sit as high
over this hair as over the donor's (the title multiplies an `Offset`'s way from
the joint by its scale too), in the place of what the fighter has on top of the
head, unless the hair was cut away under that.

A hairstyle takes the hair's place: it lies as far from this skin as from the
donor's (its faces, cut from the donor's head, are divided until they can) and
is pushed out where a ray from outside would meet the skin first (the donors
show none there; without it dots of skin lined Kazumi's hairline), and it
starts in the shop colour nearest to the fighter's own hair. Tekken 7 and 8
paint a scalp in its hair's colour down to the brows, where the title's
hairlines are bare: a skin with the paint taken out is drawn over it, the
brows with it; so it is under an outfit that hides the fighter's hair for a
head of hair of its own.

An item hides the fighter's hair by the title's own means: a `Hide`'s
`ObjectName` that is none of its rule names is looked for in the mesh names of
every model the fighter wears, its body's too. The copies are named so that
they do not hold the hidden name. With nothing worn on the head the pack's
other files are what they were, byte for byte. A copy of the hair lists the
hair's spring bones once more beside the body's.

**Its item moves.** Many worn items give their wearer a move of its own: an
item on the upper body is used by up + 1+4 (guns fire again with 1+4, a
katana's cut is held with up), one on the lower body by up + 2+3, a few hats
by 1+3 or down + 1+2+3, and Jun's umbrella and Lars's Togo Blade as their
wearer tags in. The moves are in every title fighter's moveset (`Co_I..`,
the same animations, damage and prop events for all), and the cancel rows
into them ask requirement 459 with the number of the item's `Technique` in
the item database. The title answers it from the list of items the player
wears (`sub_0404FF30`, `sub_065DA504`), which goes by the player and not by
select id, so it is right for an added fighter without a change to the
title. The moves came along with the donor's moveset; the rows did not, as
the fighter's lists are the source game's. `merge_donor_extras` now puts the
donor's item rows (`needs_item`) into each list that has rows from the
donor's list of the same move, as one shared group, before the first row a
press of the fighter's own can take: a worn item takes its command from the
fighter's move, as it does for the title's own fighters. The partner's tag-in
list keeps its rows too (`tagsystem.kept_hub`). Without the item none of the
rows can be taken. The source game's own item rows ask for its own item
numbers, which mean other items here, so they are left out (`conv_reqs`); the
moves they led to are still converted, because other lists lead into some of
them and the pack is then the same as before but for the new rows. A
prop is drawn by the wearer's item (its `Changed` part) and heard from the
common sound list, so neither needs anything of the pack. The command lists
show no item moves, as none of the title's does. A Tekken 8 fighter's hands
keep the donor's finger rows in the moves only a worn item starts
(`worn_item_moves`): the hammer, the naginata and the shotgun have namesakes
in Tekken 8, whose rows left the hand open. The title's own armed fighters put
their weapon away while the item is in the hand (Kunimitsu's property 0x81bb,
Yoshimitsu's 0x81a3, 0 away and 1 back), and so do the summons an added
fighter has out by default on a hand, at the same frames, read from those two
movesets at the import (`item_hands`): Clive's sword hangs on his back
meanwhile (his definition's `STOWED`), Kunimitsu II's kunai, Victor's knife and
karambit and Negan's bat are gone. Negan's bat had no summon number for that;
it has one now and is out by default, so nearly all his moves carry a row that
keeps it out.

**Its CUSTOMIZE mode.** The mode's character select is not the fights'
select screen: its grid is an Xtal script in the interfaces' file (entry
`B43EB78F`, class `CharacterSelectCursor`: a table of 3 x 22 fighters, a
"may the cursor stop here" test, the cursor's place) and four direction
handlers (compiled Xtal) in the menus' file. The shared layouts draw an
added fighter's face in that grid too, and move the grid a row down when it
has the new top row, which the script knew nothing of: the faces could not
be picked, and with the new row the cursor was drawn a row above the cell it
was on. At start-up (`prepare_customize_select`, `title/customize_grid.h`)
the class's four methods are renamed and new ones answer for the added
fighters' cells first (a fighter whose pack has a shop list can be entered;
the others' cells are passed by the cursor), and the frame's handlers are
replaced by source text that steps through the grid's own columns and rows.
A pack's shop list (`shop.bxml`, the title's format, written by
`convert/wardrobe.py`) holds the rows of its donor whose items the pack's
item database has, under the donor's item ids. Inside the mode (`sub_02A86B80`, `sub_02A8F5DC`) the added fighter is
that fighter's select id with its own body code (its first preset outfit's
when it has presets, the body a saved slot is worn on): every table by id is
read in bounds, names, prices, owned and unlocked items are that fighter's
(an item bought for one is bought for both), and the shop list's parser
(`sub_026466F0`) gets the pack's list in place of the title's. The costume
panel lists the five slots of the added fighter's own file only (its
costumes are whole bodies, not records), and the mode's save writes that
file, with the slot's picture.
**Its panels and its own pieces' pictures there.** The PANEL category lists
the portraits a player can choose for the loading and VS screens, the usual
one first: up to eight more per fighter ("variants" 1 to 8, their texture
keys in five tables by UI position from `0x10529004` on, the chosen number
in the record at +3264). The title keeps which of them a player has won as
bits by select id (63 fighters), so an added fighter had no such category.
Both source games have the same thing, portraits by several artists for
their own VS screens, and the importer puts those (Tekken 7's
`VS_CH_L_<code>_*`, Tekken 8's `Makuai_Character_L_<code>_*`) into the
title's green frame (`convert/art.py` `panel_files`: `art/panel_1.nut` up to
`panel_8.nut`; a fighter with one picture only has that one in green). The
port answers the list's questions for them (`title/customize_pictures.h`;
`sub_0267EC7C`, `sub_0267ECD0`, `sub_0267EDD0` and their neighbours): all of
them are there from the start, as nothing in the title gives an added
fighter's. A pack without the files has the usual one only.
The item lists' pictures are one container of 128 x 128 textures per title's
fighter (`0x10046124`, by select id), so "Default Head", "Default Top" and
"Default Bottom" were drawn as the donor's. The pack's `art/items.nut` has
the fighter's own three, from its own game's item pictures or cut from its
costume picture, and those of every hat and garment whose picture in the
title shows the donor, each with the number of the texture it takes the
place of; the port lends the joined container's key while the list loads it
(`sub_02420C94`). The hats and garments are drawn on the fighter at import
from the finished pack (`convert/item_views.py`: a small software renderer in
numpy; the body and default outfit, the item in the places it takes, with the
shop row's first colours, what it hides left out; half a second each). The
names are the title's own words for every fighter's own pieces.

The title's save call has no failure of its own, so a save the disk refuses
is said on the screen by the port (`framedata::notice`: a box in the title's
fonts over the picture, the overlay Practice's panels use, in the language
shown), and again when
a later try has written it. The other screens
that place their cursor through the class (the profile's character
information, the gallery's ending movies) keep handlers of their own over
the title's 3 x 22 cells: no added cell can be reached there, and the class
now draws their cursor a row down with the new top row, as the layouts do.

**Registered teams.** REGISTER TAG (the title's own code, with the fights' grid) makes the player's ten teams, and
PRESET TAG on the fights' character select picks one. A team is five bytes in the profile (+530): two select ids,
two costumes, 1 when there is one. In memory a team holds an added fighter's real id, and for its costume a slot's
number, 5 for its first outfit or 10 + n for outfit n. On the disk it never does: ids move when packs are added or
removed, and one without its pack makes a build read outside the title's tables. So when the title copies the
profile into its save (`sub_04FCE194`) a team with an added fighter goes to the port's own file,
`<save folder>/customize/tag_teams.txt`, by the packs' and outfits' codes, and its place in the save is an empty
team; when it reads the save (`sub_04FCD354`) the teams of that file go into the places that are empty there. A
team one of whose fighters is not installed is not shown and stays in the file until another is registered in its
place. (`title/tag_teams.h`, `tests/tag_teams_test.cpp`; the hooks are in `roster.cpp`, "REGISTER TAG".)

What the two screens cannot do with an added id is made good where they do it: both costume states store an id above
62 as 62 and a costume above 9 as 9 (put right as they draw the row, `sub_0296D17C`; the second member's own check
against the first then works too); the rows' portraits take their label from a table of 59 (`sub_0296BCC4`, a row of
it lent for the call), the select screen's list from a string made of such a table (`sub_029522EC`); both read the
rank from the profile's row of the id (the fighter's own row, `record_store.h`). The costume panel knows a costume
by its type and has room for ten rows, and an added fighter's outfits are all of one type and up to 14, with five
slots after them: its list is kept outside, the panel holds the ten rows of it round the four it shows
(`tag_teams::panel_offset`), and each outfit has a texture of its own (`sub_0266DBBC`, `sub_0266DED0`). A chosen
team's costume goes to the pick as the outfit (`sub_033E3150`, `outfit_menu::of_team`), and as both members are put in
at once, each one's big picture and name are set with its own entries (`sub_06F4C2E0`). With the grid's new top row
the screen's cursor was drawn a row too high, for every fighter: it has its own copy of the place of row 1
(`kTagCursorRowOne`).

**The mode's menu.** CUSTOMIZE's menu (menus' file, frame FrameMode004-01, menu MenuMode004-01) has no TOUCH
SELECT, for anyone: it set up the GamePad's touch moves (frame FrameCustomizeEasyInput, which nothing else opens),
and there is no GamePad. `menudata::remove_touch_select_row` takes its row (MenuItemMode004-08, the last) out of the
file at start-up, so the cursor goes round at REGISTER TAG, and hides its description and value
(StaticMode004-08, StaticValueMode004-08: `visible` and `focusable` false), as the title's own file hides those of
rows 04 and 05. A row's bar and icon are drawn while its description or value is visible, whether or not there is
a row: without that an empty bar with the icon stayed. The two are not taken out, for the script that moves the
cursor hides a description for each entry of the menu's icon array. The change is made where SOLO GHOST BATTLE's
row is added, and again in `prepare_customize_select`.

**Testing its wardrobe.** Three developer switches, off unless set, none of
them a player's option: `TTT2_TEST_CUSTOMIZE=<code or #id>:<record text>`
(`title/test_record.h`) puts items and colours into that fighter's working
record on the select screen when its costume is confirmed through the
chooser, so a fight in a garment needs no menu and no save (the text of a
row of the pack's `wardrobe.txt` after the fighter's default items);
`TTT2_TEST_SAVE_SLOT` (above) stores a record into a saved slot through the
title's save call; `tools/characters/customize_slot.py` writes a slot into
the port's file of a copied save. There is no switch that gives gold: the
mode sells at the title's prices, so a path through BUY ITEM starts from a
save that has gold (earned in the title's own modes) or that owns the items
already. What a change here must still show, on a hidden run with frames
looked at: the mode's grid (the cursor on an added fighter's cell in each
row, past the grey ones), an item bought, worn, coloured and saved, the slot
in the fights' costume chooser with its picture, a fight in it, and the
donor's own save file unchanged; for the importer a garment upper alone and
a garment lower alone on the fighter's own other half, not only whole sets.
Known flaws: names and prices are the donor's, and the fighter's own pieces
carry the title's generic names; a slot is worn on the
fighter's first body whichever outfit it was made on; with the new top row
the grid's outermost columns touch the screen's edges; a man without bare
skin to measure keeps Lars's build under a garment (Victor, Clive); only the
waist of a Tekken 8 body is followed, not its chest; headgear that is a part of
the head or face goes through hats and tiaras (Eliza's horns; Kunimitsu's mask
stays under ears and tiaras); under a hat the start of a high side tail shows
its inner side below the rim (Lucky Chloe); in a high kick trousers of the shop
can show through a long coat of the fighter's own (Leroy, Claudio: `coat.over`
has it lie on the widest of them), and a belt's hanging ends through its front; large flat things stand off or sink into bodies
with horns and spikes (Azazel) and Gon's round one; only cloth whose colour
differs between player 1 and 2 in the source game can be recoloured.

**Its colours and the colour grid.** The title's costume colours are cells
of one grid (entry `05ADD6D5`, 32 x 64 cells), and CUSTOMIZE's colour picker
and the items' default colours use every cell of it. The importer gives each
added fighter's player 1 and player 2 colours cells of a copy of that grid
(`shared/keys/05add6d5.bin`) and names them in the palettes under the
fighter's select id. The port does not put that copy in the title's place
(with twenty fighters it changed hundreds of the picker's colours, for the
title's own fighters too: a garment went white or black as its hue was
turned): it keeps the copy, marks the colour numbers of the added fighters'
palette rows as they are read (`sub_06839C28`) and answers a marked number
from the copy where the title turns a number into a colour (`sub_06321C7C`).

**Its colours in CUSTOMIZE.** A colour register's number says what it
colours: 31-35 the head, 51-65 the upper body, 66-80 the lower. A garment of
the shop is coloured through its slot's registers and a slot's record sets
them, so once the outfit is in its pieces the importer numbers the fighter's
own colours by piece, the one on the most surface first
(`convert/colour_places.py`); what stays in the body (head, wings, weapons)
gets numbers no row of the title's shop list sets. Numbered from 51 in the
order the materials came, as they were, a top of the shop coloured the
fighter's own trousers, and "Default Bottom" had no colour to change. Which
swatches the "Default" items show is a table in the program by select id
(`0x10862FB0`, read by an item's constructor, `sub_02627B84`): the port lends
it the fighter's own colours while the mode makes the fighter's lists, each as
the nearest the picker has, at most the seven an item has room for
(`title/customize_colours.h`). The mode writes an item's colours into the
record, so while a record is applied to an added fighter one of those at its
register is taken as the default, the fighter's own colour and not the one
near it (`sub_065D2B0C`); so is the default of the fighter the lists are of
(Lars, Jun), which slots saved by older versions hold.

**Its clothes.** The title has no second texture for player 2: a colourable
material mixes two colours of the select screen's grid into the cloth,
`mix(mix(min(T + a.offset, 1) x a, min(T + b.offset, 1) x b, M.b), T, M.g)`
with T the colour texture and M the mask of the fourth slot, and the offset
comes from the grid's cell (the port reads the second colour of an added
fighter's cell for it, `sub_06321C7C`; the importer writes 0). So the importer
finds, for each cloth, a shade, a mask and two colours a player that give both
players' baked textures at once (`convert/colours.py`, `tint`), and no second
polygon lies on the cloth. The title then compresses the mixture itself, on the
GPU, block by block, so the shade and the mask are encoded together, each 4 x 4
block by what both players see of it after that (`convert/tintblocks.py`);
encoded each by itself they came out mottled in blocks of two hues. How it shines (`convert/fabric.py`) comes from its
own game's roughness, metal and satin: the program with the lamp's highlight
(flags `0x24400099`) for cloth, leather and satin, the one with the room's
mirror (`0x24600099`) for a material that is mostly smooth metal. That mirror's alpha is a
painted lamp the title adds to the highlight; with ray traced light it is a lamp
the ray meets, a white glint on anything that shines much, which is
why satin is not metal here. Tekken 7's fighters' cloth, all but the black, is
made brighter as the pictures the game's own lamps make show it
(`fabric.light`). A pair of glasses is one sheet of the two Tekken 7 has, 0.4 mm
apart, or the lamps' rays from the outer one met the inner one (dark specks).

**Its outfits.** A pack may hold up to 14 complete bodies besides its own
(`character.ini`'s `outfits = <code> ...`, each code's `.nud .nut .bon .xml
.mop`, one picture each in `art/costumes.nut`): the importer makes one from
each of Tekken 7's preset sets for the fighter (a definition's `PRESETS`,
`convert/outfits.py`), for the fighters `--outfits` names (the launchers'
Outfits boxes; all by default); the preset of the fighter's own costume is its own body,
the only one with player 2's colours (palette entries go by select id, which
outfits share). The chooser then lists the donor's costume 1 once per outfit
and the pick (`sub_033E265C`) chooses the body; 14 entries is the chooser's
room (its customisation rows stop there, `033E379C`: with 9 outfits all five
saved slots fit, with 10 to 13 the first 4 to 1 filled ones, with 14 none). Each outfit is
registered as a body of its own (registry and chara master) under a private
32-bit key from 0x10000, never a select id: the chara master's lookup by code
(`sub_0209506C`) gives back the fighter's id, the loader (`sub_044BE1EC`) asks
for the outfit's code and drops a finished body when only the code changed
(outfits share a record), and the recipe initialiser (`sub_02091898`) gets the
outfit's code strings while the fighter's id and motion row stay; a slot's
remembered outfit is dropped when its fighter changes (going back to the menu
reuses a slot without a load). Outfit textures have ids of their own
(`0x10500000 + (place × 16 + outfit) × 0x1000`): two outfits of one fighter
meet in a match. A code that clashes with a fighter's or another outfit's
leaves out both packs.

**Its extra bones (Kazumi's tiger).** A skeleton's OPT list names extra
bones (`cha:OPT<number>_<name>`); the fighter's spring file (`<code>.mop`,
one 0x60-byte entry per bone number) swings them, and a bone in the list
without an entry hangs under gravity. Some fighters' extra bones are
animated: a move property (0x82de; 0x82df only in win poses, 0x82e0 under
another condition) starts an animation of part 3 of the motion pack on the
fighter's animator at player +7944 (value 0x4000 + index, frame at +16),
and per-fighter code posts the channels into the bones' records (the model's
bone container at +80, `sub_06A5C5FC` by bone number: a 144-byte record,
the local transform first). Both the animator's clock (`sub_05BDC714`) and
the posing (Devil Jin's wings: `sub_069D3184`, from the per-fighter
dispatcher `sub_069D8B30`) are written for a few character ids only, and
body animations' extra channels are taken by the same per-fighter code (at
most 64; more make it write to address 0). The pack's tiger is extra bones
600 on with a spring entry that keeps each still (Devil Jin's kind, flag 8),
hidden 100 m below the floor in the bind pose; for the added fighter the
port moves the clock of its part-3 animations and, after the dispatcher,
writes each bone's local transform from the animation's raw channels
(translation, rotation, scale per bone), the last frame putting the tiger
back below the floor.

**Its hair and tails (Lucky Chloe).** Tekken 7 simulates chains of bones
that some meshes model straight out from the body (her twin tails stand 1.3
m out sideways in the bind pose). The importer poses each such chain hanging
(links turned to directions the fighter's definition gives, the vertices
with them) and makes its bones extra bones 300 on. The hair's other locks
hang as they are modelled (Kunimitsu's pony tail, Katarina's hair, Kazumi's
side locks) and are found by themselves (`chains.py`, `locks`). In the spring
file each bone gets the entry TTT2's own longest hair, the twin tails of
Nina's CUSTOMIZE hair, has as far along it; a lock under half a metre gets
only the entries nearer the head, so that a fringe sways and keeps its
shape. The hair keeps out of the fighter's own body, as the cloth does. (Packs
made before had the entry of Lili's body file. That one is on bones that do
not move, and it held the hair stiff.)

**Its weapons (Negan's bat).** Tekken 7 draws a weapon as part of the
costume, skinned to an attachment bone under a hand (or the hips, the back),
and the moves pose that bone with the extra channels of their body
animations: after the 23 body channels, a pair (translation, rotation) per
weapon bone; without the pair the bone stays where Tekken 7's bind pose has
it. The pairs are TTT2's own kind: TTT2 poses Yoshimitsu's katanas (extra
bones under his hands) from such pairs, writing them into the bones'
records unchanged, and Tekken 7's item moves are TTT2's very animations. So a
pair is the weapon bone's local transform in TTT2's frame of its parent (their
resting values are Tekken 7's bind poses: Kunimitsu II's swords within 2
degrees and 1 mm; her kunai flies straight at the opponent); the bone's own
axes are Tekken 7's with y reversed, and the pairs come in Tekken 7's order
(Negan: the left bat's, then the right's). The importer makes each weapon an extra bone
(800 + the pair's number; still ones 820 on) bound where Tekken 7's bind pose
has it, skins the weapon's triangles to it and gives it still spring entries;
the points it hits with become extra bones under it. Every frame TTT2
samples each fighter's current animation with all its channels
(`sub_069DF470` -> `sub_069DCBD0` -> the sampler `sub_0689C42C`) and copies
the extra ones into the model (+13984; +13220 how many), where only some
fighters' code reads them; after the per-fighter dispatcher the port writes
them as the weapon bones' local transforms. (The sampling a move starts with,
`sub_06897540`, is once a move: pairs taken from it froze a weapon at its
animation's first frame, and Noctis's thrown sword never left his hand.) A
weapon always in hand ignores a pair over 1.5 m out: Tekken 7's spin
reactions carry 20 m paths in those channels. Hits:
TTT2's hit test (`sub_03C74F50`) takes a bone's position only for hit
locations 0..21 and keeps points per player for 27..77, those of a held
item at player +3416 (70..77, written only by items; above 77 a location
has no position at all), so the weapon's points hit as locations 70..73 and
the port writes their positions there every frame, made from the parent
bone's world matrix (the title keeps none for still extra bones). That
matrix is the model's own (the hit test's skeleton is the model's bone
container), and the model's update (`sub_069DF470`) makes it only after the
posing, so the port writes the points as that update ends, from the frame's
locals and the new matrices: the bones the hit test reads next. Written at the
posing they were a frame off: with the frame's locals on the frame before's
matrix, Noctis's thrown sword (1 to 4 m from a hand swinging down) had its
points fly over the opponent's head while the sword drawn went through him;
with the locals drawn the frame before, every weapon hit a frame late (0.4 to
0.5 m behind Negan's bat at its active frame).

**Summoned weapons (Noctis).** Noctis's mesh of weapons holds a copy of each
for each hand (a great sword, a sword, a dagger; a spear in the right, a
shield on the left forearm), and the pairs of a hand carry one pose, the
grip's; a move shows weapon n with property 0x82a7 (value n) until 0x82a8
(n, or 16: all; his stance ends them all), and its appearing and vanishing
particles come with 0x82af (n << 16 | effect id). The importer turns 0x82a7 /
0x82a8 into 0x822E / 0x822F (ids TTT2's property interpreter ignores and no
TTT2 moveset uses; the intro and win poses get those of Tekken 7's pose too),
the particles into the fighter's effects at the weapon's hand (their mesh
particles, the weapon's own models, are left out: the model draws them), and
character.ini lists a weapon's summon (`k:parent:points:summon`). The port
keeps each player's summoned weapons (a hook on the interpreter,
`sub_03AE86A0`) and collapses a weapon not summoned into its bone (axes 0).
Tekken 7 puts the weapons away when the fighter is hit (its game does, not
the moveset); the added fighter is hit, falls and gets up through the
donor's generic moves and its stance, so each of those dismisses them as it
starts (his own moves never pass through them with a weapon out).
His Warp-Strike throws the sword (its pair flies it up to 4.8 m) and warps to
it when it hits; Tekken 7 dismisses it as it hits, with particles of its mesh
lingering there (left out, as above), and summons it again for the warp. The
importer starts the move a hit leads to (the definition's `WEAPON_HOLD`) with
0x822B (another id TTT2 ignores), and the port keeps a thrown weapon (over
40 cm from its hand) where it was drawn last, drawn though dismissed (placed
with the hand's pose extrapolated a frame on), until
the warp's animation has it nearer the hand than that, a dismissal of all, or
two seconds.
His moves hit with a weapon's tip (Tekken 7's hitbox (tip, 0, tip, hand)) and
some with its guard: a hand's weapons share the four point slots (a point
`n>slot`), a slot taking the summoned weapon's point, else the first listed's.
Negan's moves show and hide his items with 0x82c4 / 0x82c5, Kunimitsu II's
with 0x8300 / 0x8301: the same summons. Some of hers are out before any move
takes them out (the kunai in her right fist, the sheath with her sword at her
hips): the importer finds them from her moves that both take an item out and
put it away (putting it away first: it was out). Tekken 7 starts a round with
those out (an intro of hers ends with the sword drawn), which TTT2 does not:
the moves of the definition's `WEAPON_DISMISS` (her stance, the move her
intros end in), the donor's moves and the round-start poses start by
dismissing all summons and taking those out again. An item carried in another
(the sword and the knife in her sheath) is a weapon under that weapon's bone,
collapsed with it, without points (character.ini names the fighter's bone
carrying it: the same in every preset outfit, whose cloth bones differ). A
summoned weapon the definition's `THROWN` item is (the kunai she throws) is
dismissed as the projectile flying its look is spawned.
Her fingers: a hand shows a frame of the moveset's hand shapes (MOTA slot 2
of the moveset, one animation whose frames are the shapes; TTT2's 0x82d6
left, 0x82d7 right, frame value >> 8, 0x82d9 both back to their defaults,
left frame 1, right frame 2) or a hand animation (Tekken 7's 0x842e /
0x842f, TTT2's 0x82db left / 0x82dc right: an animation of the motion pack's
hands container), which the hand keeps until a move gives it another. Her
stance gives only her left hand an animation (open); her right hand is the
default shape, a fist round the kunai in Tekken 7 but open in the donor's
shapes (Jun's). Tekken 7's hand animations are another codec and not in the
saved moveset, but its Kunimitsu II keeps TTT2's Kunimitsu's hands: the
definition's `HANDS` names that TTT2 row, whose hand shapes her moveset
takes, and a Tekken 7 hand value her moves share with its moves of the same
name becomes its animation, copied into her pack's hands container (her
stance's open left hand).

**Saving Tekken 7's movesets** (`tekken7/autodump.py`, `tekken7/memdump.py`,
`tools/characters/t7helper/`): Tekken 7's data files are encrypted, and a
fighter's moveset is readable only once the game has loaded it, so the game
runs, unseen and untouched: Proton inside gamescope's headless backend, its
sound sent to a silent sink of its own (it does not start without an audio
device). `ttt2char/hidden.py` says which programs those are: the player's own
gamescope and `pactl`, else the gamescope the launcher names in
`$TTT2_GAMESCOPE` and `ttt2char/pulse.py`, which sends PulseAudio's three
requests (load, list and unload a module) through the system's `libpulse.so.0`. A small Windows program built with MinGW runs in the game's prefix
(served over a localhost socket that wants a per-run secret: Proton's
launcher passes no stdin or stdout on). It asks Steam, as the game does,
which DLC the player owns (only owned fighters are dumped), and it calls
the game's own functions while the game sits on its start-up screens: the
loader that takes a fighter's three-letter code and has the game's
background tasks read its files (moveset, animations, command list; the
game decrypts them), then the two in-place conversions the game runs before
a fight, which turn the moveset's offsets and indices into pointers and the
command list's offsets into the form it keeps. The helper knows those six
functions (and the two below) and checks their first bytes before calling
any, so another build of the game is refused, not crashed; no address comes
from the connection. Its addresses are the ones at the exe's preferred base,
moved to where the game is loaded (Wine Staging's builds, Proton-GE's among
them, load the exe elsewhere).
Nothing is pressed and no screen is read, so key bindings, settings,
language and pop-ups play no part. The dumper then reads the result from
the game's memory: the moveset is one buffer (header with the aliases, 19
tables back to back, the strings), every link an address; the .tkmvst form
has row indices, string and animation offsets instead, and the command
list's offsets are turned back. The first 15 fighters and Heihachi load in
one run and match TKMovesets2's files exactly: every table, name, animation
and the command list (Geese's and Noctis's load the same way).
Everything a session starts has a tag of its own in its environment (Wine
starts its processes detached, so they are no children of gamescope). Its
end, also on SIGTERM (the launcher's Cancel; the importer turns SIGTERM and
SIGHUP into an exit that runs it), ends those, and runs `wineserver -k` only
when nothing else uses the prefix: a Tekken 7 the player starts from Steam
meanwhile goes on (Steam's start waits for the session's Wine to end). One
session runs at a time per prefix (a lock in `$XDG_RUNTIME_DIR`), and what a
killed importer left running is ended by the next. The helper's build and
the run's logs are in `$XDG_CACHE_HOME/ttt2/tekken7`.

Some packages and sound banks Tekken 7 also keeps encrypted inside its paks
(Geese Howard's and Noctis's costumes, Noctis's voice bank: about 2,300
files, which then do not start with the package tag or BKHD); the game
decodes them in its pak file layer as it opens them. In the same run the
helper has the game read those files with Unreal's whole-file reader
(`FFileHelper::LoadFileToArray`, the call its asset registry uses), a batch
of paths at a time on one thread of its own (the pak layer keeps a reader
per thread), copies the buffers out and frees them with the game's
`FMemory::Free`; paths must be relative ones under the game's content. The
dumper saves them under their pak paths in `~/.local/share/ttt2/tekken7/files/`,
and the importer's pak reader takes a file from there (only one of the pak
entry's size) whenever the pak's copy is encrypted. No key is looked for or
used: the game reads its own files, as it does when it loads the fighter. A
file the game does not hand over plain and of its pak entry's size is not
saved and is named in a warning, with why (a pak in a folder below `Paks`,
such as a mod's in `~mods`, which the game mounts too but the importer's
reader skips, may replace it: that is warned of too); being unsaved, it is
asked for again on the fighter's next import, which runs Tekken 7 hidden
again (and saves it once the mod is gone). The movesets are dumped all the
same, and the importer fails only on a file it reads, naming it; a preset
outfit whose files are missing is left out (its code is not listed, the
others keep theirs).

**The importer** (`tools/characters/`, Python with numpy and Pillow) reads
Tekken 7's pak files (version 3; every entry is flagged encrypted but
stored plain, but for the files above, read from the saved copies) and its
Unreal Engine 4.14 packages, the fighters' movesets
(.tkmvst, TKMovesets2's layout) and the installed TTT2 game. The model keeps the
donor's skeleton with the Tekken 7 joint positions, skins the
Tekken 7 meshes to it and bakes the costume's colours into BC1/BC3
textures of at most three mip levels. A colour is stored as the title's
shader needs it to show what the fighter's own game shows, by one rule for
each kind of material, measured on the fighters both games have or read from
the shaders. Skin (`convert/skin.py`): the title draws the 2.6th power of a
skin texture, so it holds that root of the colour Tekken 7 or 8 shows, which
its own skin material makes of a texture (hue, desaturation, a factor that
makes dark skins of light textures); its shine and shade come from the same
material's maps (`convert/skinmaps.py`). Tekken 7's hair (`convert/hair7.py`)
is mostly highlight, a metal's, which the title's hair has not: its base
colour goes through a curve with one level for dark hair and one for light,
its strands get the title's own contrast and its alpha clean clumps, cut
where Tekken 7 cuts it. No width across the strands, from 0.3 to 19 mm, varies
more than in TTT2's own hair (`EVEN`, the median of 80 of its textures):
Tekken 7's locks with dark lines between them were cords and wood there. Of a
head whose loose strands are finer than a pixel (Lidia, Azucena) they are
gathered to locks (`clumps`), or an alpha test shows them as rows of dots. A
hair dyed in several colours by a mask (Kunimitsu's
violet and crimson ends) or painted so from root to tip keeps them. Where a fighter's own game shows what no rule gives,
its definition says so (`GAIN` for a material, `GREY` for textures taken by
their brightness alone: Noctis's outfit is blue-grey where its textures are
mauve; `DEEP`, `SKIN_GAIN`).
The face's parts follow TTT2's own, for both games (`convert/eyes.py`,
`lashes.py`, `mouths.py`, `lids.py`, `face.py`): an eye's colours are baked
by its own game's shader and stored for TTT2's (which draws 2 x a light map x
the square of the texture), with TTT2's own shine, glint and light maps scaled
to its iris (an iris that glows in Tekken 8 is stored brighter, and the shadow
over it thinner); Tekken 8's shadow over the eye is TTT2's own such layer; its
eyebrows, a hundred strips of strands, are painted on a sheet of the skin
half a millimetre over it, as TTT2's are, and its lashes made as wide as
TTT2's (a definition's `lash_strength`: how dark), those under the eye
lighter; teeth and mouths take TTT2's brightness, and where one texture holds
both (Tekken 8, Noctis) teeth, tongue, gums and cheeks each do, by what the
mesh shows of them: a gum is the flesh within 7 mm of a tooth that looks the
way the tooth looks, as pale as TTT2's beside it and fading from there, and
what faces the teeth is cheek (`mouths._gums`; as dark as the cheeks, gums were
black triangles between the teeth); the lips' inner side, a part of the face's
skin, is drawn as dark as TTT2 paints it (`mouths.inner_lips`; in Tekken 8 it
has the skin's own colour). Without this a lamp behind the head, whose light
goes through the skin, made a large red or white wedge in the corner of an open
mouth; a strong one still shows there, as it does in TTT2's own mouths.
TTT2's face animations,
which are the donor's, set the face joints' absolute places and turns: each
is moved for the fighter's own joints (the eye's and the lids' stand at its
eyeball's centre), the lower lip goes with its own jaw joint, and the lids
turn by the share of a closing turn the donor's have, measured on both faces
by how much of the eyeball shows from the front. For that the upper lid's
skin is hung anew: its margin by what each place of it needs to meet the
lower lid in one turn, the skin over it less and less.
The mouth moves with the lines the fighter says: see Its mouth, above.
Tekken 7 simulates cloth (coats, robes, ribbons, headscarves) with APEX
clothing assets serialised after the mesh, whose physical mesh gives each
vertex how far the cloth may move from its skinned place; TTT2 has no cloth
simulation for fighters, only chains of spring bones (Lars's coat tails:
nine chains of six bones, angle limits, ellipsoid capsules round his legs,
links between neighbouring chains), so the importer makes the same from
each asset whose cloth hangs: chains rooted along the line the free part hangs
from (kept level: a point of it a row lower than its neighbours had all the
cloth below hang from it, `cloth._without_tongues`), bones at its mean every
15-20 cm down it, the drawn vertices skinned to two neighbouring chains, cloth
modelled flowing (ribbons, scarf tails) hung down, and capsules fitted to the
fighter's hips, legs and trunk. Where the mesh Tekken 7 draws is finer than
the one it simulates
(Noctis's jacket: 11,005 triangles on a sheet of 1,120), the drawn one comes in
and each of its vertices moves with its place on the sheet
(`tekken7/mesh.py`, `drawn`). The game tests the end of each link against the
capsules paired with it and moves one that is inside to the surface, along the
line from the capsule's middle; the cloth between two ends touches nothing.
So the thighs are 12% fuller than the leg, the knees have a capsule of their
own, and cloth hanging close before or behind the legs is pushed by capsules
whose middle lies beyond the leg: from the leg's own middle two chains slid
apart round it and it came through between them. Behind the legs each buttock
has one too, reaching further back the closer the cloth lies (`cloth.seats`:
Noctis's trousers came through his jacket in a high kick). Cloth that hangs wide of the
legs, or from a thigh, keeps the legs' own capsules (`cloth.close`): the
fuller ones blew Claudio's coat up. A jacket or skirt that ends in the upper
40% of the thighs (Akuma's, Josie's) is kept out only of what it rests on
(`cloth.short`): kept out of the thighs as a coat is, it stood off like a
plate. Of these a skirt (it ends below 30%) lies on the thighs with its top
links too: Josie's forward thigh stood through the side of hers. What lies on
cloth that only wobbles (Eliza's coat on her skirt) moves
with that cloth's skin weights, evened over 90 mm, 30 mm off it. Its lining
goes no further than the face it lies behind, and what is fastened on it (the
coat's two lowest buttons, no cloth of their own) goes with it
(`cloth._with_the_face`, `cloth._fastened`): the lining's upper edge came out
through the coat over them, a black hole in ray traced light.
Nothing keeps a swinging jacket out of the shirt under it: a definition's
`CLOTH_BACK` holds what lies under it back by so much (`cloth._held_back`:
Noctis's shirt, 15 mm), and its `CLOTH_LEGS` lets the jacket swing
out further, over thicker seats and thighs (his standing thigh in a high
kick), keeps the chest's ellipsoid from growing below the waist, and makes the
thighs thicker under a coat that hangs wide of them (his hooded one, Lidia's).
It can also say that a loose short shirt or skirt is a coat all the same
(Negan's, Chloe's), and how far off the thighs it rests (Negan's).
A coat swings from the hips' joint down however far its skin follows the chest
(Noctis's hooded one: to the upper third of the thighs), and a skirt sewn on at
the waist hangs from the hips, not from the chest that holds the cloth above it
(his king's jacket).
What hangs from the hips (a coat, a jacket, a skirt) the port moves itself, as
one sheet, because these springs can not do it. A link falls 15 mm a step and is
pulled 28 mm towards where it was modelled for each metre it is off, its end
alone is kept out, along the line from an ellipsoid's middle, and nothing holds
two chains together. With room for the legs in the ellipsoids Noctis's jacket
stood out round him like a bell: in his stance 58% of it leaned more than 25
degrees with nothing under it, 81 mm off his legs, where Tekken 7 models it 48
mm off. Every setting that let it hang let his thighs through (30 of them over
5,500 recorded steps). The title's own coats are cut wide and hang nearly
straight as modelled. `title/coat.h` is that sheet: its points are the chains'
joints, held together along, across and aslant (two chains only as far down as
cloth is drawn by both: not two tails, nor the panels beside a slit); it falls,
through air that goes 70% of the hips' way with them, is drawn back to its place
a little (without that, and with stretches across that give, a panel a kick
threw over its neighbour stayed there), a place that hangs as well (each link of
it turned from how it was modelled towards straight down, the looser the more:
to the modelled place the pull is stronger than the cloth's weight, and Eliza's
tails stood off slanting), takes some of the way of the body it lies on, goes no
further from its place than its own game lets it, and points of the cloth as it
is drawn, 34 mm apart, are kept 9 mm outside the body and its joints above the
floor (the title's own, +248 of the springs: the coat of one who lies there
spreads on it). The body is as thick as its skin and trousers are: for belly,
hips, thighs, shins and feet how far they reach from the bone, all round, at
twelve places along it, and one piece more half way between the thighs where a
skirt is skin there (Kazumi's). What is inside goes out on the side of the leg
where the cloth was modelled, turned with that leg, so a knee that comes up fast
lifts it; off a foot it goes the nearest way (the hem behind a heel was thrown
across it). On a fighter who stands still the cloth has to come to rest: two
stretches down a chain may bend to .8 of their length, or it can not lie round a
thigh and the two pull for ever; a point goes .8 of its way out in a round and
where it is drawn off its joints lags behind (its own push has just turned
them), the less the quicker he moves; what holds a joint makes it no quicker
than it fell; and a chain that goes to and fro without getting anywhere is held
back (`settle()`). Without these Leroy's panel on a raised thigh went 60 mm a
step to and fro. The importer writes all this after the title's own data in the spring
file, where the title does not look (`convert/coat.py`: the "COAT" block; the
title's entries stay in front of it, and a game built before it swings the coat
on them), also into each piece of an outfit, with its own bones' numbers
(`wardrobe.piece_springs`). `title/coats.cpp` takes the block in as the title
takes in the file (`sub_046AF344`), knows a coat on a fighter by its links'
numbers and lengths (clothes worn as pieces have theirs twice, the body's and
the piece's, whose numbers have the piece's slot in the top byte: only the
piece's are drawn, `coat::by_piece`), and in each 60th of a second
(`sub_03905360`) places its bones and leaves them out of the title's step. A
step takes 0.08 to 0.15 ms. One who is put in his place hangs there at once: the
title does it in one step out of standing still (456 mm onto the loading screen,
from another pose), where a hit moves the hips up to 640 mm out of motion. In
the same steps Noctis's jacket now has 19% in the air in his stance, 56 mm off,
and at most 3 cm2 come through it there, walking, crouching or dashing in 19 of
20 frames (before: 17 cm2 crouching, on average). Hair, scarves, capes from the
shoulders and sleeves stay the title's, and so does everything round wide
trousers (Geese's: cloth round each leg). Josie's belt cords come in as chains
of the same kind, one each (`chains.cords`: Tekken 7's own bones for them,
modelled straight out beside her spread legs, where they stood like sticks).
A tail that begins on other cloth (Eliza's, on her skirt) falls from where it
leaves it: its joints further up may not leave their place, and each of its
edges is of the chain its tip is of (`cloth._with_their_tips`: cut by the
nearest root, an edge stayed with the skirt or the other tail as a corner).
`TTT2_TRACE_COAT=1` logs the coats found, `TTT2_TEST_COAT=0` gives them back to
the title. Tests: `tests/coat_test.cpp`, `tools/characters/tests/test_coat.py`.
A round starts with the cloth at rest on its parent bones: the chains' rest is draped over the fighter's own standing
pose (its standing move's first frame), every link of cloth closed round a
leg turned out of the leg's capsules (an open coat's edges are left: the leg
passes through the opening). The chains may swing out up to 1.2 rad a link,
close on the legs 2.2 at the top and 0.25 below (as far as a thigh comes up in
a crouch; with 1.2 the link stopped inside it), and those draped off a leg no
further in than that rest. Chest and belly are fuller only for cloth hung from
them: a coat hung from the hips was thrown up by them (Katarina's). At a bent
elbow a wide sleeve's weights change over
as much length as the bend takes (`convert/creases.py`), or its rows pass each
other in the crook and show their unlit side.
TTT2 draws no body polygon from both sides, so the backs that show of cloth
Tekken 7 draws so are there as a polygon of their own (`convert/backs.py`):
turned round, without shine, their normals leaned down, because the select
screen's red and blue lamps behind a fighter shine through him into the folds.
The narrow edges of pleats are lit the same way (the back of one with its
inner sheet's normals, or it glows red where a pleat is pulled open: Geese),
the back of a free strip (a scarf's end) like its front. What lies folded
between the legs keeps its normals if it is no fold with the legs apart
(`backs.opened`: Akuma's trousers looked torn in a squat).
Stiff plates worn on the skin (a definition's `PLATES`: Gigas's armour) carry the skin under them along
(`convert/plates.py`), but for where it is sewn to something else.
An item that another item of the costume depends on (`DependencyItems`:
Noctis's trousers and boots, worn with his jacket) is worn too when the
definition says so (`DEPENDENCY_ITEMS`). A fighter's character effects are found by bare names its item
database lists, which the title expands to `<code>/alo/<name>.alo` with the
fighter's own code (each fighter's folder has its own copies of the effect
files and their textures): the importer copies the effect files an added
fighter uses (its donor's, and the closest of TTT2's own for its Tekken 7
effect ids) with their textures into the pack's `alo/` folder, which the
port serves under the fighter's code. Tekken 7 plays some moves' animations
as deltas over another (Akuma's forward and back jumps); TTT2 has no such
layers, so those moves become the donor's generic moves. Materials are classified by their Tekken 7 parent material
(skin, eyes, mouth, blended face layers, hair, cloth with or without holes),
a hair material's second pass (the same triangles) is left out, and a
definition lists only exceptions. The moveset keeps the donor's generic
and tag moves and converts the fighter's own: body animations are the same
in both games but for byte order; requirement and property ids, hitbox
codes and reactions are mapped through tables derived at import time by
aligning Heihachi's moveset in both games, and a Tekken 7 reaction whose
name the donor has is the donor's move unless the definition lists it in
`own_reactions` (six fighters' side-hit launch, `c_y00L` / `c_y00L_move`:
49 frames against 50). A tailspin the donor has (`sDw_screwR` / `sDw_screwL`)
is never listed: it stays Tekken Tag Tournament 2's own (85 frames, airborne
to frame 32; Tekken 7's run 95, to 39), which the bound system and the
balance were made for; projectiles (Kazumi's tiger
strikes) become TTT2 projectiles, which the same five properties spawn in
both games (limb, three offsets, the projectile); a summoned model (her
tiger, an actor of its own in Tekken 7) joins the skeleton as extra bones
with its meshes, its animations (decoded from Unreal's variable-key
compression) become part-3 animations and the moves that summon it play
them; mechanics TTT2 lacks (Rage
Arts and Drives, power crush armour, screws) are left out, and the moves
that bound are the definition's (Tekken 7's after the Tekken 7 Bound Mod):
they get TTT2's bound entry and Tag Assault twins.
Angel Jin transforms into TTT2's Jin and Devil Jin, and they into him, as
those two do into each other: the moves for it (the one that leaves, the one
that comes in, the reaction to its shock wave, and the entry hub's row) are in
no other TTT2 fighter's moveset, so the importer copies them with their clips
from the player's own Devil Jin (`convert/transformation.py`, asked for by the
definition's `transformation`), and a clip of the string Devil Jin does with
Jin, which the runtime makes the pair's Tag Throw of. The button is the
runtime's.
The donor's intros and win poses stay (their camera animations end the
intro and the win screen) and play the fighter's animations. A tag team's
win is played in parts the two movesets hand to each other (the winner's
pose, the partner's, both together), each part handing over with a move
property at the frame the donor's pose ended; an added fighter's pose is
several times longer, so the runtime ends its part at the hand-over, as
the donor's ended, and holds the hand-over until the move is left
(`title/win_pose.h`: handed over mid-pose, the answer came before the
winner waited for it and the win screen never ended). The win poses'
camera animations are the donor's too, made for the donor's pose: the
runtime moves each shot of one added fighter by as far as his head is from
where a man's head would stand over the pose's place, and turns a shot
that still looks past him until his head is inside the picture
(`title/win_shot.h`: the shot showed the floor the donor would have walked
to, or the fighter's legs at its edge; a pose that runs off is followed
as far as it goes, a stride a frame). The intros' camera animations are
two shots in one: the team, then from frame 150 of 360 on a close-up of the
one who speaks, made for a donor whose head stays within 5 cm of one place.
The importer therefore gives each intro an added fighter speaks in a camera
animation and a clip of its own (`convert/shots.py`, whose head says how):
the first shot is the donor's, the close-up keeps its lens, distance and slow
step and is led by the fighter's own face, whose whole way is known; the clip
lasts as long as the shot, its last frame held (the move after it is one for
all of the fighter's intros), turned as far as it takes for the face to be
seen and brought back where it ends metres off its place, so that the wall of
LEDs fills the picture and the ray traced light's lamps stand round it.
Cloth and weapons are not in that reckoning: a definition's `INTROS` turns a
pose or puts it farther from the partner (Kazumi's skirt front stood before
her face, Negan's bat reached the partner's).
Azazel and Gon, with a camera height of their own, keep the donor's animation,
which `title/fight_camera.cpp` scales as it plays. The command
list is converted from Tekken 7's (both games keep an MVLT
file of names, commands in nine languages and demos given as pad inputs).

A Tekken 8 fighter's animation on Tekken 8's character select screen
(`convert/select8.py`) becomes two moves at the end of his moveset, behind
every other, so that no number changes: `T8_select_l` for the left side of
the picture and `T8_select_r` for the right (Tekken 8's
`<code>_cha_select02` and `.._select02_2p`). The port's select screen looks
for them by name (`title/select_models.cpp`); no other move leads to them, and
a pack without them shows what other fighters show. They are Unreal
animations, not clips of the moveset's bank: `tekken8/ue5anim.py` reads
them, and they go through the same conversion as his moves' clips, measured
against the leg of the clip's own rig and with the soles brought to the
floor. The fighter looks along his own forward, which is to point against the
camera's view; the chest is turned off it on purpose, and he may walk. Where
the right side's clip is the left one mirrored but for some joints, the left
one is mirrored whole (Miary Zo: Tekken 8 plays only the face of the second,
whose left arm stands stiffly up). Each move is as long as its clip, hits nothing and ends in the stance (from the
clip's last pose, which Tekken 8 holds in a loop that is not imported).
Its properties start Tekken 8's fingers (0x82db, 0x82dc) and say his line
(0x82f9) at the frame Tekken 8 does: the line is a tone of its own behind the
shouts in his bank, as loud as the lines of his moves (`convert/voice.py`
`append_select`), one for each side of the screen, whose faces look different
ways (Its mouth, above). It is done for every Tekken 8 fighter who has both clips
(Azazel and Angel Jin have none), with no switch in a definition.

The voice is decoded from Tekken 7's Wwise banks (IMA ADPCM), re-encoded as
DSP ADPCM where the donor's banks use it, and laid out like the donor's
banks. The pictures: every layout with per-fighter labels gets the
fighter's beside Paul's (whole label animations copied), its Tekken 7
pictures scaled so that its face sits where the others' faces sit, cut to
the area theirs cover and laid in the frame and background they share; its
name is put together from letters cut out of the other fighters' name
pictures (the title's own lettering), with the shadow measured on them; the
costume chooser's picture is its Tekken 7 costume-slot picture cut out of its
grey panel and stood in the room the title's own pictures share.
Player 2's colours: TTT2 tints "colourable" cloth per player
from two palette entries per material; the fighter's cloth that changes
between his own game's 1P and 2P costumes is such a material, with colours
fitted to both costumes and placed in grid cells no other fighter uses (the
pack carries the colour grid and both palettes). The pack holds Namco's assets:
the importer refuses to write it inside this repository, and `.gitignore`
keeps the games' file types out.

Tekken 7's 2D fighters' gauges (Akuma's, Eliza's, Geese's; `GAUGE` in a definition,
`convert/gauge.py`, `title/gauge.cpp`): Tekken 7 keeps the gauge in its
executable, the moveset only tests it (requirement 629: at least `param`,
635: less) and changes it (0x81c2 adds its value: EX moves -500, supers
-1000), with 0x8228 (the move's attacks build none) and 0x8229 (the fighter
lights up). The converted moveset keeps them on the port's own ids:
requirements 190 and 191 (no TTT2 moveset uses them and sub_0404FF30 takes
them as false; ids above 642 would not do, as the cancel rows' loader
sub_040D2300 marks rows testing them as special ones, never tested for a
player) and properties 0x8220, 0x8222 and 0x8223 (TTT2's interpreter
passes over them). The runtime does what Tekken 7's executable does around
them: after each fighters' frame a fighter that lost health gains that
times 112% / 150% (Akuma's / anyone else's), its opponent 225% / 300%, of a
blocked attack's damage 37% / 50% and 75% / 100%; the gauge empties at a
match's start and carries over between rounds (the title's situation
set-up `sub_039C2DB0` keeps it for its round end, 26, its next round, 4
and 6, and a match won, 7; a match's first round, 1 and 3, Practice's 12
and 15 and the fighters' load, 23, empty it). In Practice, ULTIMATE
SETTINGS' FULL GAUGE (framedata's `kFullGauge`) fills every gauge at once
and, after a spend (0x8220 with a negative value, noted with the move in
play), again once the spender has been free (+1160 bit 0x100, latched: it
lights as a move can be left and need not stay lit in the stance) in
another move and its opponent is out of the reaction it was put in (+1152
bits 12-15 clear): no full sound then.
As it reaches its most from
below, Akuma's and Eliza's play Tekken 7's `SE_battle_spgauge_full` (its
gauge-full event's listener plays that common sound for them; no move
does): the importer appends it as one more item sound and writes its
number as the gauge line's seventh field, and the runtime plays it through
the title's item sound player `sub_077537D0`. The flash multiplies the
fighter's colour (sub_04E1A0FC) by yellow for a moment. The HUD is Tekken
7's, from its HUD movie (a Scaleform SWF, `tekken7/swf.py`): the importer
plays each clip's timeline and writes every frame's placed pictures into
the pack's `gauge/` (gauge.ini over gauge.nut), and the runtime shows the
clips Tekken 7's HUD code would for the gauge (a stock fills, every stock
full, the gauge spent) on the overlay's HUD layer, the slots' bars moved
along their masks, while the fighters' round phase (player +2048) is past
its intro. Each side's panel ends where its own life bar's frame ends
(the title's HUD size option, 0x107C9908, moves both) and rests a little
above the title's texts at the screen's bottom (Survival's `WINS: n`), in
Practice above the frame data panels' line; those panels go above it (its
box: where its resting pictures' texels cover at least half). The pictures shown only in the glow and lightning clips (Eliza's
bats and flares) are kept at half size, the sheet as BC3.
Geese's gauge holds three stocks and has Tekken 7's MAX mode: 1+2+3 spends
a stock and starts a timer (player +0xcd8: at most 720 frames, one less a
frame; requirement 176 tests it running, 0x82a9 adds to it) that his EX
moves need and shorten, his supers end, and while it runs he builds no
gauge; the port's ids are requirement 192 and property 0x8224. His HUD is
his own movie's (SW_UI_HUD_Rage_MRY, played as Tekken 7's SwfHUDMRYGauge
does): a power bar for the stock being filled with the stock count beside
it (the count's clip baked once per number), MAXIMUM when every stock is
full, the MAX timer's bar with MAXMODE while it runs; he is drawn in a
pulsing light blue (his colour multiplied, as the flash) until it ends.
While it runs it cannot be started again: Tekken 7 blocks 1+2+3 for a frame
with its countdown variable 9, which a definition maps to one of TTT2's
counted-down moveset variables (`MOVESET['countdown_variables']`, 9 -> 2
for him), and empties the buffered special input in an action-only row
before the MAX cancel dash's (`specialcancels.buffer_clear` keeps those
rows). His MAX f,d,d/f+1+2's second hit takes Tekken 7's screw entry after
its own lift, by Tekken 8's rule for a tornado after a lift (`MOVESET['lifted_screws']`:
the follow-up tests "opponent airborne" and a variable the lifting hit's
rows set), so it tailspins as there (Tekken 7's own air tailspin, `sDw_AIR_SPINL` /
`sDw_AIR_SPINR`, which no Tekken Tag Tournament 2 moveset has).
A super stops time for the opponent as it starts (Tekken 7's 0x828c, slow
motion: its value's low 16 bits the frames, with 0x828d, its fighter
immune; Double Reppuken 70 frames from its 8th, its hit at the 80th): the
importer writes it as property 0x8225, and the runtime skips the
opponent's own frame (`sub_0414FA10`, r3 the fighter: its move, animation
and inputs) and puts it back where it stopped after each battle frame (the
pushing and knockback run outside it), until the frames are over or a
fighter is hit. TTT2 has no hit stop to borrow (the move frames run on
through a hit), and without the stop the opponent recovered long before
the super's hit (1,2,1,2 into Double Reppuken no combo). Tekken 7 shows the
attacker meanwhile through camera animations of the fighter's own (0x8439
/ 0x843a); the port writes a close-up of its own into the render camera
after each battle frame (eye, target, up, view and view-projection: the
title draws from them), from the side the camera was on, turning and
closing in, and lets the title's camera take over when the stop ends.
A Tekken 7 projectile hits a fighter once: Raging Storm's, allowed 10
hits, deals its 43 once, while TTT2's deals its hits on every frame it
touches the opponent (six of them, 140 and more), so a 2D fighter's
projectiles get one hit. A projectile that hits more turns into the next
on its hit, link by link, in both games: its cancel list runs every
frame of its life, tests its own contact with a fighter (Tekken 7's 784
hit or blocked, 785 hit, 786 blocked; TTT2's 620, 621, 622: the
projectile hit this frame and the fighter's hit events), and a row with
option 0x40 turns it into another projectile (`moveset.PROJ_CONTACT`),
re-initialised from that row the next frame where it is, at the speed it
had: its hits, life and delay (both games; Tekken 7's links' own speeds
go unused). The links after the first have a delay of 7 frames (held
still, hitting no one), so the hits come 8 frames apart, each with its
own hit conditions: Shakunetsu Hadouken's three of 9 at 33, 41, 49 (the
burn, the lift, the knock-back), EX hadouken's two of 10. Not every
chain lands that way in TTT2: a link meets the victim of the one before
in an airborne reaction (Tekken 7's burns are airborne moves) and plays
its air entry, and TTT2's juggle arc carries that victim out of the held
next link's reach (Double Reppuken's and Messatsu Gou Hadou's five of 13
and 20 landed 2 of 5, EX Shakunetsu's third missed at 2 m). Their moves
are listed in the definition (`MOVESET['projectile_chains_at_once']`,
`moveset.PROJ_AT_ONCE`): such a chain is one projectile dealing its
links' hits on consecutive frames, its airborne hit conditions the last
link's (its last hit is what the opponent shows). Tekken 7's 787 and
788 have no TTT2 test: their rows (Double Reppuken's weaker chain, a
clash) stay out. TTT2 marks the turn by clearing the slot's fighter
(+64), which its initialisation takes for "in place", and leaves it
cleared: a link's hit sound of the fighter's own then faulted on a null
fighter. Tekken 7 keeps the owner, so `title/roster.cpp` gives an added
fighter's projectile its fighter back after that initialisation
(`sub_041CE5A8`), and the projectile's look (the effect riding on it,
`projectile_look_place`) goes on with the slot's new row when the old
row's cancel list names it.

The 2D fighters' sound effects (`convert/sounds.py`): Tekken 7 plays a move's
sound with 0x84c4 / 0x84c6 = bank << 24 | n, bank 15 being the common sound
manager's list (`BP_TekkenCommonSoundManager` BattleSysTones: 57
`mrx_hadou01_shot`, 71 `SE_battle_spgauge_start` an EX move's start, 72
`SE_battle_spcombo_start` a super's, 404 `se_mry_rep_shot`, ...), whose
events are in AkBankBattle.bnk or the fighter's own voice bank (Geese's);
a projectile's hit sound is its missile blueprint's (the AkAudioEvent it
names ending `_hit` / `_hit_flame`). The importer appends those the kept
moves use to the fighter's se_Chr (copies of the donor's item sound tone,
`itm_lar_03`; character.ini `sound_extra`), and the moves play them as item
sounds: 0x82f9 = 12 << 24 | 1 << 12 | n (kind 1: the player's own list,
which the runtime makes the donor's item sounds and then these), as does a
projectile row's hit sound (field 16). They play alongside the voice.
A projectile's look turns to the way the projectile flies (its place from
frame to frame; Tekken 7 turns its missile so), and before the projectile
has moved, to the way its row gives (its forward and up speeds): the
effect library gives a particle the emitter's frame when it spawns, and
the look's bodies (Akuma's egg, rings and swirls) spawn on its first frame,
so the air fireball's flew level along its path. An effect that starts with
a projectile thrown up or down (within 150 ms of it: the air fireball's
flash, which Tekken 7 sets on the throwing hand) turns whole about its
fighter's left to the projectile's path (atan2 of the row's up and forward
speeds, -52 degrees for Akuma's): left level, its orbs and wind went
straight up or straight back. Such a projectile ends where it meets the
floor (its frames left set to 1 once its lowest point is at the floor's
height, as Tekken 7's missiles end there; TTT2's flew on through it).

The 2D arcs (`convert/arcs.py`, `title/roster.cpp` "2D arcs"): Tekken 7
moves Akuma, Eliza, Geese and Noctis through the air by physics. Property
0x8226 starts an arc (take-off speed, gravity, horizontal speed), an air
move cancelled out of it (0x8227) continues it, and such a move holds its
last frame until the arc lands. The importer bakes the arcs of moves that
start on the ground into their animations (marked 0x822D), keeps 0x8226 on
air moves and turns 0x8227 into 0x822C; the runtime flies an air move with
the player's own height and vertical speed under the arc's gravity, holds
its ground_fall frame while airborne and goes to it at the touchdown. A
move whose speed rows (0x812A) slow its frames flies the arc in game frames,
as Tekken 7's does (Akuma's Demon Flip, 70 % from frame 5 to 25): its
heights are baked at those game times (`arcs.time()`), and an air move
cancelled out of it starts with that time's height and speed (`arc_time`).
Tekken 7 holds an arc still with 0x822b (no gravity, no height change, no
landing; the vertical speed kept): the importer writes it as 0x8252
(`ARC_HOLD`, which TTT2's interpreter passes over), a property of Eliza's
dive kicks, Akuma's jump d+3 and his Demon Flip's follow-ups (their first
8 to 11 frames) and the action of the jump rows into the air fireballs and
Shippukens. Those let go on their frame 17, after the throw at 16, by
Tekken 7's two action-only rows, rising (630) and falling (631), which the
importer joins into one row taking 0x8252 off and 0x8251 (`ARC_SCALE`:
vertical speed and gravity by A % and B %, rising 130 / 100, falling
100 / 80). A move's own 0x8226 keeps the hold while an arc is on (Geese's
Shippuken from a jump: held, then up), and starts an arc from none without
it; an arc a move starts out of a move with none starts where that move
left the player (Geese's f+1+2 into Shippuken), not 1.2 m up, where TTT2's
move change lifts a move of bitfield 0x40. An air special cancelled out of
a jump (Eliza's dive kicks, Akuma's air Tatsumaki) scales the arc as
Tekken 7's 0x822d does when its row is taken (rising 150 / 80, falling
100 / 40, or 60 from the neutral jump): the row runs 0x8251 with both ways'
scales (`specialcancels.restore_jump_specials`, for any fighter's moves with
such rows), and the air move takes the pair for the way the arc goes. A
jump attack lands quickly after a hit or a block and slowly after a whiff:
Tekken 7's requirement 49 is the contact held to the move's end, which the
importer keeps in a moveset variable that the hit's or the block's frame
sets, as it does for Tekken 8's 49.

## The launcher

`launcher/` is what players start: `ttt2-launcher`, shown as "Golden Fist
Launcher" ("Ultimate Launcher" up to 0.8.0), released as an AppImage and a
Windows `.exe`. Nothing derived from the game may be shipped, so the game
program is built on the player's PC from their own `.wua`, by the tools this
build uses and a C++ compiler: the AppImage's own, or the system's in a build
from source (the kit, below; on Windows Set Up
Game builds the project itself with a pinned LLVM-MinGW,
`launcher/windows/setup_game.py`).

- **The kit** (`launcher/builder`, target `ttt2_kit`: `<build>/launcher/kit`,
  installed as `<prefix>/lib/ttt2/kit`): `bin/ttt2-build`, `bin/cafe-recomp`,
  the headers the generated code includes, the runtime and `main.cpp` as
  `lib/libttt2_runtime.a` (the objects the ttt2 target links; they must be
  position-independent) with the archives it uses, `lib/generated_stub.o`,
  `kit.ini`, `VERSION` (the launcher's version and the commit) and
  `t7helper.exe` and `t8helper.exe` when MinGW is there. `kit.ini` holds the generated code's
  compile flags (the ttt2 build's own, `TTT2_GENERATED_OPTIONS`) and the
  link: the runtime archive whole (its imports must replace the generated
  weak defaults and its export registrations stay), then the other
  archives, then the system's libraries by soname, found on the player's PC
  through the loader's cache, so no development packages are needed (else
  in `LD_LIBRARY_PATH`, `LIBRARY_PATH` or the compiler's library path, with
  a run path to their folder). `needs` is the newest glibc and libstdc++
  versions the kit's programs need, for the messages. A kit is for the
  processor it was built on (`launcher/core/processor.h`): ARM64's has
  `native/oodle_helper`, an x86-64 program for the computer's translator
  (`ttt2char/tekken8/translated.py`), in place of `native/oodle.so`, and its
  `kit.ini` has `ordered`, the option the generated code is compiled with
  where the kernel cannot give the game program x86-64's memory order
  (`CAFE_ORDERED_MEMORY=1`; the archives are the same, and the runtime in
  them keeps the order for its own part: `cafe/guest.h`). The stub
  (`kit_stub.cmake`) defines empty what the runtime uses of the generated
  code (the tables of `cafe/generated.h`, no entries, and the `sub_*`
  functions it calls or hooks, by name only): the kit build links it with
  `kit.ini`'s lines and starts it before it writes them.
- **The AppImage's kit** has its own compiler and libraries, for systems
  that have neither (SteamOS, Fedora Atomic). `tools/linux/toolchain.sh`
  builds Clang and LLD as one program (the phone's LLVM, its version pinned
  in `tools/android/toolchain.sh`) with libc++, libunwind and compiler-rt,
  against Debian 12's glibc 2.36 (`tools/linux/debian.py`, packages pinned by
  SHA-256), and puts glibc's headers, start files and libraries beside them:
  a folder that works wherever it lies, since Clang looks for its sysroot and
  C++ library from its own place, and that holds no links (`clang++` and
  `ld.lld` are scripts that start `llvm` as these), for a `.tar.gz` unpacked
  on exFAT. That Clang is built twice, as distributions and LLVM build theirs:
  a first one with counters compiles files of the form cafe-recomp writes
  (`tools/linux/training.py` makes them up: random functions, nothing of the
  game's, so GitHub can do it too), and the second is optimised for those
  counts (PGO) and as one whole (ThinLTO). It is still for any x86-64 or ARM64
  processor, and only how fast it compiles changes. One made for another kind
  of processor than the PC's goes without the counts.
  `tools/linux/kit.sh` builds SDL 3 (with the
  launcher's options), shaderc, OpenSSL, zstd and zlib as archives with it,
  then `ttt2_kit` with `TTT2_LINUX_KIT` and `cmake/toolchain-linux-kit.cmake`.
  Its `kit.ini` names the compiler (`compiler`) and no `libraries`: the game
  program needs glibc 2.36 and `libvulkan.so.1` and nothing else, and libc++
  is hidden in it, as the graphics driver brings libstdc++ into the same
  process. `ttt2-build` takes that compiler whatever the PC has (`$CXX` too);
  `--compiler` or `$TTT2_COMPILER` names another, which compiles against the
  kit's C and C++ libraries (`chosen`) while the kit's links. The launcher's
  own build installs that kit as it is (`TTT2_READY_KIT`, `make_appimage.sh
  --kit`).
- **`ttt2-build check|install|update`** checks the game's
  `code/Tekken.rpx` (the v16 hash; the update over the base game, as
  `wua.cpp` reads it), the processor (x86-64-v3; on ARM64 any, and whether
  the kernel can switch x86-64's memory order on, asked in a child process
  with `PR_SET_MEM_MODEL`; `TTT2_MEMORY_ORDER=software` builds as if it
  could not), that cafe-recomp starts,
  a compiler (in a kit without its own: `--compiler`, `$CXX`, else `clang++`, `clang++-N`, `g++`,
  `g++-N`; one that says it is a compiler tried already is skipped, so each
  of ccache's links counts; each tried on a file that needs guaranteed tail
  calls and links C++ with libstdc++), the libraries, then the stub linked
  as the program will be and started with `--help`, so a C or C++ library
  older than the kit's or a missing library is named before the build, and
  memory and free space (the install folder's also for the work folder's
  copy of the program, when they share a file system). `check` without
  GAME runs only these checks of the PC. The hints name the distribution's
  install command, or on an image-based system (the launcher's rule) where
  it must come from instead. Then it extracts the RPX, runs cafe-recomp
  (0.54 GB of C++; the RPX goes once translated), compiles the files
  largest first, as many at a time as processors and memory allow (up to
  1.1 GB per file with Clang, 1.3 GB with GCC), links, and runs the new
  program's `--install GAME FOLDER` or `--update FOLDER`. About 2.5 minutes
  with Clang on 12 threads, 5 with GCC. It works in
  `$XDG_CACHE_HOME/ttt2/build/run-XXXXXX`, deleted afterwards (one left by
  a killed build is deleted by the next); SIGTERM stops the compilers and
  cleans up. `<folder>/.ttt2-build` names the kit version and the compiler
  (on ARM64 also the memory order it was built for):
  the launcher offers Update when its kit's version differs.
- **Progress**, one line each on stdout (anything else is log text):
  `@step <id> <text>` (check, extract, recompile, compile, link, copy,
  finish), `@progress <done> <total>` (compile: files; copy: bytes),
  `@folder <path>`, `@error <text>`, `@done`. With `TTT2_INSTALL_PROGRESS=1`
  (ttt2-build sets it) `ttt2 --install`/`--update` print `@folder`,
  `@progress` (at most ten a second) and `@error`.
- **The importer's side** (`tools/characters/launcher.py`): `status` is one
  JSON object, in about 0.1 s and without numpy, with what adding fighters
  needs (numpy and Pillow, and whether the launcher can download them for
  this Python: `get_python_packages.py`, PyPI's wheels pinned per processor
  and Python version in `ttt2char/python_packages.lock.json`, unpacked into
  `~/.local/share/ttt2/python/cp3XY`, which `ttt2char` puts on its path
  before site-packages; gamescope, pactl, each game's helper, a C
  compiler or the kit's prebuilt `native/*.so`, Steam, Tekken 7's folder or why it cannot be used and whether
  its files can be read (`readable`: what `shared/` needs even when it
  cannot run), Tekken 8's folder, whether it is the build its helper knows
  (`build_known`, read from the exe only while a fighter's own moveset is
  not saved) and why it cannot run hidden (`run_error`), the packs folder,
  and per fighter its game (`"game": "tekken8"`), its
  DLC's app id, whether it is added, whether its pack is outdated (an older
  importer's: the game skips it) or newer (a newer importer's: skipped too,
  and never replaced by this importer), whether the pack the game loads is
  to update (an older revision, or a Tekken 8 fighter's `stand_in` pack
  once its own moveset can be had) and whether its moveset is saved);
  `owned` asks Steam through the hidden helper which DLC fighters the
  account owns (Steam is never started). `import_character.py --progress`
  adds `@step dump|fighter|shared`, `@progress <done> <total>` (in the step
  `shared`, and in a fighter's with the part it is in, `reading`, `model`,
  `pictures`, `voice`, `moves`, `outfits` or `writing`, and in a long part
  which of how many: `@progress 310 820 outfits 2 4`; the launcher's bar
  moves through that fighter's share, never back), `@added`, `@stand-in` (a Tekken 8
  fighter added with Heihachi's moves, and why), `@removed`, `@skipped`,
  `@error` and `@done` lines (a game the packs there need for `shared/` and
  that is gone fails before anything is saved or written), and `--remove`
  deletes packs again (numpy only
  when what the packs left share is made again; not at all when only packs
  the game does not load go, as `shared/` never held them). A pack is made
  whole in a hidden folder beside its place (`.<code>.part`, `character.ini`
  last) that then replaces the fighter's earlier pack folder whole (nothing
  of an older pack stays), so a Cancel leaves no half pack; a pack folder
  that is a link is replaced where it leads only when that is empty or that
  fighter's pack, and an earlier pack left as `.<code>.old` by a write killed
  between its two renames is put back before anything is placed.
  `--no-shared` still remakes `shared/` for a fighter that was not in it.
  `--export FILE` and `--import FILE` (`ttt2char/fighterfile.py`, standard
  library only) write finished packs into one zip archive and put them in
  from it: `packs/<code>/<file>` and, last, `manifest.json` with each
  fighter's place, format, revision and every file's size and SHA-256. A
  file is refused before anything is written unless it holds exactly what
  its manifest lists, under names that stay in their pack's folder on every
  system; `keys/` and `shared/` are never in it, and `shared/` is made once
  at the end of an import. A fighter's step has the part `packing` or
  `unpacking`; an export ends with the step `finish` and `@folder <the file>`. `launcher.py file
  FILE` says who is in a file and who of them can be imported here. A fighter
  whose newer pack needs a game that cannot be used on this computer (gone,
  not readable, or Tekken 8 where its own x86-64 unpacking code cannot run)
  has `reexport` in `status`, never `update`. Steam from Flatpak or Snap is reported
  (`steam.sandbox`) with Tekken 7's folder, as not supported yet.
- **The program** (C++20 on SDL 3, the same on Linux and Windows; the GTK
  and the Tk window of 0.8.0 are gone) is made of layers:
  - `launcher/core`, without any toolkit: where things are (`paths`), the
    importer's status and the tasks' lines (`status`, `protocol`), processes
    (`subprocess`), the start (`startup`, `single_instance`, `payload`),
    releases and the AppImage (`release`, `appimage`), the PC's checks before
    an install (`system`, `distro`), `uninstall`, the game's own
    settings (`keymap`, `display`, and `game_ini`: game.ini's player name
    and language, each saved keeping the file's other lines, comments and
    keys; of a language given twice the later line, the one the game reads,
    takes the new code), and what is read from the player's own
    files as it runs: the game's menu sounds from the install's sound banks
    (`game_sounds`) and the added fighters' portraits from their packs
    (`game_art`).
  - `launcher/model`, without drawing, processes or a clock of its own: the
    facts (`facts.h`: all the launcher knows, as plain data), the rules on
    them (`rules.cpp`), the views made of both (`game_view.cpp`,
    `characters_view.cpp`, `settings.cpp`, `task.cpp`: every text, id and
    reason the player sees) and the controllers, which turn an element's id
    into a program to run or an effect for the app (`model.cpp`,
    `self_update.cpp`). What an OS has is in `Caps`; the rules are the same
    on both. `tests/golden` has what the GTK and the Tk launcher showed, case
    by case: `launcher_model_test` plays each case and compares, after the
    intended differences in its `INTENDED.md`.
  - `launcher/backend`: the model's programs run through core's processes,
    and Windows' answers read (`main.py --query`, below).
  - `launcher/ui`, the toolkit (it knows no screen of the launcher): boxes
    with stable ids laid out each frame, spatial focus, actions from the
    keyboard, the mouse and gamepads (the same press from two devices, as
    Steam's keyboard and pad report it, counts once), text (stb_truetype; the
    fonts are built in, the system's stand in for missing characters), SVG
    icons, the split stage, sounds and the borderless window. Every constant
    of the look is in `theme.h`.
  - `launcher/app`: the loop (`app.cpp`), the screens (`home.cpp`,
    `fighters.cpp`, `settings_screen.cpp`, the file browser `picker.cpp` and
    `browser.cpp`), what any OS is asked through SDL (`backend_sdl.cpp`) and
    each OS's side (`backend_linux.cpp`; `backend_windows.cpp` and
    `windows_app.cpp`). The crimson half lists what can be chosen, the blue
    half is about the focused item. A frame is drawn only when something
    changed or moves; the background's motion is at most 30 frames a second
    and stops after 20 s without input, without the window's focus, while
    the game runs and under Reduce motion. The checks before an install, the
    uninstall, the file browser's folders and the portraits run off the
    window's thread. `launcher.ini`, beside display.ini, has the
    launcher's own settings (sounds, reduce motion, button prompts, text
    size).
- **Its start** (`core/startup`, before SDL): `--version` and `--help` answer
  and end. `TTT2_LAUNCHER_AFTER=<pid>` names the launcher this one replaces,
  which is waited for (10 s; Windows 60 s). One launcher runs per user: a
  second start hands over its `.wua` and activation token and ends. Linux
  claims an abstract socket named after the app id and the user, asks an old
  GTK launcher on the session bus to show itself, and answers under that bus
  name for one started later (libdbus opened at run time); Windows has a
  mutex and a named pipe. The release `.exe` then unpacks its files (the
  project's, resource 100) into `%LOCALAPPDATA%\TTT2Ultimate\launcher`
  (`%PUBLIC%` or the system drive when that path is not ASCII), with their
  digest and paths in `local/launcher-files.txt`.
- **The pieces and the tasks** (Linux): the program finds the
  kit, the importer and Python beside it (`../lib/ttt2/kit`,
  `../share/ttt2/characters`, `../lib/ttt2/python/bin/python3`), else in
  the build and source trees it was built from (unless built with
  `TTT2_LAUNCHER_BUILD_TREE_PATHS=OFF`, as for the AppImage, whose program
  names no folder of the build machine), else `python3` in PATH, and
  passes the kit's `t7helper.exe` and `t8helper.exe` to the importer as
  `TTT2_T7HELPER` and `TTT2_T8HELPER`. Its characters have a part per game
  (the installed one first); neither game needs the other, but while one
  is gone with its fighters added (they need it for `shared/`), the other's
  adds are refused with a note, removing one of them alone is too, and
  **Remove All** (asked first) removes all of them at once. A Tekken 8
  fighter's Add needs Steam only when its moveset can be saved (its build
  known, it can run hidden); else it is added with Heihachi's moves as the
  importer does, and the part says why. It
  checks the processor, the compiler and free space before an install, to
  name what is missing with the distribution's install command (on an
  image-based system, by the builder's rule and words, where it must come
  from instead), and runs one task at a time (`core/subprocess`), reading
  its lines as they come, each in a process group of its own that gets
  SIGTERM if the launcher dies. Cancel sends SIGTERM to the program alone
  (it stops what it started in order: the importer closes the hidden
  Tekken 7 or Tekken 8), kills what is left of the group once it has ended, and the
  whole group with SIGKILL when it has not ended within 45 s. The game runs
  in a session of its own, its standard output and error in
  `$XDG_CACHE_HOME/ttt2/game.log` (made anew at each Play; a file, not a pipe,
  so that it can go on writing when the launcher is closed); when it stops
  with an error, its last lines that are not indented (a crash's registers
  and return addresses) or frame rate reports are shown with the exit code.
  It counts as running when any `/proc/<pid>/exe`
  is the install's program (also "(deleted)"), whoever started it, and
  Play, Update and Uninstall wait for it. Steam's last answer of the DLC
  owned is kept in `$XDG_CACHE_HOME/ttt2/dlc-owned.json`, shown at once
  and asked again in the background. The install's state is install.cpp's;
  `$XDG_CONFIG_HOME/ttt2/installing` is the launcher's note of an install
  it started that has not finished (the folder and the `.wua`, for
  Resume; the folder's bytes as `@folder` gives them). Uninstall deletes
  only what an install makes (the program, `icon.png`, `game/`, the
  markers, and of `.part` files only the program's and `.ttt2-build`'s)
  through file descriptors, never following a link or crossing into
  another file system and never while the game runs, then the folder if it
  is empty (and the link to it, when it is reached through one), the menu
  entry and the records when they are that folder's, the shader caches, the
  builder's work folder, Steam's DLC answer and the game's log;
  when asked, the saves the game wrote (`common/` and the 8-digit user
  folders, nothing else of a `TTT2_SAVE_DIR` folder) and the character
  packs (with the importer's hidden `.<code>.part` and `.<code>.old`
  folders and what was saved from Tekken 7 and Tekken 8 for them). The game's settings, `keyboard.ini` and `display.ini`, are
  kept (`~/.config/ttt2` goes only when it is left empty). A character
  whose pack is outdated shows "Older version", Remove
  and Add Again (Add All and Add All Owned add them again too, and their
  group's notes count them); a newer version's shows "Newer version" and
  Remove only; one to update shows "Update ready", Remove and Update (a
  note in its group counts them, with Update All; Add All leaves them,
  and an import of only such characters is called an update).
- **UPDATE** (`rules.cpp`'s `update_plan`, `model.cpp`'s chain): Home's one
  button for the launcher (a newer release), the game program (built again
  when another version of the launcher built it, and always after a new
  launcher) and the fighters to update that can be updated now; those that
  cannot are named with the reason. The parts run one after another; the
  new launcher goes on with the rest (`TTT2_LAUNCHER_CONTINUE=update`), Try
  Again goes on from the part that stopped. Play stays beside it, except
  for a game built by an older launcher, which this one's fighters need
  newer.
- **The AppImage's update** (`model/self_update.cpp`, `core/release`): the
  newest release asked of GitHub with curl or wget at the start and, once six
  hours old, when the window is focused; its AppImage downloaded beside this
  one, checked (size, GitHub's SHA-256, that it is an AppImage and that its
  `--version`, within 60 s, names the release) and renamed over it. The old
  one is kept as `.<name>.previous` until the new one drew its first frame,
  and put back when that one crashes or cannot open its window before.
- **Windows' side** (`launcher/windows`): Python run by the launcher, hidden,
  from the files folder's private Python. `main.py --worker
  setup|build|install|update|upgrade|import|remove|export|import-file|launcher|files|shaders` is
  one task (`--file` names the file of fighters of the two in the middle), its lines the protocol above (Set Up Game's and the game's
  Update's steps `tools`, `dependencies`, `tools` again, `source`,
  `generate`, `build` and `install`, More > Build's only `build`: each its
  share of the bar, the build most of it; the tools are got part by part,
  in bytes, and pip's and Ninja's counts are `@progress` lines; the bar
  never goes back, and an add's or remove's tools got first take a tenth
  of it), its log in the data folder's `logs`; `--query state|status|owned|main|file|release|check|save-settings`
  (`query.py`) answers one JSON line of facts with its `protocol`, which the
  model words (another protocol: the `.exe` puts its own files back, once). A
  task runs in a job that ends with the launcher; Cancel makes the worker's
  cancel file, and the job is ended after 45 s. The update workers are in no
  job and never killed. `launcher` (`self_update.py`) puts the newest
  release's `.exe` in place (the old one renamed to `<name>.old.exe`, which
  the new one deletes); `files` replaces a test build's files with its
  branch's newest commit's, refused when that changes the program built into
  the `.exe` or the answers' protocol. Without `--worker` or `--query` (the project ZIP's `Start Golden
  Fist Launcher.cmd`, old test builds) `main.py` builds the launcher with the
  compiler Set Up Game uses, into `%LOCALAPPDATA%\TTT2Ultimate\launcher-build`
  when its inputs changed, and starts it (`build_launcher.py`).
- **The processor on Windows**: the launcher asks it once as it starts (cpuid,
  and XCR0 for whether Windows keeps AVX's registers;
  `runtime/src/host/x86_features.h`, whose table of x86-64-v3's features Linux's
  check reads `/proc/cpuinfo` by too) and refuses, naming what is missing, every
  task that builds or runs the game program (`LauncherModel::processor_refused`),
  Set Up before it asks for the archive. A build there runs to its end, and
  then its checks stop with an illegal instruction (#185). A worker started
  without the launcher, and the project ZIP before its launcher's tools are
  downloaded, ask Windows instead (`setup_game.validate_processor`:
  `GetEnabledXStateFeatures`, and `IsProcessorFeaturePresent` for AVX2, which
  answers no on Windows before 10 2004 whatever the processor has and is not
  asked there). The game program asks the processor itself first thing in
  `main`, on every x86-64 system: it may have been built on another PC.
- **What launchers up to 0.8.0 rely on** when they update to a newer one, so
  it stays: a release tagged `v<version>` with one `x86_64` `.AppImage` and one
  `x86_64` `.exe` (they pass over the `aarch64` `.AppImage` beside them; an
  ARM64 launcher takes only that one); `--version` printing exactly `ttt2-launcher <version>`
  without a display; `TTT2_LAUNCHER_AFTER`; the `.exe` a 64-bit program with
  its files in the `TTT2PAY1` format (`core/payload.h`: the paths and bytes,
  then their size, count and SHA-256), `launcher/builder/CMakeLists.txt` among
  them naming `TTT2_LAUNCHER_VERSION`; for the test builds of then also
  `Start Ultimate Launcher.cmd` and `main.py` started without a worker; and
  the app id `io.github.petexy.TekkenTag2UltimateEdition` (the bus name, the
  menu entry, the icon).

**The importer's own programs** (`tools/linux/importer_tools.sh`, given to
`make_appimage.sh` with `--importer-tools`): `usr/lib/ttt2/python` (`find_python`
takes it before the system's) and `usr/lib/ttt2/tools/gamescope`, beside the
kit. `importer_environment` names that gamescope to the importer, and keeps
the player's `PYTHONPATH`, `PYTHONHOME` and own packages from that Python (no
other). gamescope has everything but the C and C++ runtimes built in and
shows none of it: it loads the system's Vulkan driver, which brings libraries
of the same names (libwayland-client, libxcb, libdrm) and must get the
system's. It finds nothing through the environment, so that what it starts,
Proton and the game, inherits nothing of the AppImage's. `gamescope.patch`
takes out what only its other backends use (libinput, libudev, libdecor),
lets it build with GCC 12's libstdc++, and has it find `gamescopereaper`
beside itself. Python's modules are compiled ahead (unchecked `.pyc` files:
the AppImage is read-only, and compiling them at each start took 0.45 s).

**The AppImage**: `launcher/appimage/make_appimage.sh --kit KIT --importer-tools TOOLS OUTPUT BUILD_DIR`
configures BUILD_DIR afresh (a folder of its own: it refuses another build
folder) for Release with Clang and Ninja, with
`TTT2_LAUNCHER_BUILD_TREE_PATHS=OFF`, without `TTT2_GENERATED_DIR` and
`TTT2_RPX`, and with `-ffile-prefix-map` so that the source paths the
runtime's messages name are relative; it builds `ttt2-launcher` (and
`ttt2_kit` without `--kit`), installs it with the kit with `cmake --install --prefix AppDir/usr --strip`,
refuses an AppDir holding anything but the launcher, the kit, the importer's
scripts and C sources (and checks that what a Tekken 8 import needs is there), the desktop entry, the icon and
the license texts of what is built in, `usr/share/licenses/ttt2-launcher` (nothing of the game, no tests, no
Python caches; each text `release_checks.sh` lists must be there), adds `AppRun` (it only starts `usr/bin/ttt2-launcher`: no
`LD_LIBRARY_PATH`, as the compiler, Python, gamescope, Proton and the game
it starts must not load anything of the AppImage), the desktop entry, the
icon and `.DirIcon` at the AppDir's root, and packs it as zstd squashfs
behind the AppImage type 2 runtime (downloaded once to `--runtime-cache DIR`,
`$TTT2_APPIMAGE_CACHE` or `BUILD_DIR/appimage-cache`, and checked by its
SHA-256 and to be an ELF program for the processor; the runtime reads a
file back before the image is put
in place). Its programs are linked with LLD: GNU ld copies the ISA level the
system's `Scrt1.o` is marked with into every program, and on a system built
for its own processor (CachyOS's znver4 packages) that is x86-64-v4, which
glibc refuses to start on a processor without AVX-512 ("CPU ISA level is
lower than required", a Steam Deck's Zen 2); LLD writes none, and the script
refuses an AppDir with any file marked above the baseline. Nor may any
file hold an AVX-512 instruction: such a system's own static libraries are
compiled for its processor (the kit's programs once linked CachyOS's
x86-64-v4 `libstdc++.a` and `libgcc_eh.a`, and a Steam Deck stopped them at
start-up with SIGILL, "exit code 132"), so without `--kit` the kit's
programs use the system's libstdc++, like the launcher. (`kit.sh`'s kit
holds nothing of that system. Its OpenSSL has AVX-512 code that only a
processor with it runs, so it is left out of this check.) On ARM64 the check is instead that
every segment is aligned to 64 KiB, the largest page a kernel there may
have: a program linked for 4 KiB pages does not start on Asahi Linux's
16 KiB ones. cafe-recomp is C++23: GCC 16's
libstdc++ declares `std::format`'s code an extern template only in C++20,
which made C++20 programs need GCC 16's libstdc++. The launcher has SDL 3
built in (`TTT2_LAUNCHER_SDL=static`: `third_party/SDL` at its pinned
revision, `cmake/LauncherSDL.cmake`; its display and sound libraries are
opened at run time) and may need no library but the C and C++ runtimes'; a
header made from this system's glibc (`cmake/GlibcFloor.cmake`) binds its
calls to versions up to 2.39. The script refuses (`release_checks.sh`)
any of the programs, and the game program as the kit links it
(`kit_check`), that needs a newer glibc or libstdc++ than Ubuntu 24.04 has
(2.39, GCC 14's), or a library the launcher must not need, and a launcher
whose `--version`, without a display, is not `ttt2-launcher <version>`. With
`--kit` the kit's programs need glibc 2.36 and nothing else, the game program
`libvulkan.so.1` too, which `kit.sh` checks. Without it the game program needs
glibc 2.38 and GCC 13.2's libstdc++ (`kit.ini`'s `needs`), and the
kit's programs libstdc++ (as the launcher), libcrypto 3, zstd and zlib,
which such distributions all have. (GCC 16's libstdc++ exports std::string's C++20 members, so a
call to one that is not inlined makes a program need it: `install.cpp`
calls string_view's.)

**The Windows `.exe`**: `launcher/windows/make_launcher_exe.py OUTPUT`
cross-builds the same program with MinGW-w64 (`TTT2_LAUNCHER_ONLY`, SDL 3
built in, no time stamp) with Git's tracked files (it refuses uncommitted
changes), its branch and commit named among them, as resource 100: the same
commit makes the same bytes. One made on a branch other than main is a test
build, whose files update from that branch. The README's pictures
(`docs/images/`) stay out of both (`self_update.NOT_PACKED`): GitHub's page
shows them, a player's launcher folder does without them.

## Giant fighters: Azazel from Tekken 8

The Tekken 8 import of Azazel (Tekken 8 code `got`, roster id 32, pack `aza`, slot 22). He is a Tekken 8 boss: no
command list, no bust, full-body or costume picture, a 4.2 m body and boss properties on normal buttons. These notes
record what his port needed, for later fighters.

### Giant fighters (reusable for any fighter much taller than a man)

* `character.ini camera = H` (definition `CAMERA`, mm from his feet's spheres to his top) drives
  `runtime/src/title/fight_camera.cpp`: the 2-character camera (sub_05FC085C) and focus (sub_05FB6FEC) frame him whole
  with a side margin of 0.65 H from the middle of his spheres; camera animations (sub_05FBE5B4: intros, win poses,
  move cameras) are anchored at his head (a man's head at 1.62 m mapped on his highest sphere, scaled by the body
  size) and turned to his head when they look more than 11.5 degrees away; a launched man is kept under the health
  bars (85% of the picture's height); the KO slow motion (replay camera sub_060B44E4) and the throw camera's view step
  (sub_06130C84, where its 10 m limit is applied) are contained the same way; the round call ("ROUND 1", "READY",
  "FIGHT": the win camera in its states 0x11 to 0x13, sub_061A9D34) comes round the fighters at the fight camera's
  distance but looks at its own point at a man's height, so its shot goes up by what the fight camera went up
  (`title/round_call.h`; a call that opens from above keeps the title's own way down and rises only at its end: a
  metre higher it went through a hall's gallery; it comes down level with its point, so it comes down to the fight
  camera's tilt instead, slowing all the way (`from_above()`: the picture tilted 1.7 degrees in one frame when the
  round began, and a straight ramp of the lift halved the eye's speed in one frame). The call's
  state is the win camera's counter +440 mod 3 (sub_061AAA8C: 1 round the side 0x11, 2 = 0x13, 0 from above 0x12);
  0x11 and 0x13 end on the fight camera's tilt by themselves; the 2-character camera's lead for a rising fighter counts
  a rise from its second frame (his spheres take the round's stance a frame after the round places him, 0.33 m up:
  read as a rise it sent the call's second frame 2.5 m out), and on the frame the title puts him in a new place (a
  round's start) the camera takes his place for his body's middle (his spheres still where he was knocked out took
  the call's first frame of round 2 out to the 15 m limit). Matches without a giant are identical
  frame for frame (camera, bodies, pushes, hits) to the runtime without the hook.
* `character.ini body = S` (definition `BODY`) drives `runtime/src/title/giant_body.cpp`: player+1652 is the Mushroom
  Battle size (it scales the model too, so never write it for an added giant). The hurt-sphere code (sub_03D6B9F4) and
  push-sphere code (sub_03D6B544) multiply radii by it; giant_body multiplies his 14 hurt and 8 push spheres by S
  after the title sized them, and takes 600 (S - 1) off a man's body gap to him (sub_03AD994C: throw requirements 3..9
  need their reach to be at least that gap). Mushroom Battle also adds 500 mm x (attacker size - victim size) to hit
  lines (sub_039C0460 in the hit test sub_039C0508): not used, his grabs connect from his own boxes.
* Throws of a fighter whose skeleton is scaled (1.8): the game places both fighters' hips at 1.8 x channel 0 across
  the floor and F x channel 1 + 60 in height, F depending on the victim (1.196 Bob, 1.192 Kuma, 1.120 Xiaoyu).
  `MOVESET 'victim_ground'` + `'throw_height'` (convert/moveset.py THROW_PAIRS8) divide the victims' floor paths by
  the scale and fit the heights, so the man is in his hand.
* Tekken 8 throws slower than the donor's grab keep their own frames (THROW_LATE8 in contact_unseen).

### Moves and data

* Tekken 8 hit boxes with radii become TTT2 points: big spheres (a 10 m wave, a 4 m disc) go through THROWN as
  projectiles (shape 2 -> cylinder); THROWN `ends_on_hit` moves a move's own-hit rows first, because TTT2 sets the
  owner's projectile-hit flag (+1152 0x200000, requirement 46) a frame after Tekken 8 sees it.
* Requirement 51 (whiff) is decided by the melee hit test at the last active frame, before a projectile hits.
* Requirements 35/36 measure the same floor distance between the fighters' origins in both games (1:1).
* A move's state word (vuln: 0x10 guards highs and mids standing, 0x8 lows crouching; the same bits in both games,
  player +452 holds them in game) decides what is guarded while it plays. Tekken 8 walks, dashes and back-steps him in
  a boss state, 0xe81a in its low bits, both guards on: moving forward he blocked everything without even a guard
  reaction. The converter gives those moves an ordinary fighter's state (convert/moveset.py vuln8: forward 0x842,
  back 0x1052).
* A fighter without a Tekken 8 command list gets one from its converted moveset (convert/movelist_rows.py) with
  names the definition writes (`COMMANDS`).
* Beams: Tekken 8 0x8262/0x8263/0x8264 have no TTT2 counterpart; a TTT2 laser (0x8145/0x8146/0x8147) needs its .alo
  meshes copied with it (TEKKEN8 `beam_look`).
* Tekken 8 effect systems can draw wrong in TTT2 (flat opaque planes, mesh scales growing to 75, dark discs seen
  edge-on): judge every effect move whole from full-size frames and tune per definition (TEKKEN8_EFFECT_TUNE).

### Polish: pillars, tail, b+1 and 4

* His crystal pillars (1, d+3+4) were invisible for three reasons: measured effects ignored a projectile look's `at`
  position (they sat inside his body); an effect mesh with a character material (`M_EF_CH_ITM*`) read as an effect
  material turns brightness into opacity (a faint ghost: role `solid`, opaque in the body-crystal colours with baked
  light); and the runtime turns any effect spawned on the frame a projectile is thrown to that projectile's path
  (roster.cpp effect_pitch), so a straight-up projectile laid the pillar on its back in the air
  (TEKKEN8_EFFECT_TUNE `'pitched'` converts the look counter-turned).
* A Tekken 8 effect that seems to shatter at its end is usually its material's dissolve: a noise texture in one of the
  mesh's UV sets, `Edge` and `EdgeCol` for a glowing band, driven by the emitter's dynamic parameter (threshold
  1 + clip - dynamic). TTT2's effect models cannot cut (they ignore the alpha test and texture frames), so role `cut`
  bakes the cut as one copy of the mesh per frame, each with its own cut texture and one frame of alpha.
* Tail attacks hit from WEAPONS points on the tail's own spring bones (tip and middle), so they land where the drawn
  tail touches; a hit joint at the hips makes a line under the floor.
* Grabs that should take only a hit or counter hit (b+1, as Jinpachi's): move_overrides `hit_grab` gates the grab half
  on requirement 46 and gives the guard a normal block reaction.
* His 4 rows went to the All Direction Attack (a boss charge) before the mid kick his Tekken 6 4 is; dropping the
  charge's rows makes 4 that kick from Tekken 8 data alone.
* Tekken 8 gives the boss no crouch (his stance's alias 2 is the stance itself; holding down does nothing, down + a
  button are his attacks), so lows from neutral could not be guarded. move_overrides `stance_crouch` gives his stance,
  walks and dashes the donor stance's crouch group with the donor's crouch starts swapped for his own Tekken 8 ones,
  and the crouch those lead to his stance's down + button rows first.

## Running the port

`build/ttt2 "<path>/TEKKEN TAG 2 Wii U EDITION (EU).wua"` reads the
executable and all assets from the archive in place (a directory with
code/, content/, meta/ also works). Reading through the archive costs
nothing measurable in play (`TTT2_TRACE_FS=1`): a fight reads ~0.5 MB of
music per 10 s (0.3 ms), loading a stage ~95 MB (0.5 s from a hard disk,
mostly seeks).

`ttt2 --install [GAME [FOLDER]] [--no-launcher]` (`install.cpp`) installs
the port like other programs: the game's `.wua` and the install folder
come from the desktop's file dialogs (SDL3, the XDG desktop portal; they
may open behind the active window, see the taskbar), from a terminal
prompt when there are none, or from the arguments. A chosen folder that
is empty, new or an earlier install is the install folder; any other gets
a "Tekken Tag Tournament 2" folder inside. The game is checked against
the RPX hash the port was generated from before anything is copied, and
against the free space. The install folder gets `game/` (code/,
content/, meta/; 15.9 GB, ~4 minutes from a hard disk), the executable
named "Tekken Tag Tournament 2" (what users see; `ttt2` stays the build's name),
`icon.png` (meta/iconTex.tga) and `.ttt2-install`, written last;
`$XDG_CONFIG_HOME/ttt2/installed` names the folder, and
`$XDG_DATA_HOME/applications/ttt2.desktop` puts it in the application menu
(the window's Wayland app id is `ttt2`, so it gets that entry's icon). Files
are copied through `<name>.part` and renamed when complete, so an
interrupted install resumes; files already there are kept, so a file
replaced for a mod survives installing again (deleting one restores it).
`ttt2` without arguments runs the game next to the executable or, failing
that, the recorded install; `ttt2 --update [FOLDER]` copies a rebuilt
executable into the install. Saves go to `$TTT2_SAVE_DIR`, default
`~/.local/share/ttt2/save`. The OS layer is in `runtime/src/os/`; each OS
function is plain C++ registered with `CAFE_EXPORT(module, name, fn)`, and
anything not implemented stops with the function's name and a guest
backtrace. Iterating on the runtime rebuilds and relinks in ~2 s.

The window shows the TV image (F11 toggles fullscreen; display.ini, below,
says how it starts). Keyboard, by default: W/A/S/D the D-pad up, left,
down, right; face buttons by place, I top (the Wii U's X), J left (Y), K
bottom (B), L right (A); H/`;` L/R, U/O ZL/ZR, Enter +, Backspace −, Home
HOME, the arrows the left stick; SDL gamepads map by button position. The
mouse is the GamePad's touch screen in CUSTOMIZE > PAINT only (above). Keys
are SDL scancodes (USB HID usages: a key's place on the keyboard, whatever
its layout prints on it), taken from `$XDG_CONFIG_HOME/ttt2/keyboard.ini`
(`~/.config` when the variable is unset or not absolute) by
`runtime/src/host/keymap.cpp`. The launcher's Settings write that file
whole (a temporary file renamed over it); by hand it is one `input = key`
per line, the inputs `dpad_up`, `dpad_down`, `dpad_left`, `dpad_right`,
`face_top`, `face_bottom`, `face_left`, `face_right` (X, B, Y and A, by
place), `l`, `r`, `zl`, `zr`, `stick_up`, `stick_down`, `stick_left`,
`stick_right`, `plus`, `minus` and `home`. A key is a decimal scancode
(4 to 511) or SDL's name for one
(`SDL_GetScancodeFromName`, in any case: `Z`, `Return`, `Left Shift`, `Menu`).
Digits are always a scancode: the digit keys only as numbers (the 1 key is
30, the 5 key 34), and `5` is the B key. `#` starts a comment at the start
of a line or after a space (also a tab, `\r`, `\v` or `\f`, which count as
spaces), so SDL's `#` and `Keypad #` must be given as numbers, 50 and 204. Unknown inputs, bad keys and the
reserved F11, Escape and GUI keys are left out with a warning, keeping that
input's default; of an input given twice the later line counts, and one key
on two inputs presses both. The window's loop stats the file about once a
second and reads it again when it changed (another inode, size or time), so
keys changed in the launcher apply while the game runs; each read logs
`ttt2: keyboard: <n> of 19 keys from <file>` (or `keyboard: defaults (no
<file>)`); only a regular file of at most 64 KiB is read. Keys typed by a
Steam controller's keyboard device are ignored (Steam types Enter for its A,
which would be +), and F11 held toggles fullscreen once. The launcher reads
the file as the game does (it knows all of SDL's key names, and shows a key
it cannot take from the keyboard by SDL's name or its number); where the
file gives one key to two inputs, which it cannot show, its Settings'
Keyboard section says so, gives each input a key of its own and saves that when a key is
chosen or Restore Defaults pressed. There a key is taken when pressed, but
Ctrl, Shift and Alt alone only once let go (with another key they are a
shortcut, which stops choosing), Escape, a pad's button, a click or ten
seconds leave it as it was, and the keys' labels follow the keyboard's layout
(`SDL_GetKeyFromScancode`). Saving writes through a link to where it leads, keeping that
file's mode.

**Players** (`host/window.cpp`, `os/input.cpp`, `title/controllers.cpp`).
The title takes one player's input from the controller that pressed + on
its title screen (a Pro Controller cannot move the menus the GamePad
opened), so the keyboard and every gamepad drive the GamePad, as one
player's, everywhere but in the modes for several players. Those (VS
Battle, Team Battle, Pair Play) begin on a player entry screen ("Press the
controller's +"), which the title builds for the Wii U's GamePad, Pro
Controllers and Wii Remotes. There the first device to press + takes the
GamePad and every other one that presses + the next Pro Controller, and
each player drives only their own; devices that have not pressed + drive
the GamePad until it is taken. The title offers VS Battle and Pair Play
only while a controller other than the GamePad is connected, so each
device beyond the first (the keyboard counts) keeps a Pro Controller
connected, idle until a device takes it. Every offline mode loads the screen's
layouts (data007 794FFCD9 and FA2AD1D0) as it starts, which begins a
session; the mode manager (`*(*(*0x10872CB8 + 228) + 228)`, its kind at
+444) tells the rest. VS Battle shows the screen inside its mode (kind 9);
Team Battle and Pair Play show it with no mode, and start theirs (14, and
0 as Arcade) once the players have joined; the other modes start at once
(Arcade 0, Practice 4 and 5, Survival 10, Time Attack 11, Ghost Battle 12)
with no one joined, which ends the session. When the menus are back (kind
6) every device drives the GamePad again and the Pro Controllers
disconnect. A press of + by a second device within 100 ms of one that took
a controller takes none (a controller that shows as two devices, as beside
Steam's virtual gamepad). The title reads
the Pro Controllers with `KPADReadEx` (`KPADStatus`, 0xF0 bytes: the
extension's kind at 0x5C, 0x1F for a Pro Controller, which it counts as
device kind 14; WPAD's data format at 0x5F, 22; the buttons by WPAD's
Pro Controller bits from 0x60, the sticks from 0x6C); a Pro Controller just
connected shows no buttons for three reads, so that the title has seen it
connect before the + that connected it (held for four reads after). Its
WPAD calls (`WPADRead`, `WPADProbe`) belong to an older library of the
title's (core Wii Remote, Nunchuk and Classic Controller only) that
nothing runs.

**Handhelds' pads** (`host/valve_hid.*`, Linux). Some handheld systems
(InputPlumber's controller type "Steam Deck") show their built-in pad only
as an emulated Steam Deck HID device with a product id of their own, which
SDL does not open. The port reads such Valve hidraw nodes itself (kept once
they send the Deck's state report, none while Steam's virtual gamepad
stands in or SDL's ignore lists name them): in the game each is a device of
its own, buttons by position, and in the launcher a virtual gamepad of
SDL's. It counts as a device from its first press on, so an idle built-in
pad keeps no Pro Controller connected (VS Battle and Pair Play stay off for
a player alone).

How the game starts comes from `$XDG_CONFIG_HOME/ttt2/display.ini` (the
same folder rule), read once by `open_window` before the window is made
(`runtime/src/host/display_settings.cpp`, without SDL: the launcher builds
the same file into its core, so what its Settings write is what the game
reads), so a change made there applies at the next start; [the game's own
Options](#graphics-settings-in-the-games-options) write it too and change the
running game. It is one `name = value`
per line, `#` starting a comment as in keyboard.ini: `fullscreen = yes` or
`no` (default no; fullscreen keeps the desktop's mode), `resolution =
auto`, `640x360`, `854x480`, `960x540`, `1280x720`, `1920x1080`,
`2560x1440`, `3840x2160` or `5120x2880` (the render scale 0.5, 2/3, 0.75,
1, 1.5, 2, 3 or 4; default auto, the scale that covers the primary
display's height in pixels; the launcher lists them all on computers,
and Automatic, 640x360, 960x540 and 1280x720 to 2560x1440 on Android) and
`upscaler = off`, `bilinear`, `gsr1`, `gsr2`, `fsr3` or `fsr4` (default off: the
game shows what it draws; on, a smooth stretch, Snapdragon GSR 1 or 2, or AMD's
FidelityFX Super Resolution makes the picture at `upscale_to`'s size from the
one drawn at `resolution`; FSR on computers only, Android reads it as off) and `upscale_to = auto`, `1280x720`, `1920x1080`,
`2560x1440`, `3840x2160` or `5120x2880` (default auto: the display's
height over 720 exactly, so 1.5 on 1080p; with the upscaler on,
`resolution = auto` is half of it and the game never draws larger than it
shows; the window takes this size) and `sharpness = 0` to `100` (percent,
default 50: FSR's RCAS sharpening, 0 none; the other upscalers do not read it) and `frame_rate = 60`, `120`,
`180` or `240` (default 60; Android 120, and a higher one reads as 120
there: frames shown a second, fitted to the primary display or the one the
window opens on, whichever is faster, by `display::fitted_rate`) with
`interpolation = yes` or `no` beside it (what versions before 0.11.0 have
in its place: written yes above 60, read as 120 or 60 only where there is
no `frame_rate`, so a choice saved before stays) and `extra_frames = drawn` or `fsr` (default drawn: the frames
between are the title's drawn again; fsr: AMD FSR 3 frame generation makes them,
computers only) and `input_delay = yes` or `no` (default no: fighters act on
a button in the frame the game reads it; yes: two frames later, as the Wii
U game does; see [Input delay](#input-delay)), `async_shaders = yes` or
`no` (default no; yes: shaders compile in the background and what is seen
for the first time may appear a few frames late) and `precompile_shaders =
yes` or `no` (default yes: the launcher runs `ttt2 --precompile`
before it starts the game) and `picture = fill` or `16:9` (default fill:
[the picture fills a screen of another shape](#the-pictures-shape-no-black-bars))
and `fighter_detail = reduced`, `standard` or `improved` (default standard, on Android reduced; `full`, standard's name up to 0.11.0, is read too:
the added fighters' detail, under [Added fighters](#added-fighters)) and
`deep_snow = yes` or `no` (default yes, on Android no: [Arctic Dream's deep
snow](#arctic-dreams-deep-snow); the launcher's Android Graphics turn it on
at High only), `select_models = yes` or `no` (default yes: [fighters as models
on the select screen](#fighters-as-models-on-the-select-screen)), `dlss5 = on` or `off` (default off: [DLSS 5](#dlss-5)) and `ray_tracing = off`, `low` or `high` (default
off: [traced light](#traced-light-experimental-off)). `--dlss5-check` answers for both: `rays` is 1 where the card has all
the light needs (`vk::ray_light_lacks`), else 0 with the first thing missing in `rays_lack`; the launcher greys its Ray
tracing row with it (`Caps::ray_tracing`: Windows and Linux on x86-64, and Android; `ray_tracing_row` in
`launcher/model/settings.cpp`). The Android app has no game program to run for an answer: its GPU check asks each driver
the same list of needs (`gpu/vulkan/ray_needs.h`, the one the game asks) and writes "Ray tracing on DEVICE: yes" or "...:
no, it lacks WHAT" for each; the launcher reads the line of the driver the game takes (`gpu_report_answer` in
`launcher/model/facts.cpp`) and has the check run again when its report is from another version of the app or of another
choice of driver (`gpu_report_current`). Only a game of this launcher's build is taken to know the setting, as on
computers. The launcher's Android Graphics leave it as it is.
<a id="dlss-5"></a>**DLSS 5.** `dlss5 = on` (default off; computers only) turns neural rendering on, on x86-64 Linux and
Windows with RDNA 4 (AMD Radeon RX 9000 series). Nothing of it is in this repository or a release but our plugin's source
(`plugins/nr`): the launcher builds that on the player's PC from DLSSNR-AMD's source (MIT), which it fetches, and has
the network's model files made from the player's own `nvngx_dlssnr.dll`. The folder is `$XDG_DATA_HOME/ttt2/dlss5`,
`%LOCALAPPDATA%\TTT2Ultimate\dlss5` on Windows (`TTT2_DLSS5_DIR` for another): the plugin, `root/` (SPIR-V, tables),
`model/`, and `dlss5.json` with the plugin's interface version and every file's size and SHA-256. `gpu/dlss5.h` checks, in
this order: the card (vendor and architecture by PCI's numbers and the name, before the driver is asked for anything of
the network's), the driver's version (AMD Software 25.10.2, Mesa 26.2), its extensions; no `starting.txt`; the
manifest and the files. `starting.txt` is written before the plugin is loaded and removed after 300 frames the GPU has
finished, at a normal end, and when DLSS 5 goes off for a reason: found at a start, the start before crashed, and DLSS 5
stays off until the launcher (or the player) deletes the file. Whatever fails, the game runs without it and says why in
one line, `ttt2: dlss5: off: ...`. `ttt2 --dlss5-check` prints card, driver, reason and the folder's state as one line of
JSON, for the launcher; `ttt2 --dlss5-prepare` makes the network once without the game, so that the driver's compiling of
its shaders (15 to 30 s with Mesa on Linux, 70 s for the Windows ones with Mesa under Wine; not measured with AMD's driver)
does not hold up the first start. While it is on: without an upscaler FSR 3 runs at the drawn size, for the edges; extra
frames only generated (`extra_frames = fsr`), with drawn ones chosen 60 a second. The game's Options turn it off and on
in a run that started with it (`nr_set_[kOn]`, the test panel's switch); turned on in another run it waits for the next
start, as the device has to be made for it. The launcher's side
(`tools/characters/get_dlss5.py`, `ttt2char/dlss5.py`; on Windows `setup_game.py`'s `get_dlss5`, worker `dlss5`) pins
the engine's archive, glslang, the two DLL versions and the network's files in `ttt2char/dlss5.lock.json`; `recipe` in
`dlss5.json`, the SHA-256 of that file and the plugin's sources, tells the launcher when to offer Update Neural Rendering.
Remove Neural Rendering and Remove FSR 4 delete it again in the launcher's own process (`remove_made` in
`launcher/core/made_files.cpp`, on both systems): the names each Get gives its files and those below `root/` and `model/`
that `dlss5.json` lists, what killed runs left, the cache folder's `dlss5` or `fsr4` and the plugin's `nr`, and each folder
once it is empty. No link inside them is followed, no listed path leaves the folder, nothing else is deleted. The library
goes first (in use: nothing is changed) and `dlss5.json` or `bridge.ini` last, so that a failed removal can be repeated.

<a id="fsr-4-on-linux"></a>**FSR 4 on Linux.** AMD makes FSR 4 for Vulkan only as two signed Windows
DLLs of its FidelityFX SDK (`amd_fidelityfx_loader_vk.dll`, `amd_fidelityfx_upscaler_vk.dll`). On x86-64
Linux the game runs them through [ffx-vk-linux](https://github.com/DuIslingr/ffx-vk-linux), a third-party
MIT library that loads AMD's unchanged DLLs into a native Linux program (its own PE loader and Windows
stand-ins, D3DKMT questions answered from libdrm_amdgpu, AMD's SPIR-V adapted to RADV at run time) and gives
it AMD's FFX API. Neither is in this repository or a release: the launcher's Get FSR 4
(`tools/characters/get_fsr4.py`, `ttt2char/fsr4.py`) downloads ffx-vk-linux's `portable` branch with the six
files of its pull request #1 (RDNA 4's FP8 shaders on RADV), SPIRV-Tools and SPIRV-Headers at its submodules'
commits, AMD's two DLLs and AMD's licence, every one pinned in `ttt2char/fsr4.lock.json` (an archive is taken
when its SHA-256 is the pinned one, or else when the SHA-256 of its files is: GitHub may compress a commit's
archive another way, never with other files), builds the library with the player's own CMake and compiler in
`~/.cache/ttt2/fsr4` (`FFXVK_PORTABLE=OFF`, its target only), and puts it with AMD's files into
`$XDG_DATA_HOME/ttt2/fsr4` (`TTT2_FSR4_DIR` for another folder) with `bridge.ini`, which names the library and
its SHA-256 and the lock's. The game starts the same from its OPTIONS (`ttt2-launcher --get-fsr4`, `host/get_fsr4.h`);
of two at once the second waits (`lock` in `~/.cache/ttt2/fsr4`) and takes what the first made. What the build lacks (CMake 3.20+, Ninja or Make, pkg-config, the headers of
OpenSSL, libdrm with libdrm_amdgpu and Vulkan with `vk.xml`) is named first, with the command for the
player's distribution. The game (`upscale::load_amd`, `gpu/vulkan/upscale_provider.cpp`) checks AMD's two
files as on Windows (size and SHA-256), the library against `bridge.ini`, then `dlopen`s it, calls its
`ffxvkLoad(<folder>)` and takes AMD's five entry points from it; the log line then names "through
ffx-vk-linux". The device gets FSR 4's features as on Windows plus `vulkanMemoryModelDeviceScope`,
`descriptorBindingPartiallyBound` and `separateDepthStencilLayouts` (AMD's FSR 4 code uses them), and on
Linux `VK_EXT_cooperative_matrix_maintenance1`'s `cooperativeMatrixConversions`, which the game tells the
library through `FFXVK_COOPMAT_MAINTENANCE1=1` (it rewrites AMD's FP8 matrix conversions to that form; RADV
has no other). Without the files, on another processor or GPU, the game uses the built-in FSR 3.1 and says why.

Booleans also take `true`/`false`, `on`/`off` and `1`/`0`, and values (not
names) may be in any case; an unknown name or a bad value is left out with
a warning, keeping that setting's default, and of a name given twice the
later line counts. Only a regular file of at most 64 KiB is read; one that
cannot be means the defaults. `TTT2_FULLSCREEN` (`1` fullscreen, another
value windowed), `TTT2_SCALE` (1, 1.5, 2, 3 or 4; on computers also 0.5,
0.667 and 0.75), `TTT2_UPSCALER` (off, bilinear, gsr1, fsr3, fsr4), `TTT2_UPSCALE_TO`
(auto, a size such as 1920x1080 or a scale as `TTT2_SCALE`), `TTT2_UPSCALE_SHARPNESS`, `TTT2_FPS`, `TTT2_EXTRA_FRAMES`,
`TTT2_INPUT_DELAY` (0 to 15 frames), `TTT2_ASYNC_SHADERS`, `TTT2_PICTURE`
and `TTT2_FIGHTER_DETAIL` win over the file when set and not
empty, and a value they cannot use is left out with a line in the log.
The window opens at the output size (the render size, or `upscale_to`'s
with the upscaler on; in the desktop's units: pixels over its scale) when
that leaves at least 64 units across and 128 down free on the primary
display, otherwise at the largest
multiple of 640x360 that does (at least 640x360; Automatic always so). The
game logs `ttt2: display: fullscreen no, resolution auto, ..., frame rate 60, ...
(from <file>)` (or `display: defaults (no <file>)`), a line
per variable set, `ttt2: window: <w>x<h> pixels, windowed` and `ttt2: GPU:
rendering at <w>x<h> (scale <s>)`. The launcher's Settings show
them in their Display section (but the input delay, which is in their Game
section with the player's name and the language from game.ini: a list of the
game's languages, `host::game::kLanguages`, by their English names, the one
chosen being what the game's own reader makes of the file, and a note when the
file names one the game does not have), a switch each and a list for the resolution
(Automatic, 640 × 360 ... 5120 × 2880). Upscaling (Off; FSR 3 on computers; FSR 4
where `Caps::fsr4` offers it: Windows and Linux on x86-64; Snapdragon GSR 1 and 2 where
`Caps::gsr` does: ARM64 Linux and Android; another the file names is listed too) and Upscale to
follow Resolution (on x86-64 Linux with FSR 4 chosen, a Get FSR 4 button row
between them: see [FSR 4 on Linux](#fsr-4-on-linux)); Upscale to lists Automatic
and only the sizes at least Resolution's (`upscale_target_choices`), is greyed with
the reason while Upscaling is Off, and moves up in the same save when Resolution is
raised past it (`target_for`; a note on both rows says to what). While upscaling is
on, Resolution's note says Automatic draws at half the target. Sharpening (Off, 25, 50, 75, 100 %, and a
value written by hand in its place: `sharpness_choices`) follows Upscale to and is greyed with it. Neural Rendering
(DLSS 5) and Get Neural Rendering (`Caps::dlss5`: Windows and Linux on x86-64; `dlss5_rows` in
`launcher/model/settings.cpp`: see [DLSS 5](#dlss-5)) come next, marked Experimental on Windows, with Remove Neural
Rendering while any of its files are there; Remove FSR 4 (`Caps::fsr4_get`) follows Upscaling the same way. Frame rate
lists `display::kFrameRates` (60, 120, 180 and 240 fps; Android 60 and 120); Extra frames (Drawn or
Generated, computers) follows it, is greyed at 60 fps, and says what the one chosen gives and costs (Drawn's
cost as a warning). Resolution and
Frame rate, focused, say what the game will do only as far as it can be sure, as the game goes by
its primary display, which the launcher does not look for (`automatic_note` and `refresh_note` in
`launcher/core/display.h`). With one monitor: the size Automatic gives on
it (its height in pixels from SDL's desktop mode) and, when it reports a refresh rate
too low for the frame rate chosen by the game's exact rule, the rate the game stays at (a
rate just below a limit is shown with decimals, "99.98 Hz", never as 100), or, where the rate
fits but the display still shows fewer (180 fps at 165 Hz), how many it shows. With
several: "enough to cover the main display" without a size, and the frame rate's
note only when every monitor's rate is known (it gives the highest, and what that allows at most). The monitors are read again when one is added, removed or
changed. The launcher reads the file each time Settings opens and
writes it whole whenever a control changes, as keyboard.ini (a temporary
file renamed over it, through a link, keeping its mode); when that fails
it shows why and puts the control back, and a file that is there but
cannot be read gets a note saying the game uses the defaults.

`TTT2_GPU=null` runs headless without a window. `TTT2_GPU=offscreen`
renders with Vulkan without a window, surface or swapchain (frames timed
as if shown at 60 Hz; `TTT2_CAPTURE` works), as on Android under `adb
shell`. Sound plays on the
default output device; `TTT2_AUDIO=0` disables it and
`TTT2_AUDIO_VOLUME=<percent>` scales it.

Unattended runs press buttons with `TTT2_INPUT_SCRIPT`. From a cold start
this reaches an arcade match (solo, Heihachi) at about 72 s; append
presses such as `,72:y,73:x,...` to fight:
`TTT2_INPUT_SCRIPT="8:plus,21:plus,24:plus,31:a,37:a,41:right,42:right,43:right,45:a,49:right,50:right,53:a,57:a"`.
Character select refuses a character already picked for the team. An item
`@<name hash>` waits until the title first reads that archive entry and
times after it count from then, presses before it that have not come yet
being dropped, so scripts do not drift with loading times (screens'
entries: `TTT2_TRACE_ENTRIES=1`).

A guest memory fault prints the guest registers and backtrace, says when
the address lies just below the stack pointer (a stack overflow), and
gives the host code offset, which `addr2line -f -e build/ttt2
<offset>` turns into the guest function. The main thread gets at least a
2 MB stack whatever the RPX asks for (TTT2's says 64 KB, but its menus
nest two functions with 501 KB frames).

Debugging: every guest function is a native function (`sub_XXXXXXXX_orig`),
so gdb breakpoints, watchpoints and backtraces work on guest code directly;
host threads are named `<OSThread address>/<core>`. The export thunks take
`(PPCContext&, uint8_t* base)`, so `$rsi` in any `imp_*` frame is the guest
base address. `TTT2_TRACE_THREADS=1` logs thread creation, priorities,
affinities and names. The GPU backends print frames per second and draws
per frame every ten seconds; under it the Vulkan backend's `ttt2: cpu:` line
gives the CPU the runtime's threads (window, present, gpu, gpu retire,
display) and the guest threads took over the same time, with the busiest
guest thread, which tells a CPU-bound run from a GPU-bound one in a
player's log. Its start-up lines name the GPUs left out and why, the memory
type the title's memory is imported with, and each swapchain it creates,
with its present mode and why (one just like the last line at most once a
second). The captures, dumps and traces below hold the game's own images,
shaders and sounds: write them under `local/`, which Git ignores. Renderer
debugging:

| Variable | Effect |
| --- | --- |
| `TTT2_CAPTURE=<dir>` | TV/GamePad images as PNG every `TTT2_CAPTURE_INTERVAL` seconds (default 5); the GamePad's only where its picture is drawn (CUSTOMIZE > PAINT, or `TTT2_GAMEPAD_VIEW=1`) |
| `TTT2_GAMEPAD_VIEW=1` | draw the Wii U GamePad's own picture (not drawn by default: nothing shows it) |
| `TTT2_CAPTURE_SEQUENCE=<n>` | with `TTT2_CAPTURE`, also every image shown for the next n frames after each capture, in order (`seq_<capture>_<frame>_<n>.png`, the real image last) |
| `TTT2_CAPTURE_FIGHT=<f>,<f>+<n>,...` | with `TTT2_CAPTURE` and `TTT2_FIGHT_INPUT`/`TTT2_FIGHT_LOG`, instead of the seconds: the TV image shown after battle frame f (`f<f>.png`), or once f is reached the n-th image in a row on the same battle frame (`f<f>_<n>.png`: a win pose, after the battle's frames stop; a KO holds one for about 120 images; these in their own order, so a match that ends early does not hold them up), so two runs (Standard and Reduced) show the same frame; `TTT2_CAPTURE_FIGHT_RUN=<k>`: and the k - 1 images after each; `TTT2_CAPTURE_EXTRA=1`: and the extra frames before each (`<capture>x<n>.png`) |
| `TTT2_TRACE_AT=<s>`, `TTT2_TRACE_FRAME=<n>` | log every command of one frame; with `TTT2_CAPTURE`, save all its render targets |
| `TTT2_INPUT_SCRIPT="25:plus,26.5:a"` | press GamePad buttons at given seconds, for unattended runs (`@<hash>` items wait for an archive entry; `30:plus#2` presses on Pro Controller 1, `#3`-`#5` the others, connected for the run). Items that last: `40:touch/400/300/600/320/1.5` touches the GamePad's screen at 400,300 of its 1280 x 720 picture and draws a line to 600,320 in 1.5 s; `40:mouse/0.5/0.5/0.6/0.5/1` moves the mouse with its left button held over the window (fractions of its size); `40:rstick/1/0/0.5` holds the right stick; `40:hold/zr/2` holds a button |
| `TTT2_TRACE_INPUT=1` | log when each scripted press begins (seconds after start-up, as `TTT2_CAPTURE_START` counts) |
| `TTT2_FIGHT_INPUT="300:right/20,330:a"`, `TTT2_FIGHT_LOG=<file>` | presses locked to the battle's frames instead of seconds (`/n`: held n frames; from the battle's first frame on `TTT2_INPUT_SCRIPT`'s own presses are left out; `60:down/30#2`: on the second controller; `900:script`: the script's are taken again), and after each battle frame the fighters' state (place, health, move, frame, posture, hit events, buttons, a hash of the player struct without its heap addresses): two runs with the same presses write the same lines however fast each runs, so a setting that must not change a fight is checked by comparing the logs. `TTT2_FIGHT_DUMP=<frame>,...` also writes those frames' player structs. The game seeds its random numbers from the clock as a mode starts (the fighters draw from them as moves start, so the same presses can end in another move, run to run, as on the Wii U); with `TTT2_FIGHT_INPUT` the seed is fixed instead (`TTT2_FIGHT_SEED=<n>`, default 1), so a replay repeats |
| `TTT2_TRACE_PAINT=1` | CUSTOMIZE > PAINT's state and tool as they change, with times |
| `TTT2_TRACE_ENTRIES=1` | every archive entry the title reads, with times |
| `TTT2_TRACE_ROSTER=1` | the added fighter's entries |
| `TTT2_TEST_CUSTOMIZE=<code>:<record>`, `TTT2_TEST_SAVE_SLOT=<slot>=<code>:<record>` | an added fighter's customization record worn without CUSTOMIZE mode, or stored into a saved slot (Added fighters, testing its wardrobe) |
| `TTT2_TEST_ROOM=<n>[,<n>..]` | Special Stage 2 of the stage screen stands for the rooms on no field of it, one after another: 51 52 53 Tekken Ball's courts, 36 and 37 Fight Lab's laboratory and disco (title/test_room.cpp) |
| `TTT2_TEST_WEAK=<side>[:<select id>]` | side 0 or 1's fighter in play is left one point of health (with an id: only against that fighter), for test routes that must win or lose a match; not between rounds, which the title sets up with full health (title/test_weak.h) |
| `TTT2_DUMP_SHADERS=<dir>` | shader binaries, draw registers and generated GLSL |
| `TTT2_DUMP_TEXTURES=<dir>` | every texture loaded from memory, as PNG |
| `TTT2_TRACE_TARGETS=1`, `TTT2_WATCH=<hex address>` | render target creation; writes and loads touching an address |
| `TTT2_CHECK_TILING=1` | compare fast detiling with addrlib per element |
| `TTT2_SCALE=1/1.5/2/3/4` | render scale of screen-sized targets (over display.ini's resolution; default from the display; computers also 0.5, 0.667, 0.75) |
| `TTT2_UPSCALER=off/bilinear/gsr1/gsr2/fsr3/fsr4` | the upscaler (over display.ini's upscaler; default off) |
| `TTT2_UPSCALE_TO=auto/<w>x<h>/<scale>` | the size the upscaler makes the picture at (over display.ini's upscale_to; default the display's) |
| `TTT2_UPSCALE_SHARPNESS=0..1` | FSR's sharpening, 0 none (over display.ini's sharpness; default 0.5) |
| `TTT2_GSR=full,plain,fail` | Snapdragon GSR 1 in full floats; without the edges' direction; as if the driver refused it (the bilinear stretch) |
| `TTT2_GSR2=own,narrow,full,fail` | Snapdragon GSR 2 with each pixel's own vector; with its filter as wide as Qualcomm's sample sets it; in full floats; as if it could not be made (GSR 1) |
| `TTT2_RT_LIGHT=0/1/2` | the light by rays: off, low, high (over display.ini's ray_tracing; default off) |
| `TTT2_RT_LIGHT_SLOW=1` | a stage's light prepared as on a phone's GPU: fewer points and rays, a longer wait in the load screen |
| `TTT2_DLSS5=1/0` | DLSS 5's neural rendering (over display.ini's dlss5; default off). `gpu/vulkan/nr.h` lists the tests' `TTT2_NR...` |
| `TTT2_DLSS5_DIR=<dir>` | where the launcher's DLSS 5 files are looked for (default the data folder's `dlss5`) |
| `TTT2_DLSS5_TEST_GPU=1002:7480`, `TTT2_DLSS5_TEST_DRIVER=25.9.1` | another card and driver version for DLSS 5's check |
| `TTT2_DLSS5_TEST_FAIL=<n>`, `TTT2_DLSS5_TEST_SLOW=<factor>` | the plugin fails after n runs; frames and GPU taken for that much slower by the speed guard |
| `TTT2_DLSS5_TEST_REFUSE=1` | the graphics driver refuses the device with the network's features: made without them |
| `TTT2_FSR4_DIR=<dir>` | where AMD's FSR 4 DLLs are looked for, on Linux with ffx-vk-linux and `bridge.ini` (default the data folder's `fsr4`) |
| `TTT2_UPSCALE_TRACE=1` | every 10 s the upscaler's slot, runs, resets, jitter and motion vectors' statistics |
| `TTT2_UPSCALE_MV_DEBUG=1/2/3` | in FSR's place: the motion vectors (a colour wheel), the depth, or the picture stretched by us |
| `TTT2_STRETCH_CHECK=1` | looks for a fighter drawn out over the picture for one frame (`gpu/vulkan/stretch_check.cpp`): a line for a frame whose fighters' vertices jump or whose triangles are longer than their draw's ever were, and for one whose motion vectors do not fit the picture; totals with `TTT2_UPSCALE_TRACE=1` (2: a line a frame) |
| `TTT2_STRETCH_PICTURES=<dir>` | every picture shown, extra frames too, compared small with the ones before and after it: a line and the three side by side (PPM) for one unlike both, 60 at most (hit flashes are among them); `TTT2_STRETCH_ALL=1` keeps all in `all.raw` |
| `TTT2_STRETCH_WIDTHS=<n>` | tells the title for every other n frames that the GPU is slow, so that its scene's width keeps changing |
| `TTT2_UPSCALE_MV_DUMP=<dir>` | the motion vectors and depth at fight captures, as PFM |
| `TTT2_UPSCALE_JITTER_TEST=1` | the scene jittered with no upscaler running (to see the jitter) |
| `TTT2_UPSCALE_FALLBACK=game` | where FSR does not run, the title's own stretch (nearest) instead of ours |
| `TTT2_FPS=60/120/180/240` | frames shown per second whatever the display (over display.ini's frame_rate; default 60) |
| `TTT2_EXTRA_FRAMES=drawn/fsr` | how the frames between are made (over display.ini's extra_frames; default drawn) |
| `TTT2_FRAMEGEN_VIEW=1` | frame generation's own debugging view in its pictures (AMD's: vectors, masks, the inputs) |
| `TTT2_INTERP_TEST=1` | replays without blending: extra frames must equal real ones |
| `TTT2_INTERP_2D=1` | blend flat (not depth-tested) draws too |
| `TTT2_PRESENT_TIMED=1` | present at chosen times instead of at every refresh |
| `TTT2_PRESENT_QUEUE=1..4` | presents kept ahead of the screen when presenting every refresh (default about 8 ms of refreshes) |
| `TTT2_DISPLAY_HZ=<hz>` | report this refresh rate for the window's display (tests the rate check) |
| `TTT2_FULLSCREEN=1` | start fullscreen (another value: windowed; over display.ini) |
| `TTT2_INPUT_DELAY=0..15` | frames a fighter waits before acting on a button, in place of the game's own 2 (over display.ini's input_delay) |
| `TTT2_KEEP_MEMORY=0` | leave the memory the GPU reads to the kernel (no "memory" thread) |
| `TTT2_TRACE_MEMORY=1` | the "memory" thread's passes: time, blocks, megabytes on huge pages |
| `TTT2_ASYNC_SHADERS=1` or `0` | compile shaders in the background or as they are needed (over display.ini's async_shaders) |
| `TTT2_PICTURE=fill` or `16:9` | the picture fills a screen of another shape, or stays 16:9 with bars (over display.ini's picture) |
| `TTT2_FIGHTER_DETAIL=standard`, `reduced` or `improved` | added fighters drawn with all their vertices, without those that can go within 1 mm of their shape, or from their packs' improved models (over display.ini's fighter_detail; "Its detail" and "Its improved models" under Added fighters) |
| `TTT2_ASPECT=20:9` | the screen's shape for tests (`2400x1080`, `2.22`; `32:9,16:10@118`: from 118 s on 16:10) |
| `TTT2_TRACE_WIDE=1` | log the scene camera's widened projection |
| `TTT2_SHADER_THREADS=<n>` | worker threads for shaders (also `--precompile`'s) |
| `TTT2_LATE_PIPELINES=<n>` | new pipelines a frame may leave to the workers (4) |
| `TTT2_SHADER_RECORD=0` | the shaders' record neither added to nor used by the game (`--precompile` still reads it) |
| `TTT2_SHADER_WARMUP=1` / `0` | Android: the record's pipelines made in the background at the start, or not, whatever "Prepare shaders before playing" says |
| `TTT2_RECORD_THREADS=<n>` | Android: threads of that background making (4 at most by default) |
| `TTT2_UNSEEN=<parts>` | the hidden parts of the coming fight asked for in one picture of the load screen, without the traced light too; `0`: never |
| `TTT2_CHECK_SHADERS=1` | a shader taken for one made ahead (it differs only by what other draws left in the registers) is translated all the same and compared; a line where it is another |
| `TTT2_TRACE_SHADERS=1` | first uses of shaders and pipelines: their class, their cost, frames over 25 ms, totals every 10 s |
| `TTT2_TRACE_INTERP=1`, `TTT2_TRACE_PACING=1` | draw matching, carried targets; frame readiness, swap times after the vblank |
| `TTT2_PROFILE_AT=<s>` | GPU time of every operation of one frame |
| `TTT2_EVICT=0` | keep the textures and render targets the title stopped using (freed after 30 s otherwise) |
| `TTT2_SHADOWS=0/1` | stream-out output and its draws' constants read in place (0) or from copies in video memory (1; the default on discrete GPUs) |
| `TTT2_SHADOW_CHECK=1/2` | compare those copies with guest memory after each frame (2: also draw the stream-out draws the old way, into guest memory) |
| `TTT2_VK_VALIDATION=1` | Khronos validation layer, if installed (synchronization checks: `khronos_validation.validate_sync = true` in a file named by `VK_LAYER_SETTINGS_PATH`) |
| `TTT2_AUDIO_DUMP=<file.wav>` | everything played, as 48 kHz stereo WAV (also without a device) |
| `TTT2_TRACE_AX=1` | voice set-up, device mixes, output level |
| `TTT2_TRACE_FS=1` | file and save opens, reads and writes, with times |
| `TTT2_TRACE_TEXTURES=1` | every texture loaded from memory once, with the MD5 a replacement names |
| `TTT2_TRACE_PRESENTATION=1` | how long the icons, texts and logo took to prepare |
| `TTT2_TRACE_TEXTS=1` | each text the title asks for (its part and number, and where from), the first time |
| `TTT2_TRACE_PRACTICE=1` | each position reset in Practice |
| `TTT2_TRACE_TRANSFORMATION=1` | the cancel rows Jin, Devil Jin and Angel Jin take, and which of them the port makes a transformation |
| `TTT2_DEEP_SNOW=0` or `1` | Arctic Dream without its deep snow, as the Wii U game has it, or with it (over display.ini's `deep_snow`); `TTT2_TRACE_SNOW=1` logs the snow's blocks |
| `TTT2_SELECT_MODELS=0` or `1` | the select and VS screens without the picked fighters' models, as the Wii U game has it, or with them (over display.ini's `select_models`) |
| `TTT2_SELECT_CAST=a,b,c,d;...` | these fighters (by record number, one of each slot) stand on the select screen four after four, as if picked, without the 2D layer |
| `TTT2_TRACE_SELECT=1` | the select and VS screens' fighters: the move each shows himself with, where he stands, his voice, what the VS screen waits for |
| `TTT2_TRACE_INPUT_DELAY=1` | each input delay the fighters' queues get (a mode's start, Practice's Input Delay) |
| `TTT2_CONTROLLER=playstation/nintendo/xbox` | icons and menu buttons for this kind of controller |
| `TTT2_DEVICES=keyboard,playstation,...` | the devices the controller pictures show, for the GamePad and Pro Controllers 1-4 (`keyboard`, `playstation`, `xbox`, `nintendo`) |
| `TTT2_TRACE_PLAYERS=1` | modes for several players starting and ending, and each device taking a controller |

The launcher (`launcher/app`, `ttt2-launcher`) runs by itself for tests,
through the same code as its buttons (only the file pickers and the
confirmations are left out); `--screenshot FILE` saves its window once it
has loaded, then quits. An offscreen test run keeps its own clock while
nothing real is under way (no program, thread, task, game or update): 1/60 s
a frame while anything moves, then straight on to what the step waits for
(the 400 ms an action waits for everything to settle, a `wait:`), and real
time again while a program or thread works. Its frames are laid out,
audited and painted as ever, but only those a picture is taken of are
rasterized: SDL's software renderer was nearly all of a run's time, and
the real waits most of the rest (the three longest launcher tests took 29
of CI's 40 minutes; the whole ctest now takes under 4, four tests at a
time). `TTT2_LAUNCHER_TEST_REAL_TIME=1` keeps real time and every frame
(`tests/sounds.sh`: the sounds as the disk audio driver plays them):

| Variable | Effect |
| --- | --- |
| `TTT2_LAUNCHER_TEST_ACTIONS="install:<GAME>:<FOLDER>;add:kazumi;quit"` | actions one after another, each once the one before has ended: `install:<GAME>:<FOLDER>`, `update`, `add:<name>[,<name>...]`, `add-all-base`, `add-all-owned`, `remove:<name>`, `uninstall:keep`, `uninstall:all`, `get-dlss5[:<DLL>]` (Get Neural Rendering with that `nvngx_dlssnr.dll`, or Update without one), `remove-dlss5` and `remove-fsr4` (Remove Neural Rendering and, on x86-64 Linux, Remove FSR 4, without their question), `play` (ends once the game has run 3 s), `quit`, `add-all:<game>` and `remove-all:<game>` (a game's Add All and Remove All, `tekken7` or `tekken8`, the latter without its question), and `expand-dlc`, `expand-log`, `show-uninstall`, `wait:<seconds>`, `focus:<id>` (the keyboard focus on `play`, `uninstall`, `fighter:<name>`, `add-all`, `dlc` ...), `ids` (logs `@ids` with every id that can take the focus now and, with the browser open, `@picker <game\|folder\|tekken3\|3ds>`), `focused` (logs the id focused now) and `refresh` (logs the id focused afterwards); for Settings `settings` (opens it through the gear), `back`, `bind:<input>:<XKB keycode>[+<XKB keycode>...]` (that input's key clicked unless it waits for one already, then those keys pressed one after another and let go the other way round through the window's key handler, e.g. `bind:face_bottom:39` gives it S, `bind:zl:64` Left Alt, `bind:zl:64+23` is Alt+Tab, which stops choosing; a refused key, Esc and a shortcut log `failed` with the reason) and `reset-keys` (Restore Defaults), and for its Display and Game sections `fullscreen:yes`/`no`, `frame-rate:60`/`120`/`180`/`240`, `sharpness:0`/`25`/`50`/`75`/`100`, `dlss5:on`/`off`, `input-delay:yes`/`no`, `async-shaders:yes`/`no`, `precompile-shaders:yes`/`no` and `resolution:<value>` (a value of display.ini's `resolution`, in any case: `auto`, `1920x1080` ...), each setting that switch or list as a click does, which saves display.ini, then reading the file back (`ok` when it holds what was set; the text is what it holds, or why it could not be saved), `player-name:<name>` (Game's Player name typed as a player does: the old one cleared, `<name>` typed, Done, which saves game.ini, then read back; empty: none), `language:<code>` (Game's Language list set to the game's language of that code, `en`, `fr` ... in any case, which saves game.ini, then read back: `ok` when it holds that code) and `type:<text>` (`<text>` as the system's text input gives it, into the name being typed); each logs `@test <action> ok\|failed <why>` to stderr |
| `TTT2_LAUNCHER_TEST_SHOTS=<dir>` | the window as `<dir>/NN-<action>.png` after each action (`00-start.png` first, `NN-<action>-running.png` half-way through its task) |
| `TTT2_LAUNCHER_TEST_PAGE=1` | also all of the window's content, scrolled into view or not, as `...-page.png` |
| `TTT2_LAUNCHER_TEST_SCALE=2`, `TTT2_LAUNCHER_TEST_SIZE=<w>x<h>` | pictures at twice the scale; the window's size |
| `TTT2_LAUNCHER_TEST_CANCEL=<0..1>` | press Cancel once a task's progress is that far (`-1`: at its first step), saving `NN-<action>-stopping.png` |
| `TTT2_LAUNCHER_TEST_CANCEL_FILE=<file>` | press Cancel once that file exists (a script watching the task makes it, e.g. once the hidden Tekken 7 or Tekken 8 runs), saving `NN-<action>-stopping.png` |
| `TTT2_LAUNCHER_TEST_QUIT_AT=<0..1>` | once a task's progress is that far, the window's Quit: its question's picture (`NN-<action>-quit.png`), `@test quit-while-running asks` and `@quit-percent dialog=<n> strip=<n>` (the question's percent and the task strip's: the same), then Keep Running |
| `TTT2_LAUNCHER_TEST_SHOT_EVERY=<seconds>` | while a task runs, a picture that often, `NN-<action>-t<seconds into it>.png` (these, `-running`, and the two Cancels also for a task that a `click:`, `press:` or `pad:` started) |
| `TTT2_KIT`, `TTT2_IMPORTER`, `TTT2_PYTHON` | the builder's kit, the importer (`tools/characters`) and Python the launcher uses (default: installed beside it, else the build and source trees it was built from unless `TTT2_LAUNCHER_BUILD_TREE_PATHS=OFF`, and `python3`) |

## Verification

- Per-instruction differential tests (`build/tests/semantics_test`, done):
  `cafe-semgen` samples up to 48 real encodings of every non-control-flow
  instruction variant in the game (6,753 encodings); each runs on 300 random
  machine states (edge integers, NaNs, infinities, denormals, random GQR
  formats) and must match Dolphin's Broadway interpreter bit for bit in every
  register and in memory. Dolphin is built from `third_party/ref` against a
  shim (`tests/oracle/`; its `Interpreter.h` and `PowerPC.h` are derived from
  the checkout at configure time) and is a test-only dependency: the test
  programs contain GPL-2.0-or-later code and are not distributed. Result 2026-10-01: 0
  mismatches. One oracle correction: Dolphin's `addme`/`subfme` carry is
  wrong when CA=1 (architecture and Cemu agree on CA=1); the test documents it.
  Branches, `lwarx`/`stwcx.`, `dcbz` and traps are not covered by it yet.
- Reference checkouts (sparse, read-only, never shipped; docs/BUILDING.md's Tests
  section has the commands for Dolphin's, a non-cone sparse checkout), at
  these revisions:
  Dolphin `771fb154059c5812d6a715a23226249cc42877a2` into
  `third_party/ref/dolphin` (Source/Core/Core/PowerPC/Interpreter,
  Gekko.h, PowerPC.h, ConditionRegister.*, Common/{BitField,BitUtils,
  CommonTypes,FloatUtils,Inline,Swap}); Cemu (MPL-2.0)
  `0a2b6ff7db61871b0dd028ac47dc72eda94351a1` into `third_party/ref/cemu`
  (src/Cafe/HW/Espresso/Interpreter, src/Cafe/HW/Latte/{ISA,Core,LatteAddrLib},
  src/Cafe/OS/libs/{coreinit,gx2,snd_core,dmae,swkbd,erreula,...});
  decaf-emu (GPL-3.0) `e6c528a20a41c34e0f9eb91dd3da40f119db2dee` into
  `third_party/ref/decaf` (src/libdecaf/src/cafe/libraries/{gx2,swkbd,erreula},
  src/libgpu/latte, src/libgpu/src). Where the two disagree, Cemu's
  behaviour was preferred because it runs this title.
- `build/tests/memory_model_test`: guest polling loops, compiled as the
  generator emits them with the port's flags, must wait for and then see
  another thread's store (fails against plain loads; passes).
- Per-function differential tests on the real image.
- Later: function-entry/exit traces from the game running in Cemu (test oracle
  only) compared with the port.
- Acceptance is behavioural: boots, menus, an offline match, saves, and long
  runs without divergence. A window opening is not acceptance.

## Milestones

| | Milestone | Exit criterion |
| --- | --- | --- |
| M0 | Loader, decoder, census | Done 2026-10-01 |
| M1 | Code generator for the full ISA | Done 2026-10-01: all 205,200 entries compile (`--all`, 14 min); semantics and control-flow tests pass with 0 mismatches |
| M2 | Runtime core, boot | Done 2026-10-01: the game runs its main loop at a steady 59.9 frames/s (vsync-paced) on the null GPU backend, every static import implemented |
| M3 | GX2 → Vulkan | Done 2026-10-01: intro movie, logos, title screen, attract-mode fights, main menu and character select render correctly at ~58 frames/s |
| M4 | Input, audio, filesystem, saves | Done 2026-10-02: menus and character select navigate, sound plays (checked from WAV dumps: content, levels, no buffer underruns), saves load and persist (the battle record survives a restart) |
| M5 | Gameplay | Reached with scripted input 2026-10-02: an arcade match from character select through both rounds, K.O., continue and game over, back to the menu with the record updated. Confirmed by hand 2026-10-05: a whole arcade mode played through |
| M6 | Hardening | All stages/characters, long runs, performance |
