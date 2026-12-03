#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ptrace.h>
#include <sys/wait.h>
#include <unistd.h>

#include "logging.h"
#include "misc.h"
#include "ptracer.h"
#include "remote_csoloader.h"
#include "utils.h"

#define LIBZYGISK_PATH "/data/adb/modules/zygotex/lib" LP_SELECT("", "64") "/libzygisk.so"

static void clean_detach(pid_t pid) {
  /* Ensure target is stopped cleanly before PTRACE_DETACH to prevent ESRCH/race */
  int status = 0;
  pid_t res = waitpid(pid, &status, WNOHANG | __WALL);
  if (res == 0) {
    kill(pid, SIGSTOP);
    ptrace_wait_for_signal(pid, &status, SIGSTOP);
  }

  if (ptrace(PTRACE_DETACH, pid, NULL, NULL) == -1 && errno != ESRCH) {
    PLOGE("PTRACE_DETACH(%d)", pid);
  }
}

bool trace_zygote(pid_t pid) {
  LOGI("Attaching to zygote process %d", pid);

  if (ptrace(PTRACE_ATTACH, pid, NULL, NULL) == -1) {
    PLOGE("PTRACE_ATTACH(%d)", pid);
    return false;
  }

  int status = 0;
  if (!ptrace_wait_for_signal(pid, &status, SIGSTOP)) {
    clean_detach(pid);
    return false;
  }

  zx_regs_t regs;
  memset(&regs, 0, sizeof(regs));
  if (!ptrace_get_regs(pid, &regs)) {
    clean_detach(pid);
    return false;
  }

  struct remote_load_result load_res;
  if (!remote_csoloader_inject(pid, &regs, LIBZYGISK_PATH, "entry", &load_res)) {
    LOGE("Failed to inject %s into pid %d", LIBZYGISK_PATH, pid);
    clean_detach(pid);
    return false;
  }

  LOGI("Injected %s into pid %d at %p (size=%zu, entry=%p)",
       LIBZYGISK_PATH, pid, (void *)load_res.map_base, load_res.map_size, (void *)load_res.entry_addr);

  uintptr_t args[2] = {
    load_res.map_base,
    (uintptr_t)load_res.map_size
  };

  /* Invoke entry(start_addr, block_size); returns to 0x0 triggering controlled SIGSEGV */
  ptrace_remote_call(pid, &regs, load_res.entry_addr, 0x0, args, 2);

  /* Restore original registers before detaching */
  if (!ptrace_set_regs(pid, &regs)) {
    LOGE("Failed to restore registers in pid %d", pid);
  }

  if (ptrace(PTRACE_DETACH, pid, NULL, NULL) == -1 && errno != ESRCH) {
    PLOGE("PTRACE_DETACH(%d) after injection", pid);
    return false;
  }

  LOGI("Successfully injected and detached from zygote %d", pid);
  return true;
}
