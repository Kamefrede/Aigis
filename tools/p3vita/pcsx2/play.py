#!/usr/bin/env python3
"""Plays one of the port's input scripts (tools/p3/routes, docs/input-scripts.md) on the original game in PCSX2, headless.

    play.py ROUTE OUT [--card SAVE] [--state FILE.p2s] [--renderer software|opengl] [--encounter N] [--casts LIST] [--fps N] [--no-states] [--poke ADDR=VALUE] [--wide]

OUT gets shot_NAME.png (640x448, straight from PCSX2's GS output) and NAME.p2s (a savestate) for each `shot NAME` of the route.
SAVE is a directory with mc0/BASLUS-21621Save*/, as the port writes it. --encounter makes each Shadow of a floor that encounter, as the port's
P4PC_TEST_ENCOUNTER does. --casts turns each action of the hero into the next one of a list such as 0x2c,p0x05,0x01, as P4PC_TEST_SKILLS does.
--fps limits the speed, default none. --poke writes a word at each game frame.
--wide lays the game out for 16:9 with the community patch in PCSX2's own patches.zip, which config/widescreen_sites.tsv follows: the Vita build has
no other layout. The picture is still 640x448, to be shown 16:9.
Use the software renderer for a scene: OpenGL on Mesa's llvmpipe loses parts of the rooms (the lounge's counter, the entrance's floor). It draws the menus right.
The conditions `proc=` and `log=` never hold here: PCSX2's log has none of the game's own lines. Use `task=`.

How: a pnach patch replaces the game's scePadRead with a stub that counts a game frame and stands still until the player answers with
the buttons. The player reads the game's words in PCSX2's shared memory through the port's own script player (engine.c), so nothing is
missed at any speed, and a picture is taken while the game stands. Exit code: the route's, or 4 when the game hangs.

P3VITA_PCSX2_ROOT: app/squashfs-root (the AppImage, extracted) and portable/bios. P3VITA_ISO: the retail disc. P3VITA_DISPLAY: a free
X display, default :690. One run for each root at a time.
"""
import argparse, ctypes, glob, os, shutil, signal, socket, struct, subprocess, sys, time, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "../../.."))
sys.path.insert(0, os.path.join(REPO, "tools/p3/oracle"))
import runhook

