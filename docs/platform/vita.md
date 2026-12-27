# The PS Vita

The hardware limits and traps behind the port's design. The renderer uses GXM, the Vita's own graphics API.

## The target

A native game at the stock clocks (ARM 333 MHz, GPU 111 MHz), 960x544, 16:9, at a locked 30 fps. The screen refreshes at 59.94 Hz, so each frame has two refreshes, 33.37 ms.
The game thread, the render thread and the GPU run in parallel. Each has the whole 33.37 ms. Judge every frame, not the average.
When a scene is over budget, change how it is drawn. Do not leave out what the player would see.

## GPU costs

Measured on a retail PCH-1000 through vitaGL (OpenGL on GXM), before the present renderer. Compare designs with them, then measure.

| What | Cost |
|---|---|
| Opaque full-screen layer, 960x544 | 0.50 ms. Eight cost the same as one, in any drawing order |
| Blended full-screen layer | 1.85 ms each when stacked, 0.97 ms alone |
| Layer with `discard` | 2.33 ms. With blending too: 2.64 ms |
| One more fragment instruction, full screen | 0.29 ms (0.56 ns a fragment) |
| Change of render target | 0.70 ms at 128x128, 1.09 ms at 640x448 |
| Vertex | 48 ns simple, 100 to 150 ns skinned, of which 16.5 ns for each bone weight after the first |

- Overdraw of blended layers is the main cost of this game. Leave out layers and texels with alpha 0 where nothing reads the alpha.
- Hidden-surface removal also drops blended layers behind an opaque one that writes depth, if the opaque one is drawn first.
- Smoke and soft glows are drawn on a target of a quarter of the width and height when that is cheaper (`hazedepth.h`).
- Shadow maps share one surface, and one GXM scene (one render pass) where they can (`maps.h`).
- Ending a scene to sample the frame stalls the GPU. Read the pixel under the fragment (`__nativecolor`) instead.
- Vertex work does not show in the time from the end of a scene to its fragment-done notification.
- `tools/p3vita/gpu-model.py` estimates the GPU time of a captured frame (see below). Confirm it on a console.

## GXM and its shader compiler

- There is no constant blend factor: put the factor in the shader. There is no flat interpolation: round an interpolated value that carries an integer, `floor(x + 0.5)`.
- Vertex and fragment programs link by semantic (`TEXCOORD2`), not by variable name.
- SDL serves the pad, the sound and events. It must not touch GXM.
- SceShaccCg, the shader compiler, runs only on a Vita or in Vita3K, the emulator. The release carries compiled programs (`tools/p3vita/pack-shaders.sh`).
- Every blend of the PS2 writes the source alpha. Battles read the frame's alpha for shadows, so keep it right.

## Controls

- A short tap on the left or right half of the rear touch pad presses L2 or R2 once, and a resting finger does nothing (`rear_tap.h`).
- A scripted run does not read the Vita's own controls. `tools/p3/tests/vita_pad_test.sh` compares them with a DualShock 2, through the game's own pad code. `rear_tap_test.sh` tests the rear pad.
- The d-pad must not move the left stick as well. The game repeats a held direction for each of the two, so a menu's cursor ran twice as fast.

## CPU costs

- The game thread runs at about 1.4 to 1.8 cycles an instruction. About 6 million instructions fill a frame.
- The render thread costs about 1.15 ms for each 1,000 GXM calls. Send only the state that changed.
- A line on stderr takes about 6 ms. Keep code that runs for each draw or frame silent.
- The kernel takes about 0.44 ms for each memory block and 17 ms for each MiB it clears. Take pools at the start.
- A syscall costs 0.7 us, a coroutine switch 0.4 us.
- The game thread must not wait for the memory card. Reads go through the disc thread.

## Memory and stacks

- The process has 256 MiB. The PS2's memory is one 64 MiB block at `0x98000000`. `-DP4_GUEST_FIXED_BASE=0xA0000000` moves it.
- The block comes from the kernel plugin kubridge (`kuKernelAllocMemBlock`). Treat a result of 0 or less as failure.
- newlib's heap is 18 MiB (`os_vita.c`). Blocks of 1 MiB and more get a memory block of their own (`memory_vita.c`).
- The game's threads are coroutines on stacks inside the 64 MiB block.
- The kernel checks the stack pointer against words 2 and 3 of the thread-local storage. A coroutine switch must rewrite them, or the next syscall kills the game (`coro_vita.c`).

## How a frame is drawn

1. On the game thread, `src/render/front` reads the structures of RenderWare, the game's graphics library.
2. It records a frame as packets (`src/render/packet/p4pkt.h`). An asset is sent once and then named by its index.
3. `src/render/gxm/live.c` holds two slots. The game thread writes one while the render thread draws the other.
4. `src/render/gxm/gxm.c` turns the packets into GXM draws. Only the render thread calls GXM.

Packet records lie on 4-byte boundaries. A 64-bit field must be a `P4PktU64`, or NEON stores to it fault on the console.
`P4PC_FRAME_CAPTURE=<frame>` saves a packet stream on Linux. The Vita app in `tools/p3vita/replay` draws it.

## Vita3K is not a Vita

- Its times, clocks and system modules differ. Use it for pictures, crashes and instruction counts, never for milliseconds.
- It always loads the program at `0x81000000` and accepts conditional calls that the console breaks. Relocation faults show on hardware only.
- It lets misaligned NEON stores pass where the console faults.
- Turn asynchronous pipeline compilation off and surface sync on, or draws are missing and readbacks are 0.
- `tools/p3vita/build-vita3k.sh` builds it with this port's fixes. Mesa older than 26.2.6 can deadlock it.
- It draws what lies nearer than the near plane, which the console cuts. Our build cuts it too with `VITA3K_NEAR_CLIP=1`, which `tools/p3vita/vita3k-headless.sh` sets.

## Traps of the toolchain

- The game code is compiled by clang with 4-byte enums, the platform layer by VitaSDK's GCC with short ones. Do not pass a struct with an SDK enum between them.
- The game code is Thumb-2. In ARM mode clang emits conditional calls that the loader breaks ([class 31](../bug-classes.md)). `check_cond_bl.py` checks each link.
- Link with `-Wl,-q`. Without relocations the program works at one address only.
- An import whose plugin is not loaded jumps to address 0, weak or not. Read the stub first (`import_vita.h`).
- A program without unsafe permissions cannot load a kernel plugin. List it under `*KERNEL` in the taiHEN configuration and restart.
- A run with no input ends in auto-suspend. `P3VITA_DIAG=powertick` in `env.txt` prevents it.
