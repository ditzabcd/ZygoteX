#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "daemon.h"
#include "logging.h"
#include "socket_utils.h"

static int connect_daemon_socket(void) {
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd == -1) {
    PLOGE("socket");
    return -1;
  }

  struct sockaddr_un addr = {
    .sun_family = AF_UNIX
  };
  strncpy(addr.sun_path, PATH_CP_NAME, sizeof(addr.sun_path) - 1);

  int ret;
  do {
    ret = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
  } while (ret == -1 && errno == EINTR);

  if (ret == -1) {
    PLOGE("connect %s", PATH_CP_NAME);
    close(fd);
    return -1;
  }

  return fd;
}

bool zygotexd_zygote_injected(void) {
  int fd = connect_daemon_socket();
  if (fd == -1) return false;

  bool ok = (write_uint8_t(fd, (uint8_t)ZygoteInjected) == (ssize_t)sizeof(uint8_t));
  close(fd);
  return ok;
}

uint32_t zygotexd_get_process_flags(uid_t uid, const char *process) {
  int fd = connect_daemon_socket();
  if (fd == -1) return 0;

  uint32_t flags = 0;

  if (write_uint8_t(fd, (uint8_t)GetProcessFlags) != (ssize_t)sizeof(uint8_t)) {
    LOGE("Failed to send GetProcessFlags action");
    goto done;
  }

  if (write_uint32_t(fd, (uint32_t)uid) != (ssize_t)sizeof(uint32_t)) {
    LOGE("Failed to send uid");
    goto done;
  }

  if (write_string(fd, process != NULL ? process : "") == -1) {
    LOGE("Failed to send process name");
    goto done;
  }

  if (read_uint32_t(fd, &flags) != (ssize_t)sizeof(uint32_t)) {
    LOGE("Failed to read process flags");
    flags = 0;
  }

done:
  close(fd);
  return flags;
}

void free_zygotex_info(struct zygotex_info *info) {
  if (info == NULL) return;

  if (info->modules != NULL) {
    for (size_t i = 0; i < info->modules_count; i++) {
      free(info->modules[i]);
    }
    free(info->modules);
  }

  memset(info, 0, sizeof(*info));
}

bool zygotexd_get_info(struct zygotex_info *info) {
  if (info == NULL) return false;
  memset(info, 0, sizeof(*info));

  int fd = connect_daemon_socket();
  if (fd == -1) return false;

  if (write_uint8_t(fd, (uint8_t)GetInfo) != (ssize_t)sizeof(uint8_t)) {
    close(fd);
    return false;
  }

  uint32_t daemon_pid = 0;
  if (read_uint32_t(fd, &info->flags) != (ssize_t)sizeof(uint32_t) ||
      read_uint32_t(fd, &daemon_pid) != (ssize_t)sizeof(uint32_t) ||
      read_size_t(fd, &info->modules_count) != (ssize_t)sizeof(size_t)) {
    close(fd);
    return false;
  }

  info->pid = (pid_t)daemon_pid;

  if (info->modules_count > 0) {
    info->modules = calloc(info->modules_count, sizeof(char *));
    if (info->modules == NULL) {
      close(fd);
      return false;
    }

    for (size_t i = 0; i < info->modules_count; i++) {
      info->modules[i] = read_string_alloc(fd);
      if (info->modules[i] == NULL) {
        close(fd);
        free_zygotex_info(info);
        return false;
      }
    }
  }

  close(fd);
  return true;
}

void free_modules(struct zygisk_modules *modules) {
  if (modules == NULL) return;

  if (modules->modules != NULL) {
    for (size_t i = 0; i < modules->modules_count; i++) {
      free(modules->modules[i]);
    }
    free(modules->modules);
  }

  modules->modules = NULL;
  modules->modules_count = 0;
}