CRC = "94A82AAA"
PAD_READ = 0x005119E0
PICK_ENCOUNTER = 0x001D7300
MAIL = 0x000FFF80  # below the game, above the kernel: frame number, answered frame number, and the 32 bytes of the pad packet at +0x20
STUB = [  # scePadRead(port $4, slot $5, data $6)
    0x14800011, 0x3C080010,              # bnez $4, other port; lui $8, 0x10
    0x8D09FF80, 0x25290001, 0xAD09FF80,  # the frame number goes up
    0x8D0AFF84, 0x1549FFFE, 0x00000000,  # wait until it is answered
    0xDD0AFFA0, 0xFCCA0000, 0xDD0AFFA8, 0xFCCA0008, 0xDD0AFFB0, 0xFCCA0010, 0xDD0AFFB8, 0xFCCA0018,
    0x03E00008, 0x24020020,              # return 32
    0x03E00008, 0x00001025,              # other port: return 0
]
BATTLE = 0x007CE3EC     # gBtl, 0 outside a fight
CAST_NEXT = 0x000FFF00  # the hero's next action, for the stub
CAST_STUB, CAST_UPDATE = 0x000FF000, 0x000FF104
CAST_WORDS = [  # cast_stub.s
    0x3C080010, 0x8D09FF00, 0x8C8A0030, 0x914B00A2, 0x954C00A4, 0x05200039, 0x398C0001, 0x016C5825,
    0x15600036, 0x240BFFFF, 0xAD0BFF00, 0x00095C02, 0x11600004, 0x240C0005, 0xA48C006C, 0x03E00008,
    0xA4890074, 0x27BDFFE0, 0xFFBF0000, 0xFFB00008, 0xFFB10010, 0x00808021, 0x3C0B007D, 0x8D6BE3F8,
    0x240C002C, 0x012C0018, 0x00008812, 0x022B8821, 0x240C0002, 0xA60C006C, 0xA609006E, 0x26050088,
    0x92260009, 0x9227000A, 0x30E70003, 0x0C0AFF2C, 0x00004021, 0x960900C0, 0x15200007, 0x02002021,
    0x26050088, 0x00003021, 0x24070001, 0x0C0AFF2C, 0x00004021, 0x960900C0, 0x922A0008, 0x15400002,
    0x00000000, 0x24090001, 0xA609006A, 0x260A0030, 0x02005821, 0x8D6C0088, 0xAD6C0038, 0x256B0004,
    0x156AFFFC, 0x00000000, 0xDFBF0000, 0xDFB00008, 0xDFB10010, 0x03E00008, 0x27BD0020, 0x03E00008,
    0x00000000, 0x8C8A0030, 0x914B00A2, 0x954C00A4, 0x398C0001, 0x016C5825, 0x15600003, 0x00000000,
    0x080A36FC, 0x00000000, 0x27BDFFF0, 0xFFBF0000, 0xFFB00008, 0x00808021, 0x0C09F91C, 0x24040506,
    0x14400003, 0x02002021, 0x0C0A6758, 0x2405001F, 0xDFBF0000, 0xDFB00008, 0x03E00008, 0x27BD0010,
]
CAST_PATCHES = [  # the rest of the port's P4PC_TEST_SKILLS
    (0x006934A0, CAST_STUB), (0x006934A4, CAST_UPDATE),      # init and update of the READY row of sActionStateTable
    (0x002D6774, 0x24020000), (0x002D8174, 0x24020000),      # li $2, 0 for datCalcGetSkillUsability and datCalcGetSkillCost: no cost
    (0x002D6CA8, 0x24020000),                                # and for datCalcRollInflictedBadStatus: no ailment, no instant death
    (0x002D6D94, 0x24020001),                                # li $2, 1 for btlSkillGetTargetBuffReason: no buff
    (0x002D70F4, 0xA6000000), (0x002D70F8, 0x10000004),      # sh $0, 0($16), then past the All-Out flag: no special result
    (0x002975A4, 0x00000000),                                # no datPersonaEquipHeroPersonaById: the hero need not own the persona
]
RENDERERS = {"software": 13, "opengl": 12, "vulkan": 14}
PINE_SAVE_STATE = 9
STATE_SLOT = 1
NO_CAST = 0xFFFFFFFF
SHOT_LAG = 2  # the game frame after the one that asked, plus the one on screen while the game stands: the frame that the port's `shot` shows


def wide_rows(bin_dir):
    with zipfile.ZipFile(os.path.join(bin_dir, "resources/patches.zip")) as archive:
        text = archive.read(next(n for n in archive.namelist() if n.endswith(f"_{CRC}.pnach"))).decode()
    section = text.split("[Widescreen 16:9]", 1)[1].split("\n[", 1)[0]
    return [line.strip() + "\n" for line in section.splitlines() if line.startswith("patch=")]


