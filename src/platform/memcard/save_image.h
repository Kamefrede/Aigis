#ifndef P4PC_SAVE_IMAGE_H
#define P4PC_SAVE_IMAGE_H
#include <stddef.h>
/* Full retail-format image including version word. No guest state/filesystem. */
int p4save_image_validate(const void *data, size_t size, char *error, size_t capacity);
/* Whether the game would load this save: its own check (datVerifySaveImage) and its walk over the chunks (datApplySaveImage), but never past the end. It takes a
 * save whose summary or end mark alone is damaged, as the game does. */
int p4save_image_loads(const void *data, size_t size);
#endif
