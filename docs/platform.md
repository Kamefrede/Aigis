# Platform contracts

> **Provenance.** These pages were written for [Izanagi](https://github.com/Raikaru/Izanagi), the Persona 4 port, whose platform layer Orpheus shares. They
> describe that layer's contracts. Where a page names Persona 4, Golden mode, mods, Android, macOS or packaging, it describes Izanagi: Orpheus builds only
> for Linux and Windows and has none of those layers. The documents of this port are in [docs/p3](p3).

The platform layer replaces PS2 hardware and operating-system seams without changing game logic.
These pages describe the current implementation, settings and invariants, not a release history.
Repository-relative source paths in the pages identify the implementation owners.

- [Boot, threads and kernel](platform/threads_kernel.md): startup, heap, scheduling, interrupts,
  clocks and TIMER0.
- [Disc and CRI files](platform/disc_cri.md): VFS lookup, read-only SDK calls, completion ordering
  and CRI file windows.
- [Content packs](platform/content_packs.md): built-in content identity, original-only texture
  dumping, source lifetimes and asset-distribution restrictions.
- [Input](platform/input.md): libpad packets, player bindings, request deadlines and isolation.
- [Settings](platform/settings.md): INI precedence, every PC option and its key, persistence, the PC rows in the game's own Config screens.
- [Video and presentation](platform/video_presentation.md): resolution, aspect and pacing.
- [Saves and memory cards](platform/saves_memcard.md): libmc2, imports and save integrity.
- [Playing and packages](platform/playing.md): disc selection, user paths and release contents.
- [The disc image check](platform/disc_check.md): what is told to a player whose disc image is cut short, not an .iso or another game's disc, on desktop and Android.
- [File mods](p3/MODS-FILES.md): the mods folder (Aemulus Package Manager builds, read natively), its order, what Aemulus passes; player guide [MODS.md](MODS.md).
- [Release packaging](platform/packaging.md): Linux AppImages, signed Android APK/AAB,
  library licences, private signing identity, migration and native crash logs.
- [Movies](platform/movies.md): Sofdec seams, decoding and audio/video scheduling.
- [Performance and profiling](platform/performance.md): optimized builds, draw windows and observers.
- [Render thread](platform/render_thread.md): the GL driver calls and the swap on a thread of their own.
- [Input-to-screen latency](platform/latency.md): the P4PC_LATENCY_TRACE stage stamps, what each stage costs, the swap-queue, vblank phase-lock and pad-read trims.
- [Diagnostics and bug reports](platform/diagnostics.md): the log header, frame-time and audio statistics per area, where the logs are, Android's Export logs.
- [Numeric determinism](platform/numeric_determinism.md): floating-point state and cross-target checks.
- [Game CRT boundary](platform/crt_boundary.md): retail bindings, caller inventories, reviewed host
  adapters and fail-closed object guards.
- [Windows reference build](platform/windows.md): i386 address placement, toolchain and host APIs.
- [Linux x86-64](platform/linux.md): the 64-bit Linux build (`-DP3_LINUX64=ON`, the main Linux package): why it is a PIE, its census, runtime requirements per distribution, how RecompLauncher chooses its file.
- [macOS](platform/macos.md): the arm64 and x86_64 builds, ANGLE on Metal, the app bundle,
  Gatekeeper and what only real Macs can verify.
- [Building through the shared cache](platform/building.md): `tools/p3vita/build.sh`, its compiler and generated-output caches, their caps.
- [Testing and harnesses](platform/testing.md): headless tools, capture/debug controls and gates.

Related contracts: [audio](audio.md), [renderer](renderer_port.md), [port compilation](porting.md),
[64-bit guest memory](port64.md), and [contribution rules](../CONTRIBUTING.md).

Build and test the project with [BUILDING.md](../BUILDING.md).

## Shared native digests

`include/p4pc/content_digest.h` exposes the allocation-free SHA-256 core in
`src/platform/content_digest.c`. Native consumers call `p4_content_digest` with
their actual bytes and receive 64 lowercase hexadecimal characters plus NUL;
an empty input may use `NULL`. Caller-owned begin/update/end state supports
bounded streaming without a second implementation or a whole-input copy.
The API has C linkage for C++ callers and no renderer, package, file-I/O or
worker dependency. It does not enable content capture or modify guest state.
The asset-free `content_digest` fixture checks standard known-answer vectors,
padding/chunk boundaries, unaligned input, output canaries and streaming reuse;
the existing host-test factory supplies the native 64-bit twins.
