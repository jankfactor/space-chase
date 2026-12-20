#include "palette.h"

#include <stdio.h>

#include "utils.h"

unsigned int fog_table[64 * 2 * 256];

/**
 * Loads a lookup table for the bayer dithering effect.
 */
int load_fog_lookup(void) {
    FILE *file;
    char buf[256];
    char *ptr;
    const char *filename = "assets.lookup";

    sprintf(&buf[0], "%s.%s", g_base_dir_path, filename);
    ptr = &buf[0];

    file = fopen(ptr, "r");
    if (file == NULL) {
        printf("Failed to open file: %s\n", ptr);
        return 1;
    }

    fread(fog_table, sizeof(unsigned int), (64 * 2 * 256), file);

    fclose(file);

    return 0;
}
