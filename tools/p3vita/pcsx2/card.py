#!/usr/bin/env python3
"""card.py ENTRANCE LOUNGE OUT: the memory card of tools/p3/routes/pictures.route, in the port's layout (OUT/mc0/BASLUS-21621SaveN).

ENTRANCE: the save tartarus-entrance-4-20, whose hero has only Orpheus with Bash and Agi: he gets Bufu too. LOUNGE: a save in the dorm's 1F Lounge.
"""
import glob, os, shutil, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../p3"))
import saveimport

ORPHEUS_SKILLS = bytes.fromhex("7000 0100 0000 0000".replace(" ", ""))  # Bash, Agi, none, none
BUFU = 0x13


def slot_image(save):
    folder = glob.glob(os.path.join(save, "mc0", "BASLUS-21621Save*"))[0]
    return folder, open(os.path.join(folder, os.path.basename(folder)), "rb").read()


def write_slot(out, number, folder, image):
    name = f"BASLUS-21621Save{number}"
    target = os.path.join(out, "mc0", name)
    os.makedirs(target)
    for icon in ("icon.ico", "icon.sys"):
        shutil.copy(os.path.join(folder, icon), target)
    with open(os.path.join(target, name), "wb") as f:
        f.write(image)


def main():
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    entrance, lounge, out = sys.argv[1:]
    folder, image = slot_image(entrance)
    if image.count(ORPHEUS_SKILLS) != 1:
        raise SystemExit("card.py: this is not the entrance save of 4/20")
    at = image.index(ORPHEUS_SKILLS) + 4
    fixed = saveimport.P3Image(saveimport.P3Image(image[:at] + bytes([BUFU]) + image[at + 1:]).fix())
    if not fixed.ok:
        raise SystemExit(f"card.py: {fixed.errors}")
    write_slot(out, 0, folder, fixed.data)
    write_slot(out, 1, *slot_image(lounge))


if __name__ == "__main__":
    main()
