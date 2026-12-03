#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "daemon.h"
#include "logging.h"
#include "misc.h"
#include "monitor.h"
#include "ptracer.h"

static void print_usage(const char *prog) {
  printf("ZygoteX Ptracer %s\n", ZKSU_VERSION);
  printf("Usage:\n");
  printf("  %s monitor          Start Zygote process monitor\n", prog);
  printf("  %s trace <pid>      Inject ZygoteX into target pid\n", prog);
  printf("  %s info             Query active ZygoteX daemon status\n", prog);
  printf("  %s version          Print version string\n", prog);
}

static int cmd_info(void) {
  struct zygotex_info info;
  if (!zygotexd_get_info(&info)) {
    fprintf(stderr, "ZygoteX daemon is not running or unreachable.\n");
    return 1;
  }

  const char *root_name = "Unknown";
  if (info.flags & (1u << 29)) root_name = "KernelSU";
  else if (info.flags & (1u << 28)) root_name = "APatch";
  else if (info.flags & (1u << 30)) root_name = "Magisk";

  printf("ZygoteX Daemon (" LP_SELECT("32-bit", "64-bit") ")\n");
  printf("  Version : %s\n", ZKSU_VERSION);
  printf("  PID     : %d\n", info.pid);
  printf("  Root    : %s\n", root_name);
  printf("  Modules : %zu\n", info.modules_count);

  for (size_t i = 0; i < info.modules_count; i++) {
    printf("    - %s\n", info.modules[i]);
  }

  free_zygotex_info(&info);
  return 0;
}

int main(int argc, char *argv[]) {
  if (argc < 2) {
    print_usage(argv[0]);
    return 1;
  }

  if (strcmp(argv[1], "monitor") == 0) {
    init_monitor();
    return 0;
  }

  if (strcmp(argv[1], "trace") == 0) {
    if (argc < 3) {
      fprintf(stderr, "Missing <pid> argument.\n");
      return 1;
    }
    int pid = parse_int(argv[2]);
    if (pid <= 1) {
      fprintf(stderr, "Invalid pid: %s\n", argv[2]);
      return 1;
    }
    return trace_zygote((pid_t)pid) ? 0 : 1;
  }

  if (strcmp(argv[1], "info") == 0) {
    return cmd_info();
  }

  if (strcmp(argv[1], "version") == 0) {
    printf("ZygoteX %s\n", ZKSU_VERSION);
    return 0;
  }

  print_usage(argv[0]);
  return 1;
}