def write_config(root, bin_dir, a):
    data = os.path.join(root, "run")
    for d in ("inis", "logs", "memcards", "snaps", "sstates", "cache", "cheats"):
        path = os.path.join(data, d)
        if d in ("snaps", "sstates", "memcards", "cheats"):
            shutil.rmtree(path, ignore_errors=True)
        os.makedirs(path, exist_ok=True)
        link = os.path.join(bin_dir, d)
        if os.path.islink(link):
            os.unlink(link)
        elif os.path.isdir(link):
            shutil.rmtree(link)
        os.symlink(path, link)
    bios = os.path.join(root, "portable/bios")
    link = os.path.join(bin_dir, "bios")
    if os.path.islink(link):
        os.unlink(link)
    os.symlink(bios, link)
    open(os.path.join(bin_dir, "portable.txt"), "w").close()
    bios_file = next(f for f in sorted(os.listdir(bios)) if f.upper().endswith(".BIN"))
    card = "card.ps2"
    if a.card:
        runhook.stage_card(os.path.join(a.card, "mc0"), os.path.join(data, "memcards", card))
    words = [(PAD_READ + 4 * i, w) for i, w in enumerate(STUB)]
    if a.encounter:
        words += [(PICK_ENCOUNTER + 4 * i, w) for i, w in enumerate((0x3C020001, 0x03E00008, 0x34420000 | a.encounter))]
    if a.casts:
        words += [(CAST_STUB + 4 * i, w) for i, w in enumerate(CAST_WORDS)] + CAST_PATCHES
    with open(os.path.join(data, "cheats", f"SLUS-21621_{CRC}.pnach"), "w") as f:
        f.writelines(f"patch=1,EE,{at:08X},word,{word:08X}\n" for at, word in words)
        if a.wide:
            f.writelines(wide_rows(bin_dir))
    with open(os.path.join(data, "inis/PCSX2.ini"), "w") as f:
        f.write(f"""[UI]
SettingsVersion = 1
SetupWizardIncomplete = false
ConfirmShutdown = false
[AutoUpdater]
CheckAtStartup = false
[Folders]
Bios = {bios}
[Filenames]
BIOS = {bios_file}
[EmuCore]
EnablePINE = true
PINESlot = 28011
EnableFastBoot = true
EnablePatches = false
EnableCheats = true
EnableWideScreenPatches = false
EnableNoInterlacingPatches = false
SaveStateOnShutdown = false
BackupSavestate = false
[Framerate]
NominalScalar = {a.fps / 30 if a.fps else 0}
[EmuCore/GS]
Renderer = {RENDERERS[a.renderer]}
VsyncEnable = 0
SyncToHostRefreshRate = false
upscale_multiplier = 1
deinterlace_mode = 1
ScreenshotSize = 2
ScreenshotFormat = 0
OsdMessagesPos = 0
OsdPerformancePos = 0
[SPU2/Output]
Backend = Null
OutputModule = nullout
SyncMode = Disabled
[MemoryCards]
Slot1_Enable = {'true' if a.card else 'false'}
Slot1_Filename = {card}
Slot2_Enable = false
[Logging]
EnableEEConsole = true
EnableIOPConsole = true
[InputSources]
Keyboard = true
[Hotkeys]
Screenshot = Keyboard/F8
[Pad1]
Type = DualShock2
""")
    return data


