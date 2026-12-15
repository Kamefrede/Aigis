# HD texture packs

Orpheus can replace the game's textures with HD ones from a texture pack, such as P3HD ("Persona 3 FES: HD Overhaul Project",
GameBanana WIP 63624). It reads PCSX2 packs as they are and converts them once into its own format; it also reads packs made in that
format directly. The feature is **off by default**: with no pack set, the game draws exactly what it drew before (pixel-identical).

## For players

1. Get the pack and extract it anywhere outside Orpheus's folder. For P3HD 0.14 the folder Orpheus wants is
   `Base Mod/PCSX2 DIR/textures/SLUS-21621/replacements` (any folder above it works too).
2. Tell Orpheus where it is, in **one** of these ways:
   - `orpheus.ini` (next to your saves): under `[textures]`, set `pack = C:\Packs\P3HD\...\replacements`. Empty turns it off again.
     `--safe-mode` turns it off for one start, like every mod (docs/MODS.md).
   - RecompLauncher: pick the pack folder under **Add-ons**.
   - Command line: `p3pc --textures FOLDER` (for that run only).
3. Play. Orpheus converts each texture of the pack the first time the game shows it, in the background, and keeps it in
   `texture-cache` next to `orpheus.ini`: the cache grows with what you play (see "Disk use" below). To convert the whole pack at once
   instead, set `convert = all` under `[textures]` (in the background while you play; P3HD: about 5.35 GB, 4 to 8 minutes on a desktop,
   `orpheus.log` shows the progress, an interrupted conversion continues next time), or convert first, without playing:
   `p3pc --convert-textures FOLDER`.
4. HD textures appear a moment after a scene loads (the original is shown until the HD one is ready); there is no loading stall.
   Starting with a pack set takes no longer than without: Orpheus checks the pack's files by their size and dates, it does not read them
   at the start.

Notes:

- Leave PCSX2's "force bilinear" advice aside: Orpheus already filters linearly, with mipmaps.
- A mod that changes a texture (Aemulus, Reloaded-II) wins: the pack's version of the old texture no longer matches and is not used.
- Phones (Android) use the pack converted on a desktop to ASTC, the format phone GPUs read: see "Android" below.
- To free the space, delete `texture-cache`; it is made again from the pack when needed.
- Do not change the pack's files while the game runs: Orpheus admitted them as they were at the start, and a changed file stops the
  game at the next frame with a message (start again to use the new files).

### Disk use

| `[textures] convert` | what is converted | P3HD 0.14 in `texture-cache` |
|---|---|---|
| `used` (default on desktops) | each texture the first time the game shows it | grows with play: 326 MB (658 textures) after the three the P3HD measurements routes (title, Tartarus and a battle 161 MB; + Velvet Room 187 MB; + dorm and school 326 MB) |
| `all` | the whole pack, once, in the background | 5.35 GB (BC, desktop) / 5.35 GB (ASTC) |
| `none` (default on Android) | nothing; only a pack already converted is used | 0 (the copied pack only) |

The pack itself (4.4 GB) stays where you put it; Orpheus only reads it.

## Recolour one texture

