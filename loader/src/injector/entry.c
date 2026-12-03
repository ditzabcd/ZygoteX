#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/stat.h>

#include "daemon.h"
#include "hook.h"
#include "logging.h"
#include "misc.h"
#include "ptrace_clear.h"
#include "registers.h"

#define SELF_LIB_PATH "/data/adb/modules/zygotex/lib" LP_SELECT("", "64") "/libzygisk.so"

void *start_addr = NULL;
size_t block_size = 0;
dev_t self_dev = 0;
ino_t self_ino = 0;

__attribute__((visibility("default")))
void entry(void *addr, size_t size) {
  LOGI("ZygoteX injector entry (addr=%p, size=%zu)", addr, size);

  start_addr = addr;
  block_size = size;

  struct stat st;
  if (stat(SELF_LIB_PATH, &st) == 0) {
    self_dev = st.st_dev;
    self_ino = st.st_ino;
  } else {
    PLOGE("stat %s", SELF_LIB_PATH);
  }

  ptrace_clear();
  zx_install_hooks();

  if (!zygotexd_zygote_injected()) {
    LOGW("Failed to notify zygotexd of zygote injection");
  }

  registers_clear();
}
