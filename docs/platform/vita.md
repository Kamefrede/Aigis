# The PS Vita

What a contributor must know about the console. Numbers marked "bench" come from a retail PCH-1000 at stock clocks, drawn through vitaGL, before the present renderer: use them to choose between designs, then measure.

## The target

A native game at the stock clocks (ARM 333 MHz, GPU 111 MHz), 960x544, 16:9, at a locked 30 fps. The screen refreshes at 59.94 Hz, so each frame must be shown within two refreshes, 33.37 ms.
The game thread, the render thread and the GPU run in parallel. Each has the whole 33.3 ms, and the slowest decides. Judge every frame, not the average.
When a scene is over budget, change how it is drawn. Do not leave out what the player would see.

## GPU costs (bench)

| What | Cost |
|---|---|
| Opaque full-screen layer, 960x544 | 0.50 ms. Eight cost the same as one, in any order |
| Blended full-screen layer | 1.85 ms each when stacked, 0.97 ms alone |
| Layer with `discard` | 2.33 ms. With blending too: 2.64 ms |
| One more fragment instruction, full screen | 0.29 ms (0.56 ns a fragment) |
| Change of render target | 0.70 ms at 128x128, 1.09 ms at 640x448 |
| Vertex | 48 ns simple, 100 to 150 ns skinned, 16.5 ns for each extra bone weight |

- Overdraw of blended layers is the main cost of this game. Leave out layers and texels with alpha 0 where nothing reads the alpha.
- Hidden-surface removal also drops blended layers behind an opaque one that writes depth, if the opaque one is drawn first.
- Smoke and soft glows are drawn on a quarter-size target when that is cheaper. The gates are in `hazedepth.h` and `hazejoin.h`.
- Shadow maps share one surface and one scene where they can (`maps.h`).
- Ending a scene to sample the frame stalls the GPU. Read the live pixel (`__nativecolor`) instead.
- Vertex work does not show in the time from the end of a scene to its fragment-done notification.
- `tools/p3vita/gpu-model.py` estimates a captured frame. It is a model: confirm its result on a console.

## GXM and its shader compiler

- There is no constant blend factor and no flat interpolation. Put the factor in the shader. Round a varying that carries an integer: `floor(x + 0.5)`.
- Vertex and fragment programs link by semantic, not by name.
- SDL must not touch GXM. It serves the pad and the sound only.
- SceShaccCg runs only on a Vita or in Vita3K. The release carries compiled programs (`tools/p3vita/pack-shaders.sh`).
- Every blend of the PS2 writes the source alpha. Battles read the frame's alpha for shadows, so it must stay right.

## CPU costs

- The game thread runs at about 1.4 to 1.8 cycles an instruction. About 6 million instructions fill a frame.
- The render thread costs about 1.15 ms for each 1,000 GXM calls. Send only the state that changed.
- A line on stderr that is written at once takes about 6 ms. Keep per-draw and per-flip code silent.
- The kernel takes about 0.44 ms for each memory block and 17 ms for each MiB it clears. Take pools at the start.
- A syscall costs 0.7 us, a coroutine switch 0.4 us.
- The game thread must not wait for the memory card. Reads go through the disc thread.

## Memory and stacks

- The process has 256 MiB. The PS2's memory is one 64 MiB block at `0x98000000`, or at `0xA0000000` when that is taken. A fixed base makes address translation one `add`.
- The block comes from kubridge (`kuKernelAllocMemBlock`). Treat a result of 0 or less as failure.
- newlib's heap is 18 MiB (`os_vita.c`). Blocks of 1 MiB and more get a memory block of their own (`memory_vita.c`).
- The main thread's stack is 1 MiB.
- The kernel checks the stack pointer against words 2 and 3 of the thread-local storage. A coroutine switch must rewrite them, or the next syscall kills the game (`coro_vita.c`).

## How a frame is drawn

1. The front half (`src/render/front`) reads the game's RenderWare structures on the game thread. It uses no graphics API.
2. It records a flip as packets (`src/render/packet/p4pkt.h`). An asset is sent once and then named by its index.
3. `src/render/gxm/live.c` holds two slots. The game thread writes one while the render thread draws the other.
4. `src/render/gxm/gxm.c` turns the packets into GXM draws. Only the render thread calls GXM.

Records lie on 4-byte boundaries. A 64-bit field must be a `P4PktU64`, or NEON stores to it fault on the console.
A packet stream can be captured on Linux and drawn again by `tools/p3vita/replay`.

## Vita3K is not a Vita

- Its times, clocks and system modules differ. Use it for pictures, crashes and instruction counts, never for milliseconds.
- It keeps a conditional `bl` that the console turns into a plain branch, and always loads the program at `0x81000000`. Relocation faults show on hardware only.
- It lets unaligned NEON stores pass in some places where the console faults.
- Turn asynchronous pipeline compilation off and surface sync on, or draws are missing and readbacks are 0.
- Its OpenGL backend ignores visibility buffers.
- `tools/p3vita/build-vita3k.sh` builds it with this port's fixes. Mesa older than 26.2.6 can deadlock it.

## Traps of the toolchain

- The game code is compiled by clang with 4-byte enums, the platform layer by VitaSDK's GCC with short ones. An SDK enum in a struct must not cross that border.
- The game code is Thumb-2. In ARM mode clang emits conditional calls that the loader breaks ([class 31](../p3/bug-classes.md)). `check_cond_bl.py` checks each link.
- Link with `-Wl,-q`. Without relocations the program works at one address only.
- An import whose plugin is not loaded jumps to address 0, weak or not. Read the stub first (`import_vita.h`).
- A safe program cannot load a kernel plugin. List it under `*KERNEL` in the taiHEN configuration and restart.
- VitaSDK's FFmpeg lacks the movie decoders, and its SceShaccCgExt is GPL. The build makes its own of both.
- Without `sceKernelPowerTick` a run with no input ends in auto-suspend.
