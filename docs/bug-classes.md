# Bug classes of the decompiled code

The decompiled C was written to give the original PS2 code. On another processor the same C can do something else. The classes below are defects
that the port met. Comments in the sources cite the numbers, so a class keeps its number.

Many of them come from the calling convention. On the PS2 each argument has its register, a function leaves its result register as it likes, and a register that a
call does not set still holds the caller's value. Other processors do not work that way, and the C does not say what the original relied on.

A fix is a row in `config/mirror_fixes_late.txt` unless the entry says otherwise. [Working on the decompiled code](porting.md) explains such rows, the mirror and the
rewriter. The translator (`tools/p3/mips2c_ee.py`) makes C from the original's instructions where the decompilation has no usable C.

## Calls and results

### 1 and 19. A result that the C does not return

- Shows as: a wrong pointer or number right after a call, or a wait that never ends.
- Cause: the function is `void`, or one path has no `return`. The original left the last call's result in the result register.
- Fix: return that value. Read the original's order of store and call from the raw instructions.
- Check: `tools/p3/audit_returns.py`, in the build. `audit_results.py` for the `void` functions.

### 2. Float and integer arguments in another order

- Shows as: arguments shifted by one, a float read as a pointer.
- Cause: floats and integers have registers of their own on the PS2, so their order in the C does not matter there.
- Fix: write the order of the definition, in tables of functions too.
- Check: `tools/p3/check_abi.py`, in the build (`call-order`).

### 3. A 64-bit argument that is really 32 bits

- Shows as: the argument after it is wrong on a 32-bit processor.
- Cause: the decompiler wrote `u64` for a register that holds 32 bits.
- Fix: declare the true width. The software routines for `double` do take 64 bits.
- Check: `check_abi.py` (`u64-param`).

### 4 and 11. A float result read as an integer, or the reverse

- Shows as: an angle or a length that is garbage.
- Cause: the declaration in the calling unit names the wrong result type.
- Fix: declare the callee as it is defined.
- Check: `tools/p3/audit_callview.py`.

### 5, 10, 17 and 18. An argument that the C leaves out

- Shows as: a callee that reads garbage, often in a callback, a wrapper or a table of functions.
- Cause: the original left the argument in its register, and the C calls `f()` without it.
- Fix: pass the argument. The build does so for simple wrappers by itself. `tools/p3/audit_arity.py` tells which value reaches the call.
- Check: `check_abi.py` (`call-count`, `table-call`, `indirect-call`) and `check_translation_arity.py`, both in the build.

### 6. A callback with a guessed signature

- Shows as: a wrong argument in a call through an address, in translated code.
- Cause: the translator takes each register that was set as an argument.
- Fix: give the signature in the translator's input, an `icall` row in `tools/mips2c/p3_*.spec`.

### 9. A struct returned by value

- Shows as: a stack that is off by a word after the call.
- Cause: the C returns a struct, but the original passes the place for it as the first argument.
- Fix: pass the destination.
- Check: `check_abi.py` (`sret`).

### 12. A float passed to a function without a prototype

- Shows as: a wrong float in the callee. Later arguments shift.
- Cause: C turns the float into a `double` when no prototype is known.
- Fix: declare the callee before the call.

### 13 and 27. `printf` without its value, or with the wrong type

- Shows as: a very long number, a text that runs into the next object, a crash far away.
- Cause: the original left the value in a register. The C calls `sprintf(text, "%d")`.
- Fix: pass the value.
- Check: `check_abi.py` (`varargs-count`) for literal formats. `tools/p3/audit_nofmt.py` for formats that are variables.

### 20. A narrow result read as a full register

- Shows as: a test that is true on one build and false on another.
- Cause: a function returns `u8`, `s16` or `bool`, and a caller behind a function pointer reads 32 bits. The upper bits are old.
- Fix: `tools/p3_narrow.py` widens such results in the mirror. In `src/`, use the callee's true type.
- Check: `check_abi.py` (`narrow-return`).

### 34. An argument in another register on 32-bit ARM

- Shows as: a colour, a counter or a file position that is garbage on the Vita only. The Linux build is right.
- Cause: the call passes 64 bits and the function reads 32, or the reverse. ARM puts 64 bits in an even pair of registers, so after one other argument they go to r2 and r3
  while the function reads r1. x86 finds the low half in the same place. A small struct is no danger by itself: clang passes 4 bytes in one register with and without a
  prototype. The rewriter made 64 bits of each one, and only a prototype made them narrow again. It hid the effects of ailments in a fight.
