"""Read-only access to the player's own Persona 3 FES (USA) disc image for the change preview: the pristine values of the patched
rows (BTL.CVM/BATTLE/SKILL.TBL bank #1, BtlSkillData) and the skill names (MSG.TBL bank #1, 19-byte records). Nothing is written and
nothing of the disc is copied anywhere; the values are only printed.

Format (decomp docs/data-tables-battle.md "Battle files", battle.c:760): a .TBL is a run of banks, each `LE32 size` then the payload,
the next bank at align16(cursor + 4 + size). A CVM is a 0x1800-byte CVMH header followed by an ISO 9660 volume (vfs.c). The layout of
a row comes from the schema (`layout BtlSkillData ...` rows), never from an address."""
import hashlib
import os
import struct

SECTOR = 2048
ELF = "SLUS_216.21"
ELF_SHA1 = "3929cd7c02be944f25ec6b924e5f1eab9bc5e9cb"  # tools/p3/check_iso.py, include/p4pc/game_profile.h
CVM_HEADER = 0x1800
TEST_ELF = b"orpheus-mods synthetic test disc (not a game)\n"


class DiscError(Exception):
    pass


class Volume:
    def __init__(self, fh, base):
        self.fh = fh
        self.base = base
        fh.seek(base + 16 * SECTOR)
        pvd = fh.read(SECTOR)
        if len(pvd) < SECTOR or pvd[1:6] != b"CD001":
            raise DiscError("not an ISO 9660 volume")
        self.root = (struct.unpack_from("<I", pvd, 158)[0], struct.unpack_from("<I", pvd, 166)[0])

    def _dir(self, lba, size):
        if size > (16 << 20):
            raise DiscError("a directory is implausibly large")
        self.fh.seek(self.base + lba * SECTOR)
        data = self.fh.read(size)
        out, o = {}, 0
        while o < len(data):
            n = data[o]
            if n == 0:
                o = (o // SECTOR + 1) * SECTOR
                continue
            name = data[o + 33:o + 33 + data[o + 32]]
            if name not in (b"\x00", b"\x01"):
                out[name.decode("latin-1").split(";")[0].upper()] = (struct.unpack_from("<I", data, o + 2)[0],
                                                                     struct.unpack_from("<I", data, o + 10)[0], data[o + 25] & 2)
            o += n
        return out

    def find(self, path):
        lba, size = self.root
        parts = path.upper().split("/")
        for i, part in enumerate(parts):
            entries = self._dir(lba, size)
            if part not in entries:
                raise DiscError("%s is not on the disc" % path)
            lba, size, is_dir = entries[part]
            if (i < len(parts) - 1) != bool(is_dir):
                raise DiscError("%s is not on the disc" % path)
        return self.base + lba * SECTOR, size

    def read(self, path):
        off, size = self.find(path)
        self.fh.seek(off)
        return self.fh.read(size)


def banks(tbl):
    out, q = [], 0
    while q + 4 <= len(tbl):
        size = struct.unpack_from("<I", tbl, q)[0]
        if q + 4 + size > len(tbl):
            raise DiscError("a table bank runs past the end of its file")
        out.append((q + 4, size))
        q = (q + 4 + size + 15) & ~15
    return out


class Disc:
    """the disc image; check() verifies it is the retail Persona 3 FES (USA) disc"""

    def __init__(self, path):
        self.path = path
        try:
            self.fh = open(path, "rb")
        except OSError as e:
            raise DiscError("cannot open the disc image (%s)" % e.strerror)
        self.iso = Volume(self.fh, 0)
        self._btl = None
        self.elf_sha256 = None

    def check(self):
        elf = self.iso.read(ELF)
        sha1 = hashlib.sha1(elf).hexdigest()
        # the docs' examples run in CI on a synthetic image (tools/p3/tests/orpheus_mods/docs_examples.py): its executable is a fixed text, accepted
        # only with ORPHEUS_MODS_TEST_DISC=1 (never set for a player)
        if sha1 != ELF_SHA1 and not (os.environ.get("ORPHEUS_MODS_TEST_DISC") == "1" and elf == TEST_ELF):
            raise DiscError("this is not the Persona 3 FES (USA) disc (its %s is not the retail one)" % ELF)
        self.elf_sha256 = hashlib.sha256(elf).hexdigest()
        return self.elf_sha256

    def btl(self):
        if self._btl is None:
            off, _ = self.iso.find("BTL.CVM")
            self.fh.seek(off)
            if self.fh.read(4) != b"CVMH":
                raise DiscError("BTL.CVM has no CVMH header")
            self._btl = Volume(self.fh, off + CVM_HEADER)
        return self._btl

    def close(self):
        self.fh.close()


def skill_rows(disc, schema, product="skills.journey"):
    """{id: {field: value}} for every SKILL #1 row, the fields the schema lays out (bytes as the media has them)"""
    prod = schema.products[product]
    path = prod["file"].split("/", 1)[1]  # BTL/BATTLE/SKILL.TBL -> BATTLE/SKILL.TBL inside BTL.CVM
    data = disc.btl().read(path)
    bank = int(prod["bank"])
    count, stride = int(prod["count"]), int(prod["stride"])
    b = banks(data)
    if bank >= len(b) or b[bank][1] != count * stride:
        raise DiscError("%s bank #%d is not %d x %d bytes on this disc" % (path, bank, count, stride))
    start = b[bank][0]
    fmt = {"u8": "<B", "s8": "<b", "u16": "<H", "s16": "<h"}
    rows = {}
    for i in range(count):
        r = {}
        for f in schema.fields:
            if f[2] != product or f[7] is None:
                continue
            ty = {1: "u8", 2: "s8", 3: "u16", 4: "s16"}.get(f[3])
            if ty is None:
                continue
            r[f[0]] = struct.unpack_from(fmt[ty], data, start + i * stride + f[7])[0]
        rows[i] = r
    return rows


def skill_names(disc):
    """{id: name} from MSG.TBL bank #1 (624 x 19 bytes, NUL-terminated)"""
    data = disc.btl().read("BATTLE/MSG.TBL")
    b = banks(data)
    if len(b) < 2 or b[1][1] % 19:
        raise DiscError("MSG.TBL bank #1 is not a list of 19-byte names on this disc")
    start, size = b[1]
    out = {}
    for i in range(size // 19):
        raw = data[start + 19 * i:start + 19 * i + 19].split(b"\x00", 1)[0]
        out[i] = raw.decode("latin-1")
    return out


CVM_LABELS = ("DATA", "BGM", "BTL")  # include/p4pc/game_profile.h P4_GAME_CVM_LABELS: a key "BTL/BATTLE/SKILL.TBL" is BATTLE/SKILL.TBL in BTL.CVM


def _walk(volume, lba, size, prefix, out, depth=0):
    if depth > 16:
        raise DiscError("the disc's folders are implausibly deep")
    for name, (clba, csize, is_dir) in volume._dir(lba, size).items():
        key = prefix + name
        if is_dir:
            _walk(volume, clba, csize, key + "/", out, depth + 1)
        else:
            out[key] = csize


def cvm(disc, label):
    """the ISO 9660 volume inside <label>.CVM"""
    cache = disc.__dict__.setdefault("_cvms", {})
    if label not in cache:
        off, _ = disc.iso.find(label + ".CVM")
        disc.fh.seek(off)
        if disc.fh.read(4) != b"CVMH":
            raise DiscError("%s.CVM has no CVMH header" % label)
        cache[label] = Volume(disc.fh, off + CVM_HEADER)
    return cache[label]


def keys(disc):
    """{key: size} of every file the game can open, spelled as the game's file system does (vfs.c): disc root files as they are, the files of
    each CVM under its label (DATA/..., BGM/..., BTL/...)"""
    out = {}
    _walk(disc.iso, disc.iso.root[0], disc.iso.root[1], "", out)
    for label in CVM_LABELS:
        v = cvm(disc, label)
        _walk(v, v.root[0], v.root[1], label + "/", out)
    return out


def read_key(disc, key):
    """the bytes of one file by its game path (BTL/BATTLE/SKILL.TBL)"""
    key = key.replace("\\", "/").strip("/").upper()
    label, _, rest = key.partition("/")
    if label in CVM_LABELS and rest:
        return cvm(disc, label).read(rest)
    return disc.iso.read(key)
