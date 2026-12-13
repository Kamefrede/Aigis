/* The identity of the game this tree runs: Persona 3 FES (PS2, NTSC-U, SLUS_216.21).
 *
 * The port is one game's native build; what differs between Persona-series games and is not the engine lives here, in the one place
 * the platform layer reads it from: the executable's name on the disc, the disc's container files, the memory-card save names and the
 * title strings. Izanagi (Persona 4, SLUS_217.82) spelled these inline in a dozen files; tools/game_profile.py is the build tools' side
 * of the same table. The values are string literals so format strings and path joins can concatenate them.
 */
#ifndef P4PC_GAME_PROFILE_H
#define P4PC_GAME_PROFILE_H

#include <stdint.h>

#define P4_GAME_ID "p3"
#define P4_GAME_TITLE "Shin Megami Tensei: Persona 3 FES"
#define P4_GAME_SHORT_TITLE "Persona 3 FES"
#define P4_GAME_REGION "USA"
#define P4_GAME_REGION_SHORT "US"
#define P4_GAME_SERIAL "SLUS-21621"
#define P4_GAME_ELF "SLUS_216.21"
/* SHA-1 of the retail executable (the disc's SLUS_216.21): the identity check the loader can make beyond "the file exists" */
#define P4_GAME_ELF_SHA1 "3929cd7c02be944f25ec6b924e5f1eab9bc5e9cb"
/* The retail disc image (redump 4125): 2,243,312 sectors of 2048 bytes. The disc check (src/platform/files/disc_check.h) only warns when a disc image has another size
 * (trimmed dumps exist); it blocks what cannot be the disc. */
#define P4_GAME_DISC_BYTES 4594302976LL

/* The disc's CVM containers, in the order the kwln mount list names them (retail image 0x578818: data, bgm, btl). */
#define P4_GAME_CVM_COUNT 3
#define P4_GAME_CVM_LABELS {"DATA", "BGM", "BTL"}
#define P4_GAME_CVM_FILES {"DATA.CVM", "BGM.CVM", "BTL.CVM"}

/* Memory-card save directories: /BASLUS-21621Save<N>/BASLUS-21621Save<N>, plus a second kind (`SaveG<N>`) the retail strings carry. */
#define P4_GAME_SAVE_PREFIX "BASLUS-21621Save"
#define P4_GAME_SAVE_PREFIX_G "BASLUS-21621SaveG"
#define P4_GAME_SAVE_SLOTS 16

/* Executable layout (tools/game_profile.py has the same numbers). */
#define P4_GAME_GP 0x007D2CF0u
#define P4_GAME_IMAGE_LO 0x00100000u
#define P4_GAME_IMAGE_HI 0x009ACC80u
#define P4_GAME_BSS_LO 0x007CDE80u
#define P4_GAME_BSS_HI 0x009ACC80u

typedef struct P4GameProfile {
    const char *id, *title, *short_title, *region, *serial, *elf_name, *elf_sha1;
    const char *save_prefix, *save_prefix_g;
    unsigned cvm_count;
    const char *cvm_labels[P4_GAME_CVM_COUNT], *cvm_files[P4_GAME_CVM_COUNT];
    uint32_t gp, image_lo, image_hi, bss_lo, bss_hi;
} P4GameProfile;

const P4GameProfile *p4_game_profile(void);

#endif /* P4PC_GAME_PROFILE_H */