The shortest way to change how one thing looks (the floor of Tartarus, a character's clothes, a weapon) is a texture pack of one picture. You need Orpheus
and its `orpheus-mods` program (see [Your first mod](../FIRST-MOD.md)); any image editor that saves PNG.

1. **Dump the originals.** Start the game with a dump folder and play until the thing is on screen, then quit:

   ```
   p3pc --texture-dump C:\p3dump
   ```

   Every texture the game uploads is saved once as a PNG in `C:\p3dump\textures\p4tex-v1\`, named by its key (64 letters and digits,
   e.g. `3fa9c1...e07.png`). `pcsx2-names.txt` beside them gives, for each key, the name a texture pack uses for it. (`--texture-dump` is off
   in safe mode. The pictures are the game's: never share them.) This includes the interface pictures: menus, portraits and the **battle
   party panel** (dump from a battle with the command wheel and party panel on screen). The game loads those in a way the dump does not
   trace to a disc file, so their line in `inventory.jsonl` records `"origin":"unknown"` and names the source by the texture's key; the
   PNG, its key and its `pcsx2-names.txt` line work in a pack like any other.

2. **Find your picture.** Open the folder with large icons and look for it. Note its file name without `.png` (the first 8 letters are enough).

3. **Make the pack folder.** `orpheus-mods texture-pack` copies the picture into a folder under the name the game matches:

   <!-- docs-example: dump p3dump 3fa9c1d2e4b5a6978877665544332211ffeeddccbbaa99887766554433221100 9a1c3e5f7b2d4f60-1b0e000000000000-00005993 -->
   ```console
   $ orpheus-mods texture-pack p3dump 3fa9c1d2 --out my-panel
   wrote my-panel/9a1c3e5f7b2d4f60-1b0e000000000000-00005993.png (texture 3fa9c1d2e4b5a697...): recolour this copy, then play with --textures my-panel
   ```

4. **Recolour the copy** in `my-panel` (keep its name and its transparency; the same size is simplest, a larger one works too: HD).

5. **Play with it:** `p3pc --textures my-panel` (or `pack = ...\my-panel` under `[textures]` in `orpheus.ini`). Orpheus converts the
   picture the first time the game shows the texture. `p3pc --orpheus-mods plan --explain --textures my-panel` lists the pack.

Notes: Orpheus plays **one** texture pack folder at a time: put all your pictures (and, if you like, an HD pack's files) into that one
folder. A mod that changes the same texture's game file (Aemulus, Reloaded-II) wins: the picture then no longer matches and is not used.
Share only pictures you made.

## For pack authors

### Native packs (the Orpheus format)

A native pack is a folder with:

- `p4texpack.idx`: a text index, version 1:

      P4TEXPACK 1
      target bc                          (or astc: what the blobs hold)
      blob <name> <source size> <source mtime>
      map <P4TEX-V1 key, 64 hex> <name>

  `map` names a texture by its **P4TEX-V1 key** (`docs/platform/content_packs.md`: SHA-256 of the decoded RGBA8 image and its canonical
  palette). The key changes by itself when a mod changes the base texture, so a pack never replaces a texture it was not made for.
  A `blob` whose name is a PCSX2 name (`<tex>-<clut>-<bits>`) is also found by that name: the PCSX2 name is the fallback key.
- `blobs/<name>.p4tx`: one texture each, little endian: `"P4TX"`, version 1, format (1 RGBA8, 2 BC1, 3 BC2, 4 BC3, 5 BC7, 6 ASTC 4x4 LDR),
  width, height, level count, flags (0), the byte size of each level, then the levels, largest first, the whole chain down to 1×1. Alpha is
  the port's: 0xFF is opaque (not the GS's 0x80). Any size works: texture coordinates are normalised.

The easiest way to make one: put your images in a PCSX2 pack layout and run `p3pc --convert-textures FOLDER [--astc] --cache OUT`; the
folder `OUT/texture-cache/<name>-<hash>/bc` (or `astc`) is a native pack. Its `map` lines fill in as the game meets each texture (Orpheus
has no disc walker for the TXD/TMX containers yet, so P4TEX-V1 keys are learned at the first hit; the PCSX2 name serves until then). A
dump made with `P4PC_TEXTURE_DUMP` lists P4TEX-V1 keys and PNGs of the originals (`inventory.jsonl`) to author against. Ship only your own
images, never the game's.

### PCSX2 packs

PCSX2 packs (`textures/<serial>/replacements`) work as they are. What Orpheus reads and how it matches them:

### How PCSX2 names a replacement

Read for interoperability only: PCSX2 is GPL-3, and no PCSX2 code is used. The sources were `GSTextureReplacements.cpp` and
`GSTextureCache.cpp` (`HashCacheKey::Create`, `HashTextureLevel`, `PaletteKeyHash`).

A replacement is named `<TEX>[-<CLUT>][-r<W>x<H>]-<BITS>.(png|dds)`:

- **TEX** is XXH3-64 of the texture as it sits in GS memory:
  - PSMCT32, PSMT8 and PSMT4 that are at least one block in each direction: the 256-byte GS blocks of the `2^TW x 2^TH` texture, in block
    raster order, each block in the GS's own byte layout.
  - Smaller textures, 16/24-bit formats and region textures: the expanded texels instead (one byte per index, or RGBA32 with TEXA applied).
  - TBP0 and TBW are **not** hashed. The key depends on the texels only.
- **CLUT** is XXH3-64 of the 16 or 256 CLUT entries in index order, 32-bit RGBA with the GS alpha (0x80 is opaque).
- **BITS** is `PSM | TW << 6 | TH << 10`, plus TEXA for 16/24-bit formats. Bit 14 (old TCC) is ignored.
- Hex numbers are not zero-padded.
- Names PCSX2 will not parse (`..._.dds`, `.temp.dds`, `.needsfix.dds`) are skipped, as PCSX2 skips them.
- **Mipmaps.** With hardware mipmapping on (the PCSX2 default), a mipmapped draw folds the mip levels into TEX, starting at the level it
  samples. The `-mipN` files are dump-only.

Replacement images keep the **GS alpha convention**: 0x80 is opaque, and P3HD's PNGs max at 128. DDS may be BC1/2/3/7 or 32-bit
uncompressed. The pack relies on PCSX2's bilinear filtering ("AMD: force bilinear"). Orpheus already samples with GL_LINEAR.

### What Orpheus does with a PCSX2 pack

`src/render/p4gl_texreplace.c` computes the PCSX2 name of a raster's pixels (8888, PAL8 and PAL4) on a texture pack worker; `p4gl_texpack.c`
then serves the file through the native cache (above). The steps:

1. **Rebuild the GS texels.** The raster's linear shadow becomes PSMT8 / PSMT4 / PSMCT32 texels. Non-power-of-two images are padded with
   zeros. 8888 alpha is un-doubled.
2. **Rebuild the CLUT.** It is read through the CSM1 swap: the raster palette is in GS CLUT memory order.
3. **Swizzle and hash.** The texels go into GS block order (the same layout `p4gl_nativetex.c` undoes) and are hashed with XXH3.
4. **Look the name up** in an index of the pack built by scanning the folder once.
5. **On a hit** the file's native blob (converted once, see "Converting") is uploaded as the raster's GL texture at its own size, compressed,
   with its mip levels. UVs are normalised to TW×TH, so any scale works. The im2d/atomic sampler binds it with LINEAR_MIPMAP_LINEAR.
6. **On a miss** (for example, a palette change to an unreplaced variant), the original upload path is used. A previously replaced
   texture is deleted first.

Frame, camera, movie and procedural rasters are excluded. The alpha-range pass culling is turned off for a replaced texture.

#### The alpha test of a replaced texture (as PCSX2 runs it)

PCSX2's hardware renderer decides whether a draw's alpha test can fail **before** it looks the texture up, and it decides from the
**original** texture (`GSRendererHW::Draw` calls `GSState::TryAlphaTest` with the range `GSState::CalcAlphaMinMax` takes from
`GSClut::GetAlphaMinMax32`: every entry of the 16- or 256-entry CLUT, times the vertex alpha under TFX MODULATE). When no fragment can fail
(or none can pass) it turns the test off for the draw and applies the outcome as frame / Z write masks. The replacement is found later; its
own alpha range can only turn the test off as well, never back on. So a replacement's alpha never meets the alpha test when the original's
CLUT decided it (PCSX2 v2.8.2 and master read the same).

Orpheus does the same for a replaced PAL8 / PAL4 texture (`p4gl_raster_replaced_alpha_range`; `replaced_alpha_test` in
`p4gl_atomic.c`, `im2d_pass_cull(..., replaced = 1)` in `p4gl_im2d.c`): the original's whole-CLUT alpha range, the vertex and material
alpha go through `p4gl_alpha_pass_cull` (its margins are on the safe side), and when every fragment passes the draw is one pass without the
test (colour and Z), when none passes under AFAIL FB_ONLY / RGB_ONLY it is the colour-only pass without the test. Otherwise (a CLUT that
straddles the reference, EQUAL / NOTEQUAL, a 32-bit original, border addressing, KEEP with every fragment failing) the test runs per
fragment on the replacement, as before. Unreplaced textures and the switch off take none of these branches.


#### P3HD `FIELD/low_alpha` (fixed)

P3HD's `FIELD/low_alpha` set (180 textures) deliberately carries alpha 125-126, just under the field's alpha test (TEST_1 0x517fb:
GEQUAL 0x7F, AFAIL FB_ONLY). Tested per fragment, as the prototype did, their colour was drawn without depth and the surfaces vanished
behind later draws (the cubbies, helmets, projector cart, window frames and curtain of Classroom 2-F). PCSX2 never tests them: the originals'
CLUTs (the disc palettes) pass GEQUAL 0x7F in every entry at vertex alpha 0x80 (a retail frame of the classroom, GS-dumped by p4hook, has
vertex alpha 0x80 on every 0x517fb draw; the CLUT side is shown by the result: the rule draws them, which it does only when the whole CLUT
passes), so the test is off and they write colour and Z, blended with As = 125-126 (2% see-through). With the rule above Orpheus draws them the same way:
Classroom 2-F shows them again, the other ten shots of the three routes are pixel-identical to the prototype's with the pack on, and all
eleven are pixel-identical with the switch off (the texture alpha fix, `<evidence>/`).


## How it works (maintainers)

`src/render/p4gl_texpack.c` (runtime, worker threads, index, the converter CLI), `p4texconv.c` (formats, conversion, encoders, the blob),
`p4gl_texreplace.c` (PCSX2 names), the hook in `p4gl_raster.c` (`texpackUpload`, `p4gl_raster_texpack_frame`).

- **Setting.** `[textures] pack` / `P4PC_TEXTURE_PACK` / `--textures FOLDER` (`P4PC_TEXTURE_REPLACE`, the prototype's name, still works).
  Unset: `p4gl_texpack_init` returns at its first call and nothing else of these files runs; `uploadRaster` is the unchanged path.
  Diagnostics: `P4PC_TEXTURE_LOG=<csv>` (one line per lookup result), `P4PC_TEXTURE_THREADS` (2), `P4PC_TEXTURE_CACHE=<dir>` (instead of
  the data folder), `P4PC_TEXTURE_CACHE_MB` (384: GPU-ready replacements kept in RAM for re-uploads), `[textures] convert` /
  `P4PC_TEXTURE_CONVERT` = `used` (the desktop default: a PCSX2 file is converted when its texture is first shown) | `all` (also the rest
  of the pack in the background) | `none` (the Android default: no conversion; blobs already in the cache or a native pack only),
  `P4PC_TEXTURE_TARGET=bc|astc`.
- **No stalls.** At an upload the game thread computes an XXH3-128 fingerprint of the converted pixels and palette and looks it up in its
  own cache: a ready replacement is uploaded at once (compressed: `glCompressedTexImage2D`, recorded by the render thread like any upload);
  otherwise the original is uploaded as without a pack and, the first time, a job is queued. Worker threads (below normal priority) compute
  the P4TEX-V1 key, look it up in the index, else compute the PCSX2 name and remember the pair, read the blob or convert the file, and post
  the GPU-ready image. Once a frame (`p4gl_context_present`) the game thread uploads finished ones (at most 48 MB a frame) into every raster
  still showing those pixels. A palette change re-keys; a miss after a hit restores the original.
- **Game state.** Replacements change only GL textures. Nothing the game reads back depends on them: the route steps, flips and the audio
  hash are identical with the pack on and off (below).
- **Alpha.** PCSX2 packs keep the GS alpha (0x80 = opaque). BC blocks are kept and their alpha endpoints doubled in place (BC2 values, BC3
  endpoints, BC7 modes 4-7 including rotated channels and p-bits); each changed block is decoded and compared with the source decoded and
  doubled texel by texel, and a BC7 block more than 2 off is encoded again (bc7enc). BC1-3 files without a full mip chain and PNG /
  uncompressed DDS files become BC7. Mips are made with `p4content_mips.c` (premultiplied area average).
- **Formats.** BC1-3 need `EXT_texture_compression_s3tc`, BC7 GL 4.2 or `ARB/EXT_texture_compression_bptc`, ASTC GLES 3.2 or
  `KHR_texture_compression_astc_ldr` (`P4GL_CAP_*`). A GPU without the blob's format gets RGBA8 decoded by the worker. The cache target is
  ASTC when the context has ASTC and no BC7 (phones), else BC.
- **ASTC encoder.** Orpheus's own (`p4tx_encode_astc_block`): one partition, endpoints along the principal axis refined by least
  squares, RGB direct with 3-bit weights for opaque blocks and RGBA direct with 2-bit weights otherwise, 8-bit endpoints, a constant
  block for one colour. Chosen to run on a phone (25-35 Mtexel/s a desktop core including decode and mips); its quality is below
  astc-encoder's (PSNR 40-63 dB against the decoded source on P3HD files). **Weakest case: UI images with hard alpha edges** (one
  partition and 2-bit weights blur a sharp cut-out edge inside a 4x4 block). Kept for now (owner, 12/13); to be revisited with
  astc-encoder (Apache-2.0, C++: the build would need a C++ compiler) when Android packs ship.
- **Mods gate.** The pack is one source of the shared mods gate (`src/platform/mod/modgate.h`, docs/MODS.md "One switch for all mods"): the
  loader puts `[textures] pack` / `--textures` into `P4PC_TEXTURE_PACK` after safe mode was decided, the gate scans the folder into the
  launch plan (not into the content checksum) or clears it (safe mode, a refused plan), and `p4gl_texpack_init` reads only the
  environment. A texture pack is presentation only, so the gate admits its files by **identity**: size, modification time and change time
  (creation time on Windows); the plan's file line holds a digest of those (`orpheus-file-identity 1`), never a hash of the bytes, so a
  start with P3HD reads none of its 4.4 GB (the other kinds are hashed, with the hash cache `mods-hashes.tsv` beside `orpheus.ini`: a start
  with unchanged files reads them from the cache; with `P4PC_CONFIG=none` there is no settings folder and so no cache). Every read of a file
  of the pack folder goes through `p4gl_texreplace_guard` (the gate's per-file identity check), on the worker threads: a changed file is
  refused at once (its bytes are not used) and the stop is **posted**; the game thread carries it out at its next frame
  (`p4gl_texreplace_guard_poll` = `p3gate_poll`, called from `p4gl_raster_texpack_frame`), never a worker (tests: `modgate_test`
  `drift-tex`, `drift-tex-worker`). The converted cache is Orpheus's own output and is not checked.
- **Keys.** The P4TEX-V1 format numbers of an upload come from one function, `rasterKeyFormat` in `p4gl_raster.c`, for both the dump
  (`P4PC_TEXTURE_DUMP`) and the pack's first-hit key, from the raster alone: a texture gets the same key in a dump (content tracking on)
  and in play (off). Every CLUT this port uploads is 32-bit in raster memory (P3's TMX loader `uttmxCreateRasterFromTmx` copies 4 bytes
  per entry into a 0x504 raster whatever CLUT format the TMX header names), so a palette is keyed RGBA8888; the RGB555-derived palette format
  of the schema came only from P4's TMX decoder's provenance (parked), which made play and a dump name those textures differently.
- **Interface pictures.** A raster upload without traced disc provenance is dumped too (origin `unknown`, its inventory `source` is the
  P4TEX-V1 key). Its PNG, key and `pcsx2-names.txt` line (from the same `p4gl_texreplace_raster_key` the pack reader uses) are exactly
  those of a known-source texture, so menus and the battle party panel can be recoloured and replaced like places and models. Framebuffer,
  movie, procedural and overridden rasters stay excluded.

## Measured with P3HD 0.14

Windows x64 hidden (a recent NVIDIA GPU Laptop, OpenGL ES 3.2, scale:3, P4PC_TURBO=1), the the P3HD measurements routes, against the PCSX2-name prototype
(`8e7c560da`, "A"); Linux x64 on <build-host> (llvmpipe). Evidence: `<evidence>/` (local-*/remote-* runs, `texpack-*.csv`, `sbs/`).

**Conversion, once** (`p3pc --convert-textures`, 4 threads, the pack and the cache on a USB disk):

| target | time | output | what happened |
|---|---:|---:|---|
| BC (desktop) | 454 s | 5.35 GB, 5,359 textures | 4,613 files kept their BC blocks (223.7 M blocks alpha-remapped in place, 7.4 M (3.3%) encoded again; largest kept difference 2/255); 746 encoded as BC7 (PNG, uncompressed DDS, DXT without mips); 32,629 mip levels made |
| ASTC 4x4 (phones) | 221 s | 5.35 GB | every file decoded and encoded (5,611 Mtexels, 44,220 mip levels made) |

The pack itself is 4.4 GB; most of P3HD's BC7 files (3,357 of 3,745) have no mip levels, which the cache adds.

**Same replacements.** Unique textures replaced per route, B (native) against A: title → Tartarus → battle 397 / 397, Velvet Room
328 / 328, dorm + school 474 / 474, the identical names; Linux x64 (cold cache, converting in the background) also 397 / 397. Pictures: the
title, Tartarus and battle shots differ from A by 0.3-0.8 / 255 on average (mips are filtered differently, BC blocks are remapped instead of
decoded); the Velvet Room and dorm/school shots also differ where A had the `low_alpha` artifact, which the texalpha rule (kept for native
packs: decided from the original's CLUT) removes (`sbs/dormschool-classroom.png`: off, A, B, difference x8).

**Pack off = main.** 11/11 shots pixel-identical with the switch off to the the P3HD measurements off runs (themselves identical to main `66e0dca12`).

**Game state.** Route steps and flips (the input-state lines) identical on and off: 206/206, 84/84, 241/241 lines on Windows, 206/206 on
Linux; the Linux audio hash is the same on and off (`3f707ca2…`, 11,313,702 samples).

**Frame time** (whole route, mean / worst frame / frames over the hitch limit):

| route | off | A (prototype) | B (native, warm cache) |
|---|---|---|---|
| tart | 1.83 ms / 108 ms / 2 | 5.55 ms / 1,812 ms / 18 | 1.96 ms / 108 ms / 2 |
| velvet | 1.55 ms / 97 ms / 0 | 3.61 ms / 609 ms / 8 | 1.64 ms / 109 ms / 2 |
| dorm + school | 1.28 ms / 110 ms / 2 | 4.22 ms / 753 ms / 30 | 1.39 ms / 107 ms / 2 |

(The 97-110 ms frame is the first one, in every run.) The first run with a cold cache read from a USB disk: worst frame 168 ms, and a
replacement shows up 0.1-2 s after its scene (HDD reads); warm: 0-59 ms.

**Memory.** Replacement textures in GPU memory: 153 MB (tart), 147 MB (velvet), 249 MB (dorm/school) compressed, against 613 / 587 /
995 MB as the RGBA8 of A. The RAM cache of ready replacements is capped at 384 MB. Linux peak RSS 252 MB off, 1,134 MB on (llvmpipe holds
textures in RAM and gets RGBA8; the two workers were converting the pack in the background at the same time).

**Linux / llvmpipe.** A software renderer gets RGBA8 decoded by the workers: llvmpipe decodes a BC7 texel at every fetch, and a mipmapped
2048² bust-up froze a frame for minutes.

### the texture pack work (the maintainer's decisions of 12/13)

Evidence `<evidence>/`; Windows x64 hidden as above (scale:3), Linux x64 on <build-host> (llvmpipe), the same three routes.

- **Start time with a pack.** The gate admits the pack by identity from the directory listing: `plan: ... 5420 texture files by
  identity, in 68 ms` (P3HD on the USB disk; it was 107 s cold / 15 s warm hashing the 4.4 GB, and 60 s with one stat per file). With New
  Moon's Aemulus output as well, in a settings folder: first start 124 files hashed (24 MB) in 12.6 s (cold USB reads), the next starts
  `0 files hashed, 124 from the hash cache` in 31 ms.
- **Same replacements.** Linux x64, cold cache, `convert = used`: 397 / 397, 328 / 328, 474 / 474 unique textures, the same names as
  the texture pack work. Windows x64 at real time (`P4PC_TURBO=0`): 397 / 397 and 474 / 474 (warm), 328 / 328 (cold, `used`); never a texture
  the texture pack work did not replace. Under `P4PC_TURBO=1` a route ends seconds after its last scene, before the workers have looked up its last
  textures (with a cold `used` cache every first sight is a conversion): those runs show subsets, never a different texture, as the
  the texture pack work binary does on the same cache today.
- **Game state.** Input-state lines identical on and off on all three routes on Windows x64 and Linux x64 (`P4PC_TURBO=1`), and the Linux
  audio hashes identical on and off (tart `3f707ca2...`, velvet `116d6b9f...`, dorm + school `bd2d1285...`). At real time the tart and dorm +
  school lines are identical too; the Velvet Room's are shifted by 2 flips from one disc load on (that load finished earlier in wall time;
  two off runs agree), the steps and their order the same.
- **Off and safe mode.** Pack unset: the 11 shots of the three routes pixel-identical to the texture pack work's off runs (= main); safe mode with the
  pack set: the 11 shots pixel-identical and the state lines identical. Route matrix (ng, visit, fn430 on lx, w32, w64, l64, `--strict`
  against main `66e0dca12`): **PASS, identical** with the pack unset, and with `P4PC_SAFE_MODE=1` + a pack set (every run says SAFE MODE).
- **Keys.** A run with `P4PC_TEXTURE_DUMP` and the pack: the 63 textures the dump keyed (PAL8 and PAL4, palette format 1) have the same 63
  P4TEX-V1 keys in the pack's log of that run and in a play run without the dump. The P3 dump keys the textures whose disc provenance it
  sees (the TXD ones); the TMX loader's rasters carry none. (At this commit they were not dumped; a later update added untraced uploads as
  origin `unknown`, including the interface pictures, so textures of the battle party panel are dumped and can be recoloured.)

## Android

Built for Android arm64 only (no device run: the S20+ is locked). GLES 3.2 has ASTC, so the cache target there is ASTC 4x4; a GPU that
also has BC7 (some Adrenos) gets BC. Mali (Exynos S20+) has no BC at all.

**The way to play a pack on a phone: convert on a desktop, copy the result.**

1. On a Windows or Linux PC with Orpheus: `p3pc --convert-textures FOLDER --astc --cache OUT` (P3HD 0.14: 221 s on 4 threads, 5.35 GB).
   The folder `OUT/texture-cache/<name>-<hash>/astc` is a native pack (`p4texpack.idx` + `blobs/`) in ASTC 4x4, the format of phone GPUs.
2. Copy that `astc` folder to the phone (USB, any folder the app may read).
3. Set it as the pack: `[textures] pack = <the copied astc folder>` in the app's `orpheus.ini`. The Android launcher has no pack-folder
   picker yet: Android's folder picker hands back a content URI, not a path, so a picker means storage-access plumbing in the launcher and a
   path bridge in the native side, more than this change; noted for later.

The phone then reads blobs only: nothing is converted there. A PCSX2 pack set on a phone is **not** converted by default
(`[textures] convert = none` is Android's default; the log says how to convert it on a desktop): converting on the phone would take an
estimated **15-25 minutes** of background work (the desktop ASTC conversion is 25 Mtexel/s a thread; a phone's big cores are roughly 2-3
times slower, with 2 low-priority threads) plus reading the 4.4 GB pack and writing 5.35 GB to the phone's storage. `convert = used` or
`all` turns it on for players who want it anyway.