class Original:
    def __init__(self, a, root):
        self.root, self.display = root, os.environ.get("P3VITA_DISPLAY", ":690")
        bin_dir = os.path.join(root, "app/squashfs-root/usr/bin")
        self.data = write_config(root, bin_dir, a)
        self.runtime = os.path.join(self.data, "runtime")
        os.makedirs(self.runtime, mode=0o700, exist_ok=True)
        self.env = dict(os.environ, DISPLAY=self.display, QT_QPA_PLATFORM="xcb", XDG_RUNTIME_DIR=self.runtime)
        self.log_path = os.path.join(self.data, "pcsx2.log")
        self.xvfb = subprocess.Popen(["Xvfb", self.display, "-screen", "0", "1280x960x24"], stderr=subprocess.DEVNULL)
        time.sleep(1.5)
        command = [os.path.join(root, "app/squashfs-root/AppRun"), "-batch", "-nogui", "-fastboot"]
        if a.state:
            command += ["-statefile", os.path.abspath(a.state)]
        self.emu = subprocess.Popen(command + ["--", a.iso], env=self.env, stdin=subprocess.DEVNULL, stdout=open(self.log_path, "wb"),
                                    stderr=subprocess.STDOUT)
        self.log = open(self.log_path, errors="replace")
        self.engine = build_engine(root)
        self.ram = None

    def map_ram(self, timeout=60):
        """The EE RAM of PCSX2: its exported pointer EEmem names an address in the process, the mapping there names the shared memory."""
        pid, end = self.emu.pid, time.time() + timeout
        exe = os.path.realpath(os.path.join(self.root, "app/squashfs-root/usr/bin/pcsx2-qt"))
        table = subprocess.run(["readelf", "-Ws", exe], capture_output=True, text=True, check=True).stdout
        symbol = int(next(l.split()[1] for l in table.splitlines() if l.split()[-1:] == ["EEmem"]), 16)
        while time.time() < end:
            self.check_alive()
            maps = [l.split(None, 5) for l in open(f"/proc/{pid}/maps")]
            base = next((int(m[0].split("-")[0], 16) for m in maps if m[-1].strip() == exe), None)
            if base is not None:
                with open(f"/proc/{pid}/mem", "rb") as mem:
                    mem.seek(base + symbol)
                    ram = struct.unpack("<Q", mem.read(8))[0]
                for m in maps:
                    low, high = (int(x, 16) for x in m[0].split("-"))
                    if ram and low <= ram < high:
                        inode, offset = m[4], int(m[2], 16) + ram - low
                        for fd in glob.glob(f"/proc/{pid}/fd/*"):
                            if str(os.stat(fd).st_ino) == inode:
                                self.ram = self.engine.engine_map(fd.encode(), offset)
                                if self.ram:
                                    return
            time.sleep(0.2)
        raise SystemExit("play.py: no EE RAM found in PCSX2")

    def check_alive(self):
        if self.emu.poll() is not None:
            raise SystemExit(f"play.py: PCSX2 ended ({self.emu.returncode}): {self.log_path}")

    def word(self, address):
        return ctypes.c_uint32.from_address(self.ram + address)

    def pine(self, op, args=b""):
        with socket.socket(socket.AF_UNIX) as s:
            s.connect(os.path.join(self.runtime, "pcsx2.sock"))
            s.sendall(struct.pack("<IB", 5 + len(args), op) + args)
            reply = s.recv(64)
        if reply[4] != 0:
            raise SystemExit(f"play.py: PCSX2 refused PINE command {op}")

    def picture(self, path):
        """The GS output, while the game stands."""
        snaps = os.path.join(self.data, "snaps")
        time.sleep(0.15)  # the vertical blank that shows the frame
        window = subprocess.run(["xdotool", "search", "--onlyvisible", "--name", "Persona 3 FES"], env=self.env, capture_output=True, text=True).stdout.split()
        for _ in range(5):
            if window:
                subprocess.run(["xdotool", "windowfocus", "--sync", window[0]], env=self.env)
            subprocess.run(["xdotool", "key", "--delay", "60", "F8"], env=self.env)
            for _ in range(30):
                time.sleep(0.1)
                found = glob.glob(os.path.join(snaps, "**/*.png"), recursive=True)
                if found:
                    time.sleep(0.3)
                    shutil.move(found[0], path)
                    return
        raise SystemExit("play.py: PCSX2 took no screenshot")

    def state(self, path):
        folder = os.path.join(self.data, "sstates")
        self.pine(PINE_SAVE_STATE, bytes([STATE_SLOT]))
        for _ in range(100):
            time.sleep(0.1)
            found = glob.glob(os.path.join(folder, "*.p2s"))
            if found:
                size = -1
                while size != os.path.getsize(found[0]) or size == 0:
                    size = os.path.getsize(found[0])
                    time.sleep(0.3)
                shutil.move(found[0], path)
                return
        raise SystemExit("play.py: PCSX2 wrote no savestate")

    def feed_log(self):
        for line in self.log.readlines():
            self.engine.engine_log(line.encode())

    def stop(self):
        for process in (self.emu, self.xvfb):
            if process.poll() is None:
                process.send_signal(signal.SIGTERM)
                try:
                    process.wait(10)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()


def build_engine(root):
    library = os.path.join(root, "engine.so")
    source = os.path.join(HERE, "engine.c")
    flags = ["-shared", "-fPIC", "-O1", "-w", "-DP4_GUEST64"] + [f"-I{os.path.join(REPO, d)}" for d in ("include", "src/platform", "src/platform/pad")]
    subprocess.run(["cc", *flags, source, "-o", library, "-lm"], check=True)
    engine = ctypes.CDLL(library)
    engine.engine_map.restype, engine.engine_map.argtypes = ctypes.c_uint64, [ctypes.c_char_p, ctypes.c_long]
    engine.engine_wait.argtypes = [ctypes.c_uint64, ctypes.c_uint32, ctypes.c_uint]
    engine.engine_shot.restype = ctypes.c_char_p
    return engine