bool zygotexd_read_modules(struct zygisk_modules *modules) {
  if (modules == NULL) return false;

  modules->modules = NULL;
  modules->modules_count = 0;

  int fd = connect_daemon_socket();
  if (fd == -1) return false;

  if (write_uint8_t(fd, (uint8_t)ReadModules) != (ssize_t)sizeof(uint8_t)) {
    close(fd);
    return false;
  }

  size_t count = 0;
  if (read_size_t(fd, &count) != (ssize_t)sizeof(size_t)) {
    close(fd);
    return false;
  }

  if (count == 0) {
    close(fd);
    return true;
  }

  modules->modules = calloc(count, sizeof(char *));
  if (modules->modules == NULL) {
    close(fd);
    return false;
  }

  modules->modules_count = count;

  for (size_t i = 0; i < count; i++) {
    modules->modules[i] = read_string_alloc(fd);
    if (modules->modules[i] == NULL) {
      close(fd);
      free_modules(modules);
      return false;
    }
  }

  close(fd);
  return true;
}

int zygotexd_connect_companion(size_t index) {
  int fd = connect_daemon_socket();
  if (fd == -1) return -1;

  if (write_uint8_t(fd, (uint8_t)RequestCompanionSocket) != (ssize_t)sizeof(uint8_t) ||
      write_size_t(fd, index) != (ssize_t)sizeof(size_t)) {
    close(fd);
    return -1;
  }

  uint8_t ready = 0;
  if (read_uint8_t(fd, &ready) != (ssize_t)sizeof(uint8_t) || ready != 1) {
    close(fd);
    return -1;
  }

  return fd;
}

int zygotexd_get_module_dir(size_t index) {
  int fd = connect_daemon_socket();
  if (fd == -1) return -1;

  if (write_uint8_t(fd, (uint8_t)GetModuleDir) != (ssize_t)sizeof(uint8_t) ||
      write_size_t(fd, index) != (ssize_t)sizeof(size_t)) {
    close(fd);
    return -1;
  }

  int dir_fd = read_fd(fd);
  close(fd);
  return dir_fd;
}

void zygotexd_zygote_restart(void) {
  int fd = connect_daemon_socket();
  if (fd == -1) return;

  write_uint8_t(fd, (uint8_t)ZygoteRestart);
  close(fd);
}

bool zygotexd_update_mns(enum mount_namespace_state mns_state, char *ns_path, size_t ns_path_size) {
  if (ns_path == NULL || ns_path_size == 0) return false;

  int fd = connect_daemon_socket();
  if (fd == -1) return false;

  bool success = false;
  uint32_t self_pid = (uint32_t)getpid();

  if (write_uint8_t(fd, (uint8_t)UpdateMountNamespace) != (ssize_t)sizeof(uint8_t) ||
      write_uint32_t(fd, self_pid) != (ssize_t)sizeof(uint32_t) ||
      write_uint8_t(fd, (uint8_t)mns_state) != (ssize_t)sizeof(uint8_t)) {
    goto done;
  }

  uint32_t daemon_pid = 0;
  uint32_t ns_fd = 0;
  if (read_uint32_t(fd, &daemon_pid) != (ssize_t)sizeof(uint32_t) ||
      read_uint32_t(fd, &ns_fd) != (ssize_t)sizeof(uint32_t)) {
    goto done;
  }

  if (daemon_pid == 0 || ns_fd == 0) {
    LOGE("Daemon failed to provide mount namespace fd");
    goto done;
  }

  int written = snprintf(ns_path, ns_path_size, "/proc/%u/fd/%u", daemon_pid, ns_fd);
  if (written < 0 || (size_t)written >= ns_path_size) {
    LOGE("Mount namespace path buffer too small");
    goto done;
  }

  success = true;

done:
  close(fd);
  return success;
}

bool zygotexd_remove_module(size_t index) {
  int fd = connect_daemon_socket();
  if (fd == -1) return false;

  bool success = false;

  if (write_uint8_t(fd, (uint8_t)RemoveModule) != (ssize_t)sizeof(uint8_t) ||
      write_size_t(fd, index) != (ssize_t)sizeof(size_t)) {
    goto done;
  }

  uint8_t ack = 0;
  if (read_uint8_t(fd, &ack) == (ssize_t)sizeof(uint8_t) && ack == 1) {
    success = true;
  }

done:
  close(fd);
  return success;
}