- Fix: declare the callee as it is defined. In translated code, give the callee a `sig` row with `l` for a 64-bit argument. The rewriter now uses the width of the definition.
- Check: `tools/p3/arm_calls.py`, in the Vita build. It compares each call with its callee in the LLVM IR of the rewritten units. The older checks do not see the class:
  `audit_callview.py` reads the mirror before the rewriter and for i386, `audit_prototypes.py --classes` counts every integer width as one register, and `check_abi.py`
  reads the text only. Accepted findings are in `config/arm_call_ledger.tsv`. Calls through pointers are not compared.

## Objects and memory

### 7, 14, 15, 16 and 28. Two objects for one word of the game

- Shows as: a table that is always empty, a counter that never moves, a pointer that is NULL.
- Cause: the original has one word at one address. The C has a variable of its own, or the same word has two names. The right value is in the game's memory, and the C
  does not read it.
- Fix: give the name its address in `config/port_symbols_statics.txt` or `config/port_symbols_named_statics.txt`.
- Check: `tools/p3/audit_statics.py` and `audit_statics_xunit.py`. `audit_ronly.py` finds objects that are read and never written. `audit_datafn.py` finds data names
  that are functions.

### 33. Two objects of the RenderWare library on one word of the game

- Shows as: an object that works alone and breaks beside another kind. A list gives a pointer that is no object, or 12 bytes beside a new object become 0.
- Cause: the library's symbol file gives a variable its neighbour's address. The name for a light's link in a clump had the word of the camera's link: every light
  wrote past its end, and `RpClumpDestroy` of a clump with a light wrote through address 0. The original has a word for each and no dead link.
- Fix: read which word the original's instructions use, and correct the name with a row in `config/p4rw_fixes.txt`.
- Check: `tools/p3/p4rw_bind.py`, in the build, stops at two named variables on one word. `tools/p3/tests/clump_light_test.py` tests the lights of a clump, and
  `tools/p3/routes/light-room.route` enters and leaves the room with such a clump.

### 8. A local that is read before it is written

- Shows as: a result that changes with the compiler or with unrelated code.
- Cause: the original read an old stack word, which happened to do no harm.
- Fix: a start value in `config/mirror_zero_init.txt`. The builds also fill all locals with 0 (`P3_AUTO_INIT`).
- Check: `tools/p3/audit_uninit.py`.

### 21. The host's math library

- Shows as: sound or a curve that differs in the last bit between two systems.
- Cause: `pow`, `cos` and others differ between libraries. The game thread's rounding mode makes some of them much worse.
- Fix: use the original's functions for the game and `p4snd_detmath.c` for sound. Put `p4pc_fpu_host_enter` and `p4pc_fpu_host_leave` around a
  library that expects the normal mode. Where the original's arithmetic is known, write it out: the films' sound was the same everywhere and still wrong, because the
  library rounded a coefficient that the original cuts (`src/movie/adx_dec.c`).
- Check: `config/host_symbols_allow.txt`, in the build, for game code.

### 22, 25 and 26. Heap memory that nobody has written

- Shows as: a fight or an effect that goes another way after an unrelated change, or on another build.
- Cause: the game reads a block as its last user left it, and draws random numbers from what it finds. The port's own blocks are in the same heap. Their sizes and the
  bytes they leave differ between a 32-bit and a 64-bit build.
- Fix: the heap is filled with 0, as the locals are (class 8). `P4PC_HEAP_ZERO=0` turns this off, for a comparison only.
- Look for it with: `P4PC_HEAP_CHECK=2`, which fills new blocks with 0xCD. Mode 1 finds only writes outside a block and writes after its release.

### 36. A write into memory that the game has already freed

- Shows as: nothing on most runs. If the block has a new owner, that object breaks.
- Cause: the original frees an object while a task still points at it, or destroys a frame before the atomic that hangs on it.
- Fix: take the object off its user before the release, or change the order (the `fades1` and `order1` rows).
- Look for it with: `P4PC_HEAP_CHECK=1`. Tests: `tools/p3/tests/freed_memory/`.

### 23 and 24. An access outside an array

- Shows as: a search that always succeeds, a loop that never ends, code that is missing.
- Cause: the original read past a table and found harmless bytes. clang may assume that this never happens, and drops the test after it.
- Fix: give the array its true size and content.
- Check: `tools/p3/audit_bounds.py`, in the build, with `config/bounds_ledger.tsv`. It also finds copies of unknown length into a fixed buffer.

### 29. A local buffer or struct that is too small

- Shows as: a wild pointer after a call returns. It comes and goes with the build.
- Cause: a callee stores more than the C's local holds. On the PS2 the extra bytes hit an unused word. This holds for `sprintf` of a name into 8 bytes, and for a local
  vector of two floats where three are stored.
- Fix: the size from the original's stack frame.
- Check: `tools/p3/audit_smallbuf.py` for strings. For others, change the layout with `-DP3_DECOMP_EXTRA_FLAGS` and compare two runs.

