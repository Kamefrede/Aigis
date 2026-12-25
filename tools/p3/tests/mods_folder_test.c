/* The mods folder (src/platform/files/mods_folder.c) over the real VFS (vfs.c), with synthetic files only: no disc.
 * Checks the command lines stock Aemulus passes, the folder safety rule, case-insensitive lookup through the indexed layer, the layer order
 * (developer override > mods folder > disc), the Aemulus ELF left out, listings, provenance, mods off = nothing registered, and the notice for
 * Aemulus packages that need PCSX2. Run by tools/p3/tests/mods_folder.sh (Linux and Wine) and .github/actions/build/test.sh. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#define chdir _chdir
#else
#include <unistd.h>
#endif

#include "mods_folder.h"
#include "vfs.h"
#include "p4pc/os.h"

static int checks, failures;
#define CHECK(c)                                                                                  \
    do {                                                                                          \
        checks++;                                                                                 \
        if (!(c)) {                                                                               \
            failures++;                                                                           \
            fprintf(stderr, "mods_folder_test: FAIL line %d: %s\n", __LINE__, #c);                \
        }                                                                                         \
    } while (0)

static char base[1024];

static void put(const char *relative, const char *text)
{
    char path[2048], dir[2048];
    snprintf(path, sizeof path, "%s/%s", base, relative);
    /* make the folders on the way */
    for (char *p = path + strlen(base) + 1; *p; p++) {
        if (*p == '/') {
            snprintf(dir, sizeof dir, "%.*s", (int)(p - path), path);
            p4_os_mkdir(dir);
        }
    }
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        fprintf(stderr, "mods_folder_test: cannot write %s\n", path);
        exit(2);
    }
    fputs(text, f);
    fclose(f);
}

static int read_all(const char *ps2_path, char *out, size_t cap)
{
    int fd = vfs_open(ps2_path, 0), n;
    if (fd < 0) return -1;
    n = vfs_read(fd, out, (int)cap - 1);
    vfs_close(fd);
    if (n < 0) return -1;
    out[n] = '\0';
    return n;
}

static int listed(const char *dir, const char *name, int want_dir)
{
    char entry[256];
    int dh = vfs_dir_open(dir), is_dir, found = 0;
    long long size;
    if (dh < 0) return 0;
    while (vfs_dir_next(dh, entry, sizeof entry, &is_dir, &size) == 1)
        if (strcmp(entry, name) == 0 && is_dir == want_dir) found = 1;
    vfs_dir_close(dh);
    return found;
}

static void test_args(void)
{
    P4ModsLaunch l;
    char *qt[] = {"p3pc.exe", "-nogui", "-elf", "C:\\Mods\\P3F\\elf\\SLUS_216.21.elf", "-fastboot", "--", "C:\\Games\\P3F.iso", NULL};
    char *old[] = {"p3pc.exe", "--nogui", "--elf=D:/out/SLUS_216.21.ELF", NULL};
    char *mods[] = {"p3pc", "--mods", "/home/me/p3f mods", "/home/me/p3f.iso", NULL};
    char *elf_path[] = {"p3pc", "SLUS_216.21", NULL};
    char *help[] = {"p3pc", "--help", NULL};
    char *bare[] = {"p3pc", NULL};
    char *root_elf[] = {"p3pc", "-nogui", "-elf", "C:\\SLUS_216.21.elf", NULL};

    CHECK(p4mods_parse_args(7, qt, &l) == P4MODS_LAUNCH_PCSX2);
    CHECK(strcmp(l.mods, "C:\\Mods\\P3F\\elf") == 0);
    CHECK(strcmp(l.iso, "C:\\Games\\P3F.iso") == 0);
    CHECK(strcmp(l.elf, "C:\\Mods\\P3F\\elf\\SLUS_216.21.elf") == 0);
    CHECK(l.ignored == 2 && l.error[0] == '\0');
    CHECK(p4mods_parse_args(3, old, &l) == P4MODS_LAUNCH_PCSX2);
    CHECK(strcmp(l.mods, "D:/out") == 0 && l.iso[0] == '\0');
    CHECK(p4mods_parse_args(4, mods, &l) == P4MODS_LAUNCH_MODS);
    CHECK(strcmp(l.mods, "/home/me/p3f mods") == 0 && strcmp(l.iso, "/home/me/p3f.iso") == 0);
    CHECK(p4mods_parse_args(2, elf_path, &l) == P4MODS_LAUNCH_NONE);
    CHECK(p4mods_parse_args(2, help, &l) == P4MODS_LAUNCH_NONE);
    CHECK(p4mods_parse_args(1, bare, &l) == P4MODS_LAUNCH_NONE);
    CHECK(p4mods_parse_args(4, root_elf, &l) == P4MODS_LAUNCH_PCSX2 && strcmp(l.mods, "C:\\") == 0);
}

