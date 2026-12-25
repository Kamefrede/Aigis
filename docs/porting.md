# Working on the decompiled code

The game's C comes from the decompilation in `decomp/`, a git submodule. It was written to compile to the original PS2 code. This page covers what the
build does to that C and the rules for changing it. [Bug classes](bug-classes.md) lists the defects to expect.

## How the game's code is built

1. `tools/gen_port.py` copies the source files (units) of `config/units.txt` into the build folder. This copy is the mirror. Do not edit `decomp/`.
2. It puts the files of `overrides/` in place of the functions they replace, and applies the text fixes of `config/`.
3. `tools/port64/` rewrites the mirror for a machine whose pointers are not the game's addresses, as on the Vita.
4. clang compiles the mirror. For the Vita, VitaSDK's GCC compiles the platform layer and links.
5. Checks read the result. A finding that is not in their ledger (a list in `config/`) stops the build.

A function without a body becomes a trap. A call of it logs its name and PS2 address and stops the game.
`P4PC_TRAP_CONTINUE=1` lets the game go on.

## Making a change

| The change | Where |
|---|---|
| A wrong type or prototype, wrong on the PS2 too | In the decompilation upstream, then move the submodule |
| A few words of a unit | A row of `config/mirror_fixes_late.txt` |
| A whole function | A file in `overrides/` |
| A new native function | `src/`, and a row in `config/native_names.txt` when the game must find it by address |

### Text fixes

A row of `config/mirror_fixes_late.txt` has the unit, the old text, the new text, the reason and, when it is not 1, the number of matches. Tabs stand between
them. The old text must match exactly that often, or the build stops.

Write a reason that a stranger can check.

### Overrides and markers

Each function of the decompilation has a marker above it: `// FUN_0010DEE0`. The file `overrides/0010dee0.c` replaces the function at that marker.

- The name of the file is the address in lower case.
- The text goes into the unit in the place of the old body. Types and static functions of the unit are visible in it.
- It can start with includes, data, types and helpers. It must hold exactly one function that is not static: the replacement.
- It can replace an `INCLUDE_ASM(...)` line, where the decompilation has no C yet.
- Many overrides are made by a tool from the original instructions. Their first lines say so. Change the tool's input, not the file.

Use an override for vector code, for access to the hardware and for calls into the platform layer. For all else a text fix is easier to keep.

A marker can be on the wrong function. `config/unbound_natives.txt` lists such functions: their address then leads to a trap or to a translation.

### Names and addresses

- The game's memory is one block of 64 MiB, mapped at a fixed address. The original data is loaded into it at the original addresses.
- A symbol such as `D_00960090` is the data at that address. Words that hold the address of a function lead to the native function.
- In game memory a pointer is a 32-bit game address. `P4_G2H` turns it into a host pointer and `P4_H2G` turns it back. `P4_FN_G2H` does so for functions.
- The rewriter does this for the game's units. It does not touch `src/`: there you must do it yourself. On Linux i386 without `P4_GUEST_FIXED_BASE` both
  are the same number, so a mistake shows only in the other builds.
- The parameter types of a call from `src/` must be those of the definition. A pointer where the definition has an integer is an error, and the reverse too.

### Libc

`include/p4pc/libc_rename.h` binds the game's calls to the original library's behaviour, not to the host's.

- `qsort` must leave equal entries in the PS2's order. Effects are drawn in that order and take random numbers, so another order changes the next fight.
- `printf` and `strtod` round as the original did.
- `sinf`, `cosf`, `powf` and the others are translations of the original code (`src/platform/ee_libm.c`).

`config/host_symbols_allow.txt` lists the host functions that game code may use. The build refuses others.

## Float arithmetic

The PS2's float unit differs from IEEE 754:

| Operation | PS2 |
|---|---|
| Multiply | Cuts the result off, toward zero |
| Add, subtract | Shifts the smaller number, keeps one extra bit, adds, then cuts off |
| Divide, square root | Rounds to nearest |
| Multiply and add | Two steps, each cut off. Never fused |
| Very small numbers | Become 0 |
| Infinity, NaN | Do not exist. A result that is too large becomes the largest number |
| Square root of a negative number | The root of its size |

A result that moves by one bit can change a camera curve or a random event.

### What the builds do

The game thread runs with "round toward zero" and with small numbers as 0 (`p4pc_fpu_ee_mode`). So a plain `a * b` is right. Do not cut results off by hand.

The rest depends on `P4_EE_FLOAT`:

- **ON**, the default for the PC: `tools/ee_float_cc.py` changes each add, subtract, divide and root while it compiles. The results equal the PS2's bit for bit.
- **OFF**, for the Vita and for the Linux build that stands in for it: add and subtract are the processor's own. They can differ from the PS2 when the operands have opposite signs.
  Divide and root are still rounded to nearest. Vector code rounds to nearest too, as NEON has no other mode.

Divide must stay to nearest. Cut off, 44 frames at a step became 43.999996, and an attack that waited for frame 44 never ended.

Other rules:

- Do not let the compiler fuse multiply and add. The builds pass `-ffp-contract=off`.
- Add the terms of a sum in the order of the original. `(a + b) + c` and `a + (b + c)` differ.
- Code in `src/` that repeats game arithmetic belongs to the target `p3portee`, which gets the same treatment.
- A thread that you start has the host's float mode. Set the game's mode there if it runs game code.
- The vector unit's helpers are in `include/p4pc/vu0.h`. The Vita's NEON versions (`vu0_neon.h`) must give the bits of `src/vu0.c`: run `tools/p3/tests/vu0_neon_test.c`.
- The PC tests of the float rules are `ee_add_inline.sh`, `ee_div_inline.sh` and `ee_sqrt_inline.sh` in `tools/p3/tests`.

## Stack layout

The original compiler and clang place locals in a different order. The decompilation guesses the size of a local from its use, and the guess can be too small.

- A write past such a local did no harm on the PS2. Here it hits another local or a saved register. The crash comes much later, and on one target only.
- A crash that comes and goes with the compiler or with an added log line is this defect, until shown otherwise.
- To find it, read the crash address, see which saved register held it, and look for the last callee that stores through a pointer to a local.
- Compare the size of the local with the original's stack frame. Then fix the size with a text fix.
- A read of a local that was never written gave the PS2 an old value. The builds fill locals with 0 (`P3_AUTO_INIT`), and the heap too.
  `-DP3_AUTO_INIT=pattern` makes such reads visible.
- `-DP3_DECOMP_EXTRA_FLAGS=...` adds a compiler option to all units of the game, and `P3_DECOMP_EXTRA_UNITS` limits it to some. Use a build folder of its own.

Structs in game memory must keep the PS2's layout. A port struct that mirrors one with a 64-bit member uses `P4_PS2_ALIGN64` and checks its offsets with `_Static_assert`.

## Timing and order

- The game's logic counts flips and vertical blanks. It must not depend on the host's clock.
- The game's random numbers are shared by effects and fights. An extra draw anywhere changes what follows.
- Game code that waits in a loop must let other threads run. See `p4pc_poll_devices()` in [the game's files](game-files.md).

## Before you hand in a change

1. Build for the Vita and for Linux. The checks run with the build.
2. When a check reports a new finding, fix the code. Add a row to its ledger only with a reason.
3. Run a scene that uses the changed code: see [input scripts](input-scripts.md).
4. When you take code from [sky2hook](https://github.com/tge-was-taken/sky2hook), name its source file in a comment.
