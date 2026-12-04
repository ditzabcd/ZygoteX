#include "core/common.h"

__attribute__((constructor)) static void zx_loader_constructor(void) {
    LOGI("ZygoteX loader initialized (" ZX_VER_NAME ")");
}
