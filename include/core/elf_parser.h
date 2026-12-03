#ifndef ZYGOTEX_CORE_ELF_PARSER_H
#define ZYGOTEX_CORE_ELF_PARSER_H

#include "core/common.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

zx_status_t zx_parse_self_maps(const char *lib_name, uintptr_t *load_addr, uintptr_t *text_bias);

#ifdef __cplusplus
}
#endif

#endif /* ZYGOTEX_CORE_ELF_PARSER_H */
