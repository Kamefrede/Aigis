/* cc -std=gnu11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_shadercache_test.c -o gxm_shadercache_test && ./gxm_shadercache_test
 * src/render/gxm/shadercache.h: a kept program reads back whole, and a file cut at any length, changed in any byte or from an older version is
 * refused; a write that fails leaves the file before it and nothing beside it. */
#include "../../../src/render/gxm/shadercache.h"

#define CHECK(ok, what) do { if (!(ok)) { printf("wrong: %s\n", what); return 1; } } while (0)

static int put(const char *path, const void *data, size_t size)
{
    FILE *f = fopen(path, "wb");
    const int ok = f != NULL && fwrite(data, 1, size, f) == size;
    return f != NULL && fclose(f) == 0 && ok;
}

static size_t get(const char *path, uint8_t *data, size_t room)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) return 0;
    const size_t size = fread(data, 1, room, f);
    fclose(f);
    return size;
}

int main(void)
{
    char dir[] = "/tmp/gxm-cache-XXXXXX", path[128], part[136], missing[160];
    if (mkdtemp(dir) == NULL) return 2;
    snprintf(path, sizeof path, "%s/a.gxp", dir);
    snprintf(part, sizeof part, "%s.part", path);
    uint8_t program[600], file[700];
    for (size_t i = 0; i < sizeof program; i++) program[i] = (uint8_t)(i * 37u + i / 7u);
    size_t size = 0;
    CHECK(gxm_cache_read(path, &size) == NULL, "a missing file read");
    CHECK(gxm_cache_write(path, program, sizeof program), "not written");
    uint8_t *back = gxm_cache_read(path, &size);
    CHECK(back != NULL && size == sizeof program && memcmp(back, program, size) == 0, "not read back whole");
    free(back);
    const size_t whole = get(path, file, sizeof file);
    for (size_t cut = 0; cut < whole; cut++) {
        CHECK(put(path, file, cut), "test file");
        CHECK(gxm_cache_read(path, &size) == NULL, "a cut file read");
    }
    for (size_t at = 0; at < whole; at++) {
        file[at] ^= 4;
        CHECK(put(path, file, whole), "test file");
        CHECK(gxm_cache_read(path, &size) == NULL, "a changed file read");
        file[at] ^= 4;
    }
    CHECK(put(path, program, sizeof program), "test file");
    CHECK(gxm_cache_read(path, &size) == NULL, "a file without its hash read");
    CHECK(gxm_cache_write(path, program, 100) && (back = gxm_cache_read(path, &size)) != NULL && size == 100, "a bad file not replaced");
    free(back);
    CHECK(access(part, F_OK) != 0, "the unfinished name left behind");
    snprintf(missing, sizeof missing, "%s/none/a.gxp", dir);
    CHECK(!gxm_cache_write(missing, program, 100), "a write into a missing folder taken for done");
    /* a full card: /dev/full takes no byte */
    CHECK(symlink("/dev/full", part) == 0, "test link");
    CHECK(!gxm_cache_write(path, program, sizeof program), "a write to a full card taken for done");
    CHECK(access(part, F_OK) != 0, "the unfinished file of a full card left behind");
    CHECK((back = gxm_cache_read(path, &size)) != NULL && size == 100, "the file before a failed write lost");
    free(back);
    remove(path);
    rmdir(dir);
    puts("gxm_shadercache_test: ok");
    return 0;
}