def play(game, a):
    game.map_ram()
    engine, mail = game.engine, game.ram + MAIL
    frame, answer = game.word(MAIL), game.word(MAIL + 4)
    flip_limit, started, shots, code = 60000, time.time(), [], None
    first_flip = None
    cast = game.word(CAST_NEXT)
    casts = iter(a.casts)
    next_cast = next(casts, NO_CAST)
    while code is None or shots:
        if frame.value == answer.value and not engine.engine_wait(mail, answer.value, flip_limit):
            print("play.py: the game stands still", file=sys.stderr)
            code = 4
            break
        if first_flip is None:
            first_flip = time.time()
            print(f"play.py: first game frame after {first_flip - started:.1f} s", file=sys.stderr)
        if shots and shots[0][0] == engine.engine_flips():
            _, shot = shots.pop(0)
            name = os.path.basename(shot)[len("shot_"):-len(".png")]
            game.picture(shot)
            if not a.no_states:
                game.state(os.path.join(a.out, name + ".p2s"))
            print(f"play.py: picture {name}", file=sys.stderr)
        if engine.engine_flips() % 8 == 0:
            game.feed_log()
            game.check_alive()
        for address, value in a.poke:
            game.word(address).value = value
        if cast.value == NO_CAST and game.word(BATTLE).value != 0:  # a savestate can hold any word here
            next_cast = next(casts, NO_CAST)
        cast.value = next_cast  # at each frame: the savestate is loaded after the first one
        buttons = engine.engine_flip()
        if engine.engine_shot():
            shots.append((engine.engine_flips() + SHOT_LAG - 1, engine.engine_shot().decode()))
            engine.engine_shot_done()
        if buttons < 0:
            code = -1 - buttons
            buttons = 0
        packet = struct.pack("<BBH4B", 0, 0x79, ~buttons & 0xFFFF, 0x7F, 0x7F, 0x7F, 0x7F)
        ctypes.memmove(mail + 0x20, packet.ljust(32, b"\0"), 32)
        answer.value = frame.value
    spent = time.time() - (first_flip or started)
    flips = engine.engine_flips()
    print(f"play.py: {flips} game frames in {spent:.1f} s, {flips / spent / 30:.2f} times real time", file=sys.stderr)
    return code


def poke(text):
    address, value = text.split("=")
    return int(address, 16), int(value, 0)


def cast_list(text):
    """The numbers of P4PC_TEST_SKILLS, but no ranges: 0x2c is a skill, p0x05 turns the hero's persona into 0x05."""
    return [0x10000 | int(c[1:], 0) if c[0] == "p" else int(c, 0) for c in text.split(",")]


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("route")
    p.add_argument("out")
    p.add_argument("--card")
    p.add_argument("--state")
    p.add_argument("--renderer", choices=RENDERERS, default="software")
    p.add_argument("--encounter", type=lambda v: int(v, 0), default=0)
    p.add_argument("--casts", type=cast_list, default=[])
    p.add_argument("--fps", type=float, default=0)
    p.add_argument("--no-states", action="store_true")
    p.add_argument("--wide", action="store_true")
    p.add_argument("--poke", type=poke, action="append", default=[])
    a = p.parse_args()
    a.iso, a.out = os.environ["P3VITA_ISO"], os.path.abspath(a.out)
    root = os.path.abspath(os.environ["P3VITA_PCSX2_ROOT"])
    os.makedirs(a.out, exist_ok=True)
    flat = os.path.join(a.out, "route.flat")
    subprocess.run([sys.executable, os.path.join(REPO, "tools/p3/routes/flatten.py"), a.route, flat], check=True)
    os.environ["P4PC_INPUT_SCRIPT"], os.environ["P4PC_CAPTURE_PNG"] = flat, os.path.join(a.out, "frame_%d.png")
    game = Original(a, root)
    try:
        code = play(game, a)
    finally:
        game.stop()
    sys.exit(code)


if __name__ == "__main__":
    main()
