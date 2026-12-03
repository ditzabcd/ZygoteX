#include "core/common.h"
#include "zygisk/api.h"

__attribute__((constructor)) static void zx_loader_constructor(void) {
    LOGI("ZygoteX loader library initialized successfully (" ZX_VER_NAME ")");
}