### 35. A cache of the port that outlives the game's block

- Shows as: a shape drawn with the outline of another, after a page or a scene changed quickly.
- Cause: the port keeps a copy by game address. The game frees the block, and the next object gets the same address and the same counts.
- Fix: drop the copy when the heap reports the block, through `p4pc_heap_observer_add` in `src/platform/kernel_heap.c`.
- Check: `tools/p3/tests/heap_observer_test.c` tests that each way to free a block is reported.

## Game addresses and host pointers

These show on every build whose pointers are not game addresses. The Vita is one.

### A pointer where a game address is due

- Shows as: a crash at an address that looks like a cut or shifted pointer.
- Cause: code in `src/` declares a pointer where the definition takes a 32-bit word, or the reverse.
- Fix: declare it as the definition does, and convert with `P4_G2H` and `P4_H2G`.
- Check: `tools/port64/seam_calls.py`, in the build, with `config/seam_ledger.tsv`.

### The address of a function in an integer

- Shows as: a jump into the game's data.
- Cause: a function's address was converted as if it were data. A cast through `void *` hides it from the rewriter.
- Fix: cast to the function type directly. In `src/`, use `P4_FN_G2H`, or `p4_fn_g2h_sig` with the signature of the call.

### A host pointer in a list that the game reads as addresses

- Shows as: a list or struct whose first values are wrong from its declaration on, while values assigned later are right.
- Cause: the rewriter did not see the initializer. clang's JSON files the children of an array initializer that is shorter than its array (`T *a[4] = {p, q};`)
  under `array_filler`, not `inner`. The elements stayed host pointers, and each read translated them again.
- Fix: `lift_array_filler` in `tools/port64/gptr_rewrite.py`. The rewriter stops when clang lists children under any other key.
- Check: the compile step of `tools/port64/unit64.py` and `tools/p3/p4rw_unit64.py` fails on a pointer in a word, or the reverse. Those errors must follow
  `-Wno-everything`, which takes back the ones before it. `tools/p3/tests/gptr_initializer_test.py` tests each form of initializer.

### Types that change with the target

- `long` has 32 bits in the game and 64 bits on Linux and Android. A rule must go by width, not by name.
- A struct of two floats goes in one integer register on one target and in two float registers on another. This matters in calls through a pointer.
- A negative float that becomes unsigned gives low bits on the PS2 and 0 on ARM. Convert through a signed type first.

## Translated code

### A float result that nobody takes

- Shows as: on Linux i386 only, float results that are right eight times and then wrong.
- Cause: the declaration says `void`, so the result stays on the processor's float stack, which has eight places.
- Fix: declare the float result, also when it is not used.
- Check: `check_translation_arity.py`, in the build (`X87-LEAK`).

### A function that was never translated

- Shows as: a `TRAP` line in the log with its name and address. The game stops there.
- Fix: add it to the translator's input and run `tools/p3/regen_ee_overrides.py`, or write an override.

## The platform

### 30. A process that dies with work on the GPU

- Shows as: on Windows, memory of the system that is lost until a restart.
- Cause: the process was killed while the driver had frames to draw.
- Fix: end the game in an orderly way. Every path that ends the process must finish the GPU's work first.

### 31. A conditional call on the Vita

- Shows as: a crash on the real console only. A register holds the result of an earlier call. Vita3K runs the same file well.
- Cause: in ARM mode clang can write a call as `bleq f`. Its relocation is `R_ARM_JUMP24`, and the Vita's loader makes a plain conditional jump of it. The return address
  is not set, so the callee returns to an old one. The loader's part is inferred from two crash dumps.
- Fix: the game's code is compiled as Thumb-2 (`-mthumb` in `cmake/vita-flags.cmake`). Its calls, conditional ones too, have the relocation `R_ARM_THM_CALL`,
  which the loader applies correctly.
- Check: `tools/p3vita/check_cond_bl.py`, in the build.

### 32. A kernel call of the port that returns another value than the PS2

- Shows as: a load that never finishes, after a late frame or a long read.
- Cause: the PS2's thread calls return the thread id, and the game compares it. The port returned 0, so the sound library's handshake never ended and the loader's
  thread did not run again.
- Fix: return the PS2's value, success values included, in `src/platform/kernel_thread.c`. Do not change the game's comparison.
- Check: `tools/p3/tests/adxm_vsync_host_test.sh`.

## Tracing a new crash

1. Take the address from the log and find the function.
2. Look at the caller first. Most defects are in the call, not in the function that crashes.
3. Compare the C with the original instructions at the call: which registers are set, which are read, what is done with the result.
4. Search for other places with the same fault, and fix them all.
5. Run on another build. A crash on one build only points to class 8, 20, 26 or 29.
6. If it is a new class, add a check to the build and an entry here.