static void test_overlaps(void)
{
    char data[1200], inside[1200], parent[1200];
    snprintf(data, sizeof data, "%s/orpheus-data", base);
    snprintf(inside, sizeof inside, "%s/orpheus-data/mods", base);
    snprintf(parent, sizeof parent, "%s", base);
    p4_os_mkdir(data);
    p4_os_mkdir(inside);
    CHECK(p4mods_overlaps(data, data));     /* the same folder */
    CHECK(p4mods_overlaps(parent, data));   /* the mods folder holds Orpheus's: Aemulus would empty it */
    CHECK(!p4mods_overlaps(inside, data));  /* a folder inside Orpheus's: fine */
    CHECK(!p4mods_overlaps("", data));
}

int main(void)
{
    char mods[1100], dev[1100], buf[256];
    P4VfsOrigin origin;
    int fd, is_dir;
    long long size;

#ifdef _WIN32
    const char *tmp = getenv("TEMP");
    snprintf(base, sizeof base, "%s/mods_folder_test_%lu", tmp ? tmp : ".", (unsigned long)GetCurrentProcessId());
#else
    snprintf(base, sizeof base, "/tmp/mods_folder_test_%ld", (long)getpid());
#endif
    p4_os_mkdir(base);
    test_args();
    test_overlaps();

    /* An Aemulus output folder (upper case on Windows; mixed here to prove case does not matter), and a developer override. */
    put("aem/SLUS_216.21.ELF", "the game executable Aemulus keeps");
    put("aem/data/Field/f001.bin", "mod field");
    put("aem/DATA/INIT/ITEMTBL.BIN", "mod items");
    put("aem/BTL/BATTLE/MSG.TBL", "mod battle text");
    put("aem/BGM/01.ADX", "mod music");
    put("aem/SND/keep.txt", "aemulus keeps SND");
    put("aem/Data/OpEd/op_title.bin", "mod title art"); /* issue #9: what turns the 16:9 title rows off */
    put("dev/DATA/INIT/ITEMTBL.BIN", "developer items");
    snprintf(mods, sizeof mods, "%s/aem", base);
    snprintf(dev, sizeof dev, "%s/dev", base);

    /* mods off: no folder, nothing registered */
    p4_os_setenv("P4PC_MODS_DIR", "", 1);
    CHECK(p4mods_register() == 0 && p4mods_file_count() == 0);
    CHECK(!p4mods_replaces_data("OPED/OP_TITLE.BIN"));
    /* a missing folder: refused, the game would start without mods */
    {
        char missing[1200];
        snprintf(missing, sizeof missing, "%s/nope", base);
        p4_os_setenv("P4PC_MODS_DIR", missing, 1);
        CHECK(p4mods_register() == -1 && p4mods_file_count() == 0);
    }
    p4_os_setenv("P4PC_MODS_DIR", mods, 1);
    CHECK(p4mods_register() == 0);
    CHECK(p4mods_file_count() == 6); /* the ELF is left out */
    CHECK(p4mods_replaces_data("OPED/OP_TITLE.BIN"));  /* named DATA/... in the folder, any case */
    CHECK(p4mods_replaces_data("FIELD/F001.BIN"));
    CHECK(!p4mods_replaces_data("OPED/OP_LOGO.BIN"));  /* not in the folder */
    CHECK(!p4mods_replaces_data("OPED"));              /* a folder is not a file */
    CHECK(vfs_mount(NULL, dev) == 0);
    p4mods_report();

    CHECK(read_all("cdrom0:\\DATA\\FIELD\\F001.BIN;1", buf, sizeof buf) > 0 && strcmp(buf, "mod field") == 0);
    CHECK(read_all("data/field/f001.bin", buf, sizeof buf) > 0 && strcmp(buf, "mod field") == 0);
    CHECK(read_all("BTL\\BATTLE\\MSG.TBL", buf, sizeof buf) > 0 && strcmp(buf, "mod battle text") == 0);
    CHECK(read_all("BGM/01.ADX", buf, sizeof buf) > 0 && strcmp(buf, "mod music") == 0);
    CHECK(read_all("DATA/INIT/ITEMTBL.BIN", buf, sizeof buf) > 0 && strcmp(buf, "developer items") == 0); /* developer wins */
    CHECK(vfs_open("SLUS_216.21.ELF", 0) < 0);
    CHECK(vfs_open("DATA/FIELD/F002.BIN", 0) < 0); /* not in the folder, no disc */
    CHECK(vfs_stat("DATA/FIELD", &is_dir, &size) == 0 && is_dir);
    CHECK(vfs_stat("DATA/FIELD/F001.BIN", &is_dir, &size) == 0 && !is_dir && size == 9);
    CHECK(listed("DATA/FIELD", "F001.BIN", 0));
    CHECK(listed("", "BTL", 1) && listed("", "DATA", 1) && !listed("", "SLUS_216.21.ELF", 0));
    fd = vfs_open("DATA/FIELD/F001.BIN", 0);
    CHECK(fd >= 0 && vfs_origin(fd, &origin) == 0 && origin.kind == P4_VFS_MOD && strcmp(origin.provider, "mods") == 0);
    if (fd >= 0) vfs_close(fd);

    /* Aemulus with a loadout: one enabled package ships a .pnach, one a texture pack, one only files, one disabled with a pnach */
    put("aemulus/Config/Config.xml", "<?xml version=\"1.0\"?>\n<AemulusConfig>\n  <game>Persona 3 FES</game>\n  <p3fConfig>\n"
                                     "    <modDir>C:\\Mods\\elf</modDir>\n    <loadout>Default</loadout>\n  </p3fConfig>\n</AemulusConfig>\n");
    put("aemulus/Config/Persona 3 FES/Default.xml",
        "<Packages>\n <packages>\n"
        "  <Package><name>Fix &amp; Patch</name><path>FixPatch</path><enabled>true</enabled><id>a</id></Package>\n"
        "  <Package><name>HD Textures</name><path>HDTex</path><enabled>true</enabled><id>b</id></Package>\n"
        "  <Package><name>New Text</name><path>NewText</path><enabled>true</enabled><id>c</id></Package>\n"
        "  <Package><name>Off Cheat</name><path>OffCheat</path><enabled>false</enabled><id>d</id></Package>\n"
        " </packages>\n</Packages>\n");
    put("aemulus/Packages/Persona 3 FES/FixPatch/cheats/fix.pnach", "patch=1,EE,00000000,word,00000000\n");
    put("aemulus/Packages/Persona 3 FES/HDTex/texture_override/a.png", "png");
    put("aemulus/Packages/Persona 3 FES/NewText/DATA/x.bmd", "bmd");
    put("aemulus/Packages/Persona 3 FES/OffCheat/cheats/off.pnach", "x");
    {
        char aem[1200], msg[2048];
        snprintf(aem, sizeof aem, "%s/aemulus", base);
        CHECK(chdir(aem) == 0);
        CHECK(p4mods_aemulus_notice(mods, msg, sizeof msg) == 2);
        CHECK(strstr(msg, "Fix & Patch: PCSX2 code patch") != NULL);
        CHECK(strstr(msg, "HD Textures: PCSX2 texture replacement") != NULL);
        CHECK(strstr(msg, "New Text") == NULL && strstr(msg, "Off Cheat") == NULL);
        CHECK(chdir(base) == 0);
        CHECK(p4mods_aemulus_notice(mods, msg, sizeof msg) == 0 && msg[0] == '\0'); /* no Aemulus here */
    }

    printf("mods_folder_test: %s (%d checks, %d failed)\n", failures ? "FAILED" : "ok", checks, failures);
    return failures ? 1 : 0;
}
