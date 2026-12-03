#include "core/common.h"
#include "core/elf_parser.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Parse /proc/self/maps or /proc/[pid]/maps to find library load address */
zx_status_t zx_parse_self_maps(const char *lib_name, uintptr_t *load_addr, uintptr_t *text_bias) {
    if (lib_name == NULL || load_addr == NULL) {
        return ZX_ERR_INVALID_ARG;
    }

    FILE *f = fopen("/proc/self/maps", "r");
    if (f == NULL) {
        return ZX_ERR_IO;
    }

    char line[512];
    bool found = false;
    uintptr_t base = 0;
    uintptr_t offset = 0;

    while (fgets(line, sizeof(line), f) != NULL) {
        if (strstr(line, lib_name) != NULL) {
            unsigned long s_start = 0, s_end = 0, s_off = 0;
            unsigned int maj = 0, min = 0;
            unsigned long ino = 0;
            int path_pos = 0;

            if (sscanf(line, "%lx-%lx %*4s %lx %x:%x %lu %n",
                       &s_start, &s_end, &s_off, &maj, &min, &ino, &path_pos) >= 3) {
                base = (uintptr_t)s_start;
                offset = (uintptr_t)s_off;
                found = true;
                break;
            }
        }
    }

    fclose(f);

    if (!found) {
        return ZX_ERR_NOT_FOUND;
    }

    *load_addr = base;
    if (text_bias != NULL) {
        *text_bias = base - offset;
    }

    return ZX_OK;
}
