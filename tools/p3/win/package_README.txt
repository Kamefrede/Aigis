Orpheus (p3pc) for Windows: Persona 3 FES (USA), native on PC
=============================================================

This package holds the port and the libraries it loads, and none of the game: you need your own
disc image of Shin Megami Tensei: Persona 3 FES (USA), serial SLUS-21621 (the .iso, 4,594,302,976
bytes).

Run
---
1. Unzip the whole folder anywhere (p3pc.exe must stay beside the four .dll files).
2. Double-click p3pc.exe. The first time it asks for your disc image (a file dialog); it checks
   that it is the right disc, remembers the path, and reads the game executable from it.
3. Play. The first screen is the memory-card check; the game then goes to its own title menu.

Controls (keyboard; a game controller works too, the first one found)
    D-pad  Arrow keys or W A S D          Cross / Circle / Triangle / Square   Z / X / C / V
    Start  Enter     Select  Backspace    L1 / R1  Q / E     L2 / R2  1 / 3
    F11 or Alt+Enter: fullscreen          Closing the window quits.
The window can be resized. Keys, video and audio settings are in the settings file (below).

Where things are (open %APPDATA%\Orpheus\Persona3FES in Explorer)
    orpheus.ini     settings (the disc path, window size, key bindings, vsync, resolution ...)
    orpheus.log     the log of the last run (orpheus.prev.log: the one before); send it with a bug report
    save\mc0\    the PS2 memory card the game saves to
    SLUS_216.21  the game executable read from your disc (do not share it)

A PS2 save from a real card or an emulator: p3pc.exe --import-save <file or folder> [--slot N]

Needs Windows 10 or 11 (64-bit; p3pc.exe is a 32-bit program), a GPU with OpenGL ES 3.0 or OpenGL
3.3 drivers (any current NVIDIA, AMD or Intel driver), and about 200 MB of free memory.

What is in the package
    p3pc.exe                       the port: the game's code, rebuilt for PC, and the platform layer
    SDL3.dll                       SDL 3.4.22 (zlib licence): window, input, audio
    avcodec-61.dll avutil-59.dll swscale-8.dll
                                   FFmpeg 7.1.6, LGPL 2.1+, only the MPEG-2 and ADX decoders and    
                                   swscale. source\ has the build recipe and patch; replace the DLLs
                                   with your own build of the same ABI if you wish.
    licenses\                      the port's licence and notice, SDL's licence
    README-windows.md              how this package is built from source

Orpheus is an unofficial fan project, not affiliated with or endorsed by Atlus or SEGA.
