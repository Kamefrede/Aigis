"""Read-only access to the files of the player's own Persona 3 FES (USA) disc image, for alpha_scan_vectors.py.

A CVM is a 0x1800-byte CVMH header followed by an ISO 9660 volume (vfs.c)."""
import hashlib
import struct

SECTOR = 2048
ELF = "SLUS_216.21"
ELF_SHA1 = "3929cd7c02be944f25ec6b924e5f1eab9bc5e9cb"  # tools/p3/check_iso.py, include/p4pc/game_profile.h
CVM_HEADER = 0x1800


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


class Disc:
    """the disc image; check() verifies it is the retail Persona 3 FES (USA) disc"""

    def __init__(self, path):
        self.path = path
        try:
            self.fh = open(path, "rb")
        except OSError as e:
            raise DiscError("cannot open the disc image (%s)" % e.strerror)
        self.iso = Volume(self.fh, 0)

    def check(self):
        elf = self.iso.read(ELF)
        sha1 = hashlib.sha1(elf).hexdigest()
        if sha1 != ELF_SHA1:
            raise DiscError("this is not the Persona 3 FES (USA) disc (its %s is not the retail one)" % ELF)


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
