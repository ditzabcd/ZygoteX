#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <sys/prctl.h>
#include <sys/ptrace.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "logging.h"
#include "misc.h"
#include "ptrace_clear.h"

void ptrace_clear(void) {
  struct kernel_version kv = parse_kversion();
  if (kv.major > 5 || (kv.major == 5 && kv.minor >= 10)) {
    return;
  }

  int sv[2];
  if (pipe(sv) != 0) return;

  pid_t parent_pid = getpid();
  pid_t child = fork();
  if (child < 0) {
    close(sv[0]);
    close(sv[1]);
    return;
  }

  if (child == 0) {
    close(sv[0]);
    if (ptrace(PTRACE_ATTACH, parent_pid, NULL, NULL) == 0) {
      int status = 0;
      if (waitpid(parent_pid, &status, __WALL) > 0 && WIFSTOPPED(status)) {
        ptrace(PTRACE_DETACH, parent_pid, NULL, NULL);
      }
    }
    uint8_t done = 1;
    ssize_t ignored = write(sv[1], &done, sizeof(done));
    (void)ignored;
    close(sv[1]);
    _exit(0);
  }

  close(sv[1]);
  uint8_t ack = 0;
  ssize_t ignored = read(sv[0], &ack, sizeof(ack));
  (void)ignored;
  close(sv[0]);

  int status = 0;
  waitpid(child, &status, 0);
  LOGD("Cleared legacy ptrace state on kernel %d.%d.%d", kv.major, kv.minor, kv.patch);
}
