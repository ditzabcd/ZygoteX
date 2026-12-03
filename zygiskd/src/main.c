#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "companion.h"
#include "constants.h"
#include "root_impl/common.h"
#include "utils.h"
#include "zygiskd.h"

static bool parse_fd_arg(const char *str, int *out_fd) {
  if (str == NULL || *str == '\0' || out_fd == NULL) return false;

  char *endptr = NULL;
  errno = 0;
  long val = strtol(str, &endptr, 10);
  if (errno != 0 || endptr == str || *endptr != '\0' || val <= 2 || val > INT_MAX) {
    return false;
  }

  *out_fd = (int)val;
  return true;
}

int main(int argc, char *argv[]) {
  if (argc >= 2) {
    if (strcmp(argv[1], "companion") == 0) {
      int fd = -1;
      if (argc < 3 || !parse_fd_arg(argv[2], &fd)) {
        LOGE("Invalid companion fd argument");
        return 1;
      }
      zygotex_companion_start(fd);
      return 0;
    }

    if (strcmp(argv[1], "version") == 0) {
      printf("ZygoteX Daemon %s\n", ZKSU_VERSION);
      return 0;
    }

    if (strcmp(argv[1], "root") == 0) {
      root_impls_setup();
      struct root_impl impl;
      get_impl(&impl);
      switch (impl.impl) {
        case KernelSU:
          printf("KernelSU\n");
          break;
        case APatch:
          printf("APatch\n");
          break;
        case Magisk:
          printf("Magisk\n");
          break;
        case Multiple:
          printf("Multiple\n");
          break;
        default:
          printf("None\n");
          break;
      }
      root_impl_cleanup();
      return 0;
    }
  }

  LOGI("Welcome to ZygoteXd" LP_SELECT("32", "64") " (" ZKSU_VERSION ")");

  if (!switch_mount_namespace(1)) {
    LOGE("Failed to switch to init mount namespace");
    return 1;
  }

  root_impls_setup();
  zygiskd_start();
  root_impl_cleanup();
  return 0;
}
