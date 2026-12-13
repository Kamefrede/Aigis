# Widescreen (video.aspect = 16:9): the game laid out for 16:9, after the community PCSX2 patch

**Status: EXPERIMENTAL.** `video.aspect = 16:9` (or `auto` on a 16:9 window) makes Orpheus lay the game out for a 16:9 frame the way the community
PCSX2 widescreen patch for the US disc (`SLUS-21621`, CRC `94A82AAA`) does, and it matches that patch's picture closely in the scenes of
[Proof](#proof-against-the-patched-pcsx2) (the field, the Tartarus Entrance with its Dark Hour HUD, the camp menu with the S.LINK pages, the Velvet Room with Igor's and Elizabeth's busts and the fusion menus, the title, the opening movie).
It stays EXPERIMENTAL because the battle HUD, the Tartarus floor select, the Shuffle Time panels, the Arcana card and the Dark Hour clock have not been compared
with the patched PCSX2 yet ([Known gaps](#known-gaps)). The default, `4:3`, is untouched: the build behaves byte for byte as without these changes (`tools/p3/matrix.sh`, below).

## Credit

The patch is the work of **nemesis2000, devina, CeruleansBlue, Arapapa, The Calculator and Alexankitty**: the `[Widescreen 16:9]` group of
[`patches/SLUS-21621_94A82AAA.pnach`](https://github.com/PCSX2/pcsx2_patches/blob/main/patches/SLUS-21621_94A82AAA.pnach) in the `pcsx2_patches` repository (the
rows name the author of each fix in their comments: X-FOV by CeruleansBlue, the FMV fix by Alexankitty, the menu, popup-portrait, card, battle and title fixes by Arapapa, the
Tartarus offset by The Calculator). That repository has **no licence file**, so the patch is used here **as a specification only**: it says which values and behaviours of the
retail game change at 16:9 and by how much. Every change in this port is ordinary C of our own against the decomp's source; none of the patch's MIPS code caves is copied or
shipped, and the patch file is never stored in this repository (`tools/p3/oracle/ws_pnach.py` fetches it when a retail reference is made). THIRD_PARTY.md repeats the credit.

## What the patch does, and what that means for the port

The PS2 draws a 640x448 frame. The patch leaves that frame alone and asks PCSX2 to show it stretched to 16:9 (`gsaspectratio=16:9`); the game is then changed so that the stretched
picture looks right:

* **The 3D view is 16:9** (`gAspectRatio`, the pooled `4/3` at `0x007cad1c`, rewritten to `16/9`): the view window is wider, the 640 columns hold a wider slice of the world.
* **The interface keeps its 640x448 coordinates**, which the display stretches by 4/3. Layers that must not look fat are drawn 0.75 as wide (a `* 0.75` on the width or on every
  x of the quad, a `0.75` scale factor, a 4/3 smaller constant) and their x constants are moved to where the picture should have them. A layer the patch does not touch is
  stretched: dialogue windows, message text and the like are wider than at 4:3 in the patched PCSX2 as well.

So the right port is not a re-layout of the interface in the renderer (what the `video.aspect` code of the Persona 4 port did, and what is still there for other shapes: below).
It is the same two things:

1. **In the game** (`config/widescreen_sites.tsv`, applied to the decomp mirror by `tools/p3/p3_widescreen.py`): each place the patch edits is a source row on the
   function that owns the address ([table](#the-rows)). Every row is guarded by `p3ws_active()` and does nothing at 4:3.
2. **In the renderer**: the 640x448 canvas is drawn over the whole 16:9 target (every 2D draw is the `FILL` layout: a pure horizontal stretch by 4/3 of the 640 columns to the
   853x448 sample grid, no 4:3 rule, no clipping), the 3D camera is **not** widened by the renderer any more (`p4gl_aspect_camera_begin`/`_end` return at once: the game
   already built a 16:9 view window; widening it again by the canvas's 4/3 showed the lounge 4/3 times as wide as the patch does: first test run, `remote-ws1-lounge169_lounge.png`), and the canvas stays 16:9 whatever the window does.

`p3ws_active()` (`src/platform/config/p3_widescreen.c`) is decided once, when the settings are read (`16:9`) or at the first measure of the window (`auto`: within 2 % of 16:9 turns it
on, any other shape leaves it off), and kept: the game builds its camera and places its layers for one shape of frame, which is why `video.aspect` needs a restart. With `auto` on
another shape, or with any other `video.aspect` than `16:9`, nothing of this applies: `auto` keeps its earlier behaviour (the renderer's horizontal-plus camera with a centred
4:3 interface; the layout rules of `src/render/p4gl_im2d.c` that were written for Persona 4 draw callbacks match nothing in Persona 3, `docs/p3/literal-audit.md`, and stay inert; the
16:9 layout bypasses them: `im2d_canvas` forces `FILL` first).

## How a row is written

`config/widescreen_sites.tsv`, one change per line: `kind  patch rows  scope  nth  old  new  note`. `lit` swaps a literal for `(p3ws_active() ? NEW : OLD)`; `stmt` replaces a
text of the function (written with `p3ws_active()` in it); `add` appends a small accessor to a unit (`p3ws_menu_open()` reads `gCampSpriteSetupTask`, `p3ws_fade_active()` reads
`sFadeActive`: the two states the patch tests with its `E0` conditional rows). The scope is the function by its `// FUN_<addr>` marker or, for a `static inline` helper, by name;
`nth` is the n-th occurrence in source order, which is the n-th retail instruction the patch changed (checked by the instruction's neighbours). `python tools/p3/p3_widescreen.py
--check [--decomp DIR] [--elf SLUS_216.21]` applies every row to the decomp's text in memory and, with the retail executable, checks that each literal row replaces the literal
the patch's `lui` replaces (100 rows, 0 problems on the decomp and on the generated mirror). The build applies the pass after the late mirror fixes
(`gen_port.py mirror`: "applied N 16:9 rows") and dies when a row stops matching, so a decomp bump cannot silently drop one: after a bump run `python tools/p3/p3_widescreen.py --check`
(it names each row that no longer finds its text or its n-th literal) and fix the rows against the new C; `--selftest` checks the pass itself.

## The rows

`docs/p3/WIDESCREEN-ROWS.tsv` has **every row of the patch's section (203 `patch=` rows)**: the address, the decomp function (gate 612 names), the retail original and the
patched word with their disassembly, what it means and which rows of `config/widescreen_sites.tsv` implement it. The table below is the same by feature (the line numbers are
those of the `.tsv`). `0.75` is the 4/3 compensation of the stretch.

| Retail address (patch) | Decomp function (gate 584) | Retail original -> patched | Meaning | Orpheus implementation |
|---|---|---|---|---|
| `007cad1c` | data word `gAspectRatio` (`kwln.c`), read by `kwlnInitRenderer` (`0x197350`) and `K_View_SetFov` (`0x1a4580`, `k_lbox.c`) | `4/3` (`3faaaaab`) -> `16/9` (`3fe38e38`) | the view window of every perspective camera is 16:9 wide (`viewWindow.x = A * y`); the 3D shows 4/3 more width at the same height | rows 4, 5: `1.7777777f` (the patch's bits) where retail loads the word |
| `003bb94c`-`003bb984` | `MT_Scene_ApplyCameraResource` (`0x3bb7a0`, `Scene/mt_sceneFunc.c`) | `K_View_SetFov(camera, fov)` -> `fov / 1.2578125` (`3fa10000`) | event cameras were framed for 4:3: they zoom by 1.2578125 so the sides show the 4:3 width plus about 4 % | row 6: `p3ws_scene_fov()` (`video.cutscene_fov = wide` leaves the event FOV alone) |
| `004aa444`, `004aa460`, `000c0090`-`000c00a0` + `E0` rows on `007cded4` / `007cdf48` | `func_004aa410` (`0x4aa410`, Rt2d setup, `rw/rpworld.c`; the generated override `overrides/004aa410.c`) | model scale `2.0` -> `2.65625` while a fade runs; the x extent `vw.x * 2` -> `* 0.75` unless the camp menu is open | the screen-space models (the Dark Hour clock, popup portraits and cut-ins, the Shuffle Time panels) are 0.75 as wide; the fade's wipe is larger so that it still covers the picture | rows 7, 8 on the translated text (`p3ws_fade_active()`, `p3ws_menu_open()`) |
| `00106e30`-`00106e4c` | `H_Chrdsp_RequestBust` (`0x106860`, `h_chrdsp.c`) | `layerScaleX = 1.0` -> `0.75` | bust-ups (conversation portraits) are 0.75 as wide | row 9 |
| `0010afc8`-`0010b028`, `00698ebc`-`00698ee0` | `H_SfdPlay_UpdateTask` (`0x10a860`, `h_sfdply.c`) | movie quad: type 5 `x 0..640, y 0..448`, type 6 `y 40..408` -> type 5 `x 80..558.75, y 0.125..448`, type 6 `x 31..609.25, y 0.125..450` | the movie is a 4:3 picture in the middle of the 16:9 frame (the right edges, `0x440bb000` and `0x44185000`, are written by the patch's unaligned `sw`) | rows 10-25 |
| `0010b0e4`, `0010b0e8` | same | `uMax = (maxWidth + 1) / tex` -> `maxWidth / tex` | 1 px tiling fix: the last texture column of the movie is not drawn | row 26 |
| `00114390` + cave `005a1d68` | `H_Maestro_DrawTexturedRect` (`0x1140d0`, `h_cutin.c`: textured quad at x, y, w, h) | quad x -> `x * 0.75` | S.LINK community 2D characters, cards, the Tartarus floor sprites: left-anchored 3/4 width; the callers' x constants below place them | row 27 |
| `00115148` + cave `000c00b0` | `H_Maestro_DrawTexturedRectOriented` (`0x114e70`, `h_cutin.c`) | quad x -> `x * 0.75` | S.LINK community cards #2 | row 28 |
| `00112b94` + cave `000c00d0`, `E0` row on `007cdf48` | `campD8DrawSpriteNode` (`0x1127d0`, `h_cutin.c`) | width override `w` -> `(3 * w) >> 2` while the camp menu is open | in-game menu portraits | rows 29, 30 |
| `0020caf4` + cave `005a1d50` | `pscBuildModelMatrix` (`0x20ca90`, `Main/Social/gc_model.c`) | `scale.x` -> `* 0.75` | Shuffle Time card fix | row 31 |
| `00347b38`, `00347b50` + cave `000c0020` | `mdlEffectRenderFlares` (`0x3473b0`, `Graphics/Model/mdlEffect.c`) | flare layer `halfWidth = 2.0 * ...` -> `1.5 * ...` (height unchanged) | flare effect | row 32 |
| `0022d7c4`, `0022d804`, `0022d904`, `0022dd98`, `0022dd58` + caves `000c0030`-`000c0088` | `bppPanelUpdateLayout` (`0x22c8a0`, `Main/Battle/Panel/bpp_panel.c`: the battle party panel) | `frameQuad[0].x 30 -> 40`, widths of `frameQuad[0]`, `[1]` (and `[2]`, which reuses the rect) and of the condition icon `* 0.75`, the icon's `x 116 -> 104` | head portraits and emoticon (right side, in battles) | rows 33-35 and the auto row for `116.0f` |
| `003c90ac`, `003c9084`, `003ab7f8` | `fclMiscDrawSlotSprite` (`0x3c9000`, `Event/Fcl/fclMisc.c`), `itfPnlDrawAssist` (`0x3ab320`, `itfPanel.c`) | `xScale 4096 * s` -> `3072 * s`; the `sprite->x` store removed; the slide amplitude `64 -> 0` | the left-top popup portrait in battles | row 36, auto rows for `4096` and `64` |
| `0011cb14`, `0011cbc4`, `0011d118`, `0011d7f4`, `0011e0dc` | `h_campUpdateRootMenuEntryEffect` / `...EntryTransition` / `...EntryFadeOut` / `...SelectionEffect` (`0x11c880`, `0x11cfb0`, `0x11d6d0`, `0x11dfe0`, `Camp/h_camp.c`) | `border->x = 428` -> `480` | the camp root menu's main character x | auto rows |
| `00125e94`, `001260c8`, `0014ca5c`, `00160914`, `00160b64`, `0018a744` | `h_campStatusUpdatePcStatusPartsTask`, `h_campUpdateNewItemTask`, `h_campSkillUpdateSkillDrawTask` and its inlined `campSkillOverlayDraw`, `h_permixefcUpdateMixWord5DrawTask` | `428` -> `480` | main character x in the status, new item, skill and calendar pages | auto rows, 2 rows for the skill page |
| `0012633c`, `00126530` | `h_campStatusUpdatePcStatusPartsTask` (`0x125d70`) | `sprite->x = 449` -> `501` | status page main character #2 | rows 43, 44 |
| `00164d84`-`00166548` | `h_campFrStatusUpdatePartyStatusDrawTask` (`0x164920`, `Camp/_h_camp_fr_status.c`) | `358` -> `432` (five sites) | partner character x | auto rows |
| `00126890`, `001268b0` | `h_campStatusDrawViewport` (`0x126710`) | `vertices[1].u = 1.0` -> `1.3359375` | main character's shadow in the menu | row 45 |
| `00126ca4`-`0012729c`, `00164cf0` | `h_campStatusUpdatePartsTask` (`0x1269a0`), `h_campFrStatusUpdatePartyStatusDrawTask` | `188` -> `304` (seven sites), partner's `188` -> `408` | status page shadows | auto rows |
| `003a0374`, `003a0448`, `003a0060` | `evtMessageUpdateCardEffDrawProcTask` (`0x3a0220`), `evtMessageDrawCardFlip` (`0x39ffc0`, `Event/mt_evtMessage.c`) | `cardWidth 127` -> `95`, `angle - 90` -> `angle - 48` | the Arcana card of the event messages | auto rows |
| `0013a2ac`, `0013a350` | `h_campComuDrawDetailEntrance` (`0x139fc0`; `campDetailShade`, `campDetailBadge` inlined) | shade x `374 -> 532`, badge x `354 -> 512` in the entrance animation only | S.LINK community 2D characters (the patch leaves `h_campComuDrawDetailSteady`'s copies alone; so does the port) | rows 46-50 (the shade at the call site, the badge through a parameter) |
| `001379f0`, `0013804c`, `00138618`, `00138ce4`, `001368fc` | `campListStripIntro`, `campListBanner` (inlined into `0x137580`, `0x1380e0`, `0x1387b0`), `h_campComuDrawScrollingBackdrop` | `x - 100` -> `x - 22` | S.LINK main menu shadows | rows 51, 52 and an auto row |
| `001373f4`, `00137398`, `0013749c`, `001395dc`, `00139470`, `00139544` | `h_campComuDrawLinkRowPortrait` (`0x137300`), `h_campComuDrawArcanaCard` (`0x1392d0`) | `24 -> 52`, `17 -> 22.75`, `28 -> 53.5`, `28 -> 37.5`, `12 -> 2.25` | S.LINK cards and reverse cards x | auto rows |
| `00441720`, `004477f8`, `0043fc64`, `0044a4ec`, `00442cc0`, `0044341c` + `004416e8`, `0043fbb8`, `004477c0`, `0043ea58`, `00442c88`, `00443370` + cave `007ed32c` | `Y_StParts_UpdateStratumPartsProcTask` (`0x43ca30`, `Yajima/y_stparts.c`), `Y_StParts_DrawStratumSlotFadeIn` | floor sprites `x - 128` -> `x + 56`; the tower call `x` -> `x + 184` | the Tartarus floor select moves right with the 0.75 sprites | auto rows for `128` and rows 96-101 for the six tower calls |
| `0026e7d4`-`0026eaac`, `0026ea50` | `opWaitStart` (`0x26e780`, `Main/OpEd/op_wait.c`) | `layout[2] = 1.0` -> `1.3359375` (five quads), `232 / w` -> `310 / w` | the title menu and its shadow | rows 37-41 and an auto row |
| `0026b524`, `0026b534` | `opMenuUpdate` (`0x26a2c0`, `Main/OpEd/op_menu.c`) | sprite width `313.9` -> `313.9 * 0.75` | the Select Episode shadow | row 42 |
| `E0` rows `e0020000`, `e0010000` | (the patch tests `007cdf48`, `007cded4` every frame and switches code on and off) | | camp menu open / a scene change is fading | `p3ws_menu_open()`, `p3ws_fade_active()` |

## Proof against the patched PCSX2

The reference is the retail game with the patch applied: `tools/p3/oracle/runhook.py ... --patches DIR` (Izanagi's `p4hook`, the PCSX2 core with the software renderer; DIR from
`tools/p3/oracle/ws_pnach.py`) loads the 203 rows (`203 game patches are active` in the log) and writes the frame as a PNG (`--gs-at FRAME:BASE`, `--timeline`). The patch has to
be active from boot: a savestate of an unpatched run keeps the 4:3 camera it already built (checked: the lounge state of `lounge421.p2s` showed the 4:3 3D with a stretched
interface). The patched run therefore boots, loads the memory card of the Orpheus fixture with blind presses (docs/p3/ORACLE.md), saves a state at the scene (`--save-at`) and takes
the pictures from the states. The Orpheus side runs the same fixtures through the routes `tools/p3/routes/widescreen-*.route` on `<picture-host>` (`P4PC_ASPECT=16:9
P4PC_TURBO=1`, `rrun.sh --pictures`). `tools/p3/oracle/shotcmp.py REF ORPHEUS OUT` resizes the reference's 640 columns to the 853 of the canvas (the display's map) and compares.
Pictures are in `<evidence>/` (`ref/` the PCSX2 frames); the PCSX2 frames are made on the local machine, headless, with the software renderer (no window, no GPU).

| Scene (fixture) | Reference (`ref/`) | Orpheus (`remote-ws1-*`) | Mean abs difference (of 255) / pixels over 32 | What differs |
|---|---|---|---|---|
| Field, the 1F Lounge with the date HUD and the place label (`dorm-4-21-evening`) | `w-lounge-shot.png` (frame 6500) | `lounge169b_lounge.png` | 1.58 / 0.3 % | edges of 3D and text only (resampling) |
| Field, the Tartarus Entrance, Dark Hour HUD and the party's HP panels (`tartarus-entrance-4-22`) | `w-ent-shot.png` | `ent169_entrance.png` | 7.57 / 6.6 % | the camera is a few frames later in the reference (the floor and pillars shift by a pixel or two); HUD identical |
| Camp root, Skill, Item, Persona, Equip, Status, System (`dorm-4-21-evening`, `widescreen-camp2.route`) | `w-camp-tl/frames/` 9, 19, 39, 59, 79, 99, 139 | `c2-169c_camp-*.png` | 3.97 / 2.7 %, 1.95 / 2.9 %, 3.10 / 6.1 %, 3.90 / 3.2 %, 2.26 / 3.8 %, 6.40 / 5.1 %, 2.78 / 5.8 % | animation phases (the `MAIN` strip, the title and portrait slides), text resampling |
| Camp, the same pages with a Social Link list (`gf-p3v-15538-Save7-11-1`, `widescreen-camp3.route`), including the S.LINK list and its detail page (card, Yukari's portrait, shade and badge) | `w-camp3-tl/frames/` nominal 10, 26, 49, 71, 95, 118, 141, 156, 189 | `c3-169_camp-*.png` | root 4.00, skill 1.68, item 2.13, persona 3.29, equip 1.94, status 3.74, **S.LINK list 1.74, S.LINK detail 3.20**, system 1.57 / 1.1 to 3.8 % | animation phases; every layer at the same pixels |
| Camp, System -> CALENDAR (the schedule list and the day grid; `widescreen-camp4.route`) | `w-camp4-tl/frames/` 193 | `c4-169_camp-calendar.png` | 1.11 / 0.6 % | resampling of text |
| Velvet Room, Igor's greeting (a bust, the message window, the Dark Hour date HUD; `tartarus-entrance-4-22`, the retail hero walked to the door with blind presses: `down@10:30,left@50:45,up@110:8`, then `cross` every 100 frames) | `w-vw5-tl/frames/0008_f0000481.png` | `vel169_v1.png` (`probe-velvet.route`) | 5.25 / 2.3 % | the room camera and the typed text are a frame or two apart |
| Velvet Room, Elizabeth's bust with the choice window ("Fuse Personas / Leave") | `w-vw5-tl/frames/0030_f0001801.png` | `vel169_v2.png` | 6.85 / 5.4 % | the choice window's text is drawn a few frames earlier in the reference; bust, windows and HUD at the same pixels |
| Velvet Room, "What will you do?" (the four fusion cards, the place plate) | `w-vw5-tl/frames/0034_f0002041.png` | `vel169_v3.png` | 4.25 / 1.8 % | animation phase |
| Velvet Room, "Select the 1st card" (the fusion table) | `w-vw5-tl/frames/0035_f0002101.png` | `vel169_v4.png` | **2.53 / 1.6 %**, the non-black box of both is (0, 0, 852, 444) | resampling of the text |
| Title menu (The Journey / The Answer) | `wbt-2700-tl` | `title169_title-menu.png` | 9.12 | the clouds (the title animation is at another phase); logo, list and silhouette at the same pixels |
| Opening movie (the first FMV) | `wbm-1500-tl`, `wbm-1800-tl` | `title169_movie-b..d.png` | best match 1.97 (`movie-d`), 3.94 (`movie-c`) | the movie quad's non-black bounding box is **identical**: (108, 43)-(743, 406) of the 853x448 frame in both |

The baseline of the method: the unpatched retail frame of the same lounge against Orpheus at 4:3 is 1.31 / 0.1 % (`ref/t1-ctl-shot.png`, `lounge43_lounge.png`), so 1.6 / 0.3 % at 16:9 is at the noise of
the comparison (resampling, the sub-pixel position of the PS2's 448-line frame in the 480-line PNG). At 4:3 the eight camp pages of Orpheus with this change are **pixel-identical** to origin/main's
binary (`c2-43` against `c2-ctl43`, largest difference 0 on all eight pages).

The New Game route `newgame-4-18-exit.route` (74 steps: the opening, the first battle, 4/18) runs to `exit 0` at 16:9 with all rows active: 0 TRAP lines, and the same last flip,
53,529, as at 4:3 (`remote-ws1-ng169.out`, <build-host>): the rows change what is drawn and laid out, not what the game does.

Rows exercised by those pairs: the view window (`gAspectRatio`: both readers), the camp root / status / skill / item / persona / equip / system rows (the 428/449/358/188 x constants, the
shadows, `campD8DrawSpriteNode`'s width with the menu open, the `0.75` x of `H_Maestro_DrawTexturedRect` and `H_Maestro_DrawTexturedRectOriented`), the S.LINK list and detail rows (24, 28, 12, 17 constants, `campListStripIntro`
and `campListBanner`, the entrance-only shade and badge, `h_campComuDrawDetailSteady`'s untouched copies), the title menu's five quads and its shadow, the movie quad
(type 5) and the 1 px fix, the bust-ups (`H_Chrdsp_RequestBust`: Igor and Elizabeth). Not exercised: see below.

## 4:3 is untouched (the proof matrix)

`tools/p3/matrix.sh --commit 8572c9a --control origin/main --set all --jobs 3` (control `f49a736`; evidence `<evidence>/matrix-all/summary.txt`): **MATRIX PASS**, 95 routes
(story, pictures, facility, daily, field, ui sets) x Linux i386, win32 and win64 (Wine), 283 runs of the commit in 9,432 s: every route ends as expected, 0 `TRAP` lines, the three
targets agree (flips, state lines, audio hash), and every route is **identical to origin/main** (steps, order, flips, end, state lines, audio); the `pic1` route's seven pictures are
pixel for pixel the control's (the same Radeon). The commit under test differs from the pushed head only in documents, routes and the note and address columns of
`config/widescreen_sites.tsv` (the five columns the pass reads are equal: checked on the two revisions).

## Known gaps

* **Rows without a retail pair** (Orpheus pictures at 16:9 exist, `remote-ws1-bt169_*`, `clock169_*`; they look as the patch intends, but that is a reading, not a measurement): the battle party
  panel and the left-top popup portrait (`bppPanelUpdateLayout`, `fclMiscDrawSlotSprite`, `itfPnlDrawAssist`), the Arcana card of event messages, the Shuffle Time panels (`pscBuildModelMatrix`), the Tartarus
  floor select (`Y_StParts`), the flare effect, the Select Episode shadow, the Dark Hour clock and the Rt2d scale of `func_004aa410` (whether any picture above draws through it was not checked). A retail run to those scenes needs a fight to begin or the
  stairs of the Entrance to be climbed with blind presses; walking to a door worked (the Velvet Room above: the hero's position is read from the savestate with `p2s.py` after each
  attempt), the stairs and a fight were not reached in the time box (a poke of the hero's model matrix has no effect: it is rewritten every frame).
* **Movies of type 6** (the 368-line movies) follow the patch's numbers but were not compared with a retail frame.
* **The camp's S.LINK page is blank in Orpheus** with the `dorm-4-21-evening` fixture (one link: the retail list shows `RANK 2 Fool`) at 4:3 as well as at 16:9: not caused by this change
  (origin/main's binary, matrix cache `0c2277d92b85e175`, draws the same two-colour page at 4:3: `remote-ws1-c2-ctl43_camp-slink.png`). With the five-link fixture the page is right (above).
* **Unpatched layers are stretched, as in the patch**: dialogue windows, message text, most 2D fades and the like are 4/3 as wide as at 4:3. This is the patch's look, not a defect of
  the port; undoing it (a per-layer layout like the Persona 4 port's) would be a different feature.
* **Other shapes**: 16:10, 21:9 and wider are not part of the patch. `auto` on them keeps the earlier horizontal-plus camera with the 4:3 interface in the middle.
* `video.movie_fit` (`zoom`, `stretch`) has no effect in Persona 3: its draw seam (`p4gl_movie_draw`) is Persona 4's and nothing calls it (`H_SfdPlay_UpdateTask` draws with `RwIm2DRenderPrimitive`); with `16:9` the movie quad is the patch's. The key is still read; there is no Config row for it and the player template does not list it.
* The patch's `f30` trick (the flare height divided by whatever `f30` holds) is read as "the height stays 2.0"; the unaligned stores of the FMV rows are read as the right edges
  `558.75` and `609.25`.

## Reproducing

```sh
# Orpheus, 16:9 (and 4:3 for the control), pictures on <picture-host>
P4PC_ASPECT=16:9 P4PC_TURBO=1 P4PC_INPUT_SCRIPT=tools/p3/routes/widescreen-camp2.route \
  tools/p3/remote/rrun.sh --pictures --save-in <saves>/dorm-4-21-evening.save.tar -t 400 -n ws-camp
# the patched PCSX2 (the local machine, headless): the patch folder, a boot with the card, a state at the lounge, then the camp pages from the state
python tools/p3/oracle/ws_pnach.py <pnach-dir>                       # fetches the community patch, header-less
python tools/p3/oracle/runhook.py out/w-load --card <saves>/dorm-4-21-evening.save.tar --patches <pnach-dir> -- --software-gs --no-golden --frames 6700 \
  --script "start@1850:6,start@2500:6,cross@3100:6,cross@3700:6,cross@4100:6,cross@4500:6,cross@4900:6" --script-hold 6 --save-at 6400:out/w-lounge.p2s --gs-at 6500:out/w-lounge-shot
python tools/p3/oracle/shotcmp.py out/w-lounge-shot.png remote-ws-lounge_lounge.png out/cmp.png
```

The routes: `widescreen-lounge`, `widescreen-entrance`, `widescreen-camp2` and `widescreen-camp3` (the camp pages with the presses of the retail run; `widescreen-camp` is the full tour
of `camp-menus.route` with a `shot` per page), `widescreen-title` (the opening movie, "PRESS ANY BUTTON", the title menu), `widescreen-battle` (Thebel 2F and a fight),
`widescreen-clock` (Mitsuru's conversation and the Dark Hour transition). The Velvet Room is `probe-velvet.route`. The retail schedule of `widescreen-camp3` in PCSX2 frames (60 Hz,
two per Orpheus flip): `triangle@30 cross@220 circle@520 down@640 cross@680 circle@980 down@1100 cross@1140 circle@1440 down@1560 cross@1600 circle@1900 down@2020 cross@2060
circle@2360 down@2480 cross@2520 cross@2820 circle@3120 circle@3320 down@3440 cross@3480 circle@3780` (hold 6) from a state taken at the lounge with control.
