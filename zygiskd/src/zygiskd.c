#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include "constants.h"
#include "root_impl/common.h"
#include "utils.h"
#include "zygiskd.h"

struct zxd_module {
  char *name;
  char *lib_path;
  int companion_fd;
  bool valid;
};

struct zxd_context {
  struct zxd_module *modules;
  size_t len;
  int clean_mns_fd;
  int mounted_mns_fd;
  bool first_app_started;
};

struct monitor_msg_header {
  uint8_t cmd;
  uint32_t len;
} __attribute__((packed));

static struct zxd_context g_ctx = {
  .modules = NULL,
  .len = 0,
  .clean_mns_fd = -1,
  .mounted_mns_fd = -1,
  .first_app_started = false
};

static int spawn_companion(const char *lib_path) {
  int lib_fd = open(lib_path, O_RDONLY | O_CLOEXEC);
  if (lib_fd < 0) {
    PLOGE("open module library %s", lib_path);
    return -1;
  }

  int sv[2];
  if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) {
    PLOGE("socketpair companion");
    close(lib_fd);
    return -1;
  }

  /* Double-fork so companion is adopted by init and never becomes a zombie */
  pid_t p1 = fork();
  if (p1 < 0) {
    PLOGE("fork companion");
    close(lib_fd);
    close(sv[0]);
    close(sv[1]);
    return -1;
  }

  if (p1 == 0) {
    close(lib_fd);
    close(sv[0]);

    pid_t p2 = fork();
    if (p2 < 0) {
      close(sv[1]);
      _exit(1);
    }

    if (p2 == 0) {
      int flags = fcntl(sv[1], F_GETFD);
      if (flags >= 0) {
        fcntl(sv[1], F_SETFD, flags & ~FD_CLOEXEC);
      }

      char fd_arg[32];
      snprintf(fd_arg, sizeof(fd_arg), "%d", sv[1]);

      char *argv[] = {
        (char *)"zygiskd" LP_SELECT("32", "64"),
        (char *)"companion",
        fd_arg,
        NULL
      };

      execv(ZYGISKD_PATH, argv);
      _exit(127);
    }

    close(sv[1]);
    _exit(0);
  }

  close(sv[1]);

  int status = 0;
  pid_t waited;
  do {
    waited = waitpid(p1, &status, 0);
  } while (waited == -1 && errno == EINTR);

  ssize_t sent = write_fd(sv[0], lib_fd);
  close(lib_fd);

  if (sent < 0) {
    close(sv[0]);
    return -1;
  }

  uint8_t ready = 0;
  if (read_uint8_t(sv[0], &ready) != (ssize_t)sizeof(uint8_t) || ready != 1) {
    close(sv[0]);
    return -1;
  }

  return sv[0];
}

static void load_modules_list(void) {
  DIR *dir = opendir(MODULES_DIR);
  if (dir == NULL) {
    PLOGE("opendir %s", MODULES_DIR);
    return;
  }

  struct dirent *entry;
  while ((entry = readdir(dir)) != NULL) {
    if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
      continue;
    }

    if (strcmp(entry->d_name, "zygotex") == 0) {
      continue;
    }

    char mod_dir[PATH_MAX];
    snprintf(mod_dir, sizeof(mod_dir), "%s/%s", MODULES_DIR, entry->d_name);

    struct stat st;
    if (stat(mod_dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
      continue;
    }

    char flag_path[PATH_MAX];
    snprintf(flag_path, sizeof(flag_path), "%s/disable", mod_dir);
    if (access(flag_path, F_OK) == 0) continue;

    snprintf(flag_path, sizeof(flag_path), "%s/remove", mod_dir);
    if (access(flag_path, F_OK) == 0) continue;

    char lib_path[PATH_MAX];
    snprintf(lib_path, sizeof(lib_path), "%s/zygisk/%s.so", mod_dir, ARCH_LIB_NAME);
    if (access(lib_path, F_OK) != 0) {
      continue;
    }

    struct zxd_module *tmp = realloc(g_ctx.modules, (g_ctx.len + 1) * sizeof(struct zxd_module));
    if (tmp == NULL) {
      PLOGE("realloc modules");
      break;
    }

    g_ctx.modules = tmp;
    struct zxd_module *m = &g_ctx.modules[g_ctx.len];
    m->name = strdup(entry->d_name);
    m->lib_path = strdup(lib_path);
    m->companion_fd = spawn_companion(lib_path);
    m->valid = (m->name != NULL && m->lib_path != NULL);

    if (!m->valid) {
      free(m->name);
      free(m->lib_path);
      if (m->companion_fd >= 0) close(m->companion_fd);
      continue;
    }

    LOGI("Registered Zygisk module: %s (companion_fd=%d)", m->name, m->companion_fd);
    g_ctx.len++;
  }

  closedir(dir);
}

static void notify_monitor_zygote_injected(void) {
  int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (fd < 0) return;

  struct sockaddr_un addr = {
    .sun_family = AF_UNIX
  };
  strncpy(addr.sun_path, MONITOR_SOCKET_PATH, sizeof(addr.sun_path) - 1);

  struct monitor_msg_header msg = {
    .cmd = (uint8_t)MonitorZygoteInjected,
    .len = 0
  };

  sendto(fd, &msg, sizeof(msg), 0, (struct sockaddr *)&addr, sizeof(addr));
  close(fd);
}

static uint32_t build_root_impl_flags(void) {
  struct root_impl impl;
  get_impl(&impl);

  switch (impl.impl) {
    case KernelSU:
      return PROCESS_ROOT_IS_KSU;
    case APatch:
      return PROCESS_ROOT_IS_APATCH;
    case Magisk:
      return PROCESS_ROOT_IS_MAGISK;
    default:
      return 0;
  }
}

static void handle_get_process_flags(int client_fd) {
  uint32_t uid_raw = 0;
  char process[PROCESS_NAME_MAX_LEN] = { 0 };

  if (read_uint32_t(client_fd, &uid_raw) != (ssize_t)sizeof(uint32_t) ||
      read_string(client_fd, process, sizeof(process)) < 0) {
    return;
  }

  uid_t uid = (uid_t)uid_raw;
  uint32_t flags = build_root_impl_flags();

  if (uid_granted_root(uid)) {
    flags |= PROCESS_GRANTED_ROOT;
  }

  if (uid_should_umount(uid, process)) {
    flags |= PROCESS_ON_DENYLIST;
  }

  if (uid_is_manager(uid)) {
    flags |= PROCESS_IS_MANAGER;
  }

  if (!g_ctx.first_app_started && uid >= 10000U) {
    g_ctx.first_app_started = true;
    flags |= PROCESS_IS_FIRST_STARTED;
  }

  write_uint32_t(client_fd, flags);
}

static void handle_get_info(int client_fd) {
  uint32_t flags = build_root_impl_flags();
  uint32_t pid = (uint32_t)getpid();

  if (write_uint32_t(client_fd, flags) != (ssize_t)sizeof(uint32_t) ||
      write_uint32_t(client_fd, pid) != (ssize_t)sizeof(uint32_t) ||
      write_size_t(client_fd, g_ctx.len) != (ssize_t)sizeof(size_t)) {
    return;
  }

  for (size_t i = 0; i < g_ctx.len; i++) {
    if (write_string(client_fd, g_ctx.modules[i].name) < 0) {
      return;
    }
  }
}

static void handle_read_modules(int client_fd) {
  if (write_size_t(client_fd, g_ctx.len) != (ssize_t)sizeof(size_t)) {
    return;
  }

  for (size_t i = 0; i < g_ctx.len; i++) {
    if (write_string(client_fd, g_ctx.modules[i].lib_path) < 0) {
      return;
    }
  }
}

static void handle_request_companion(int client_fd) {
  size_t index = 0;
  if (read_size_t(client_fd, &index) != (ssize_t)sizeof(size_t)) {
    return;
  }

  if (index >= g_ctx.len || !g_ctx.modules[index].valid || g_ctx.modules[index].companion_fd < 0) {
    write_uint8_t(client_fd, 0);
    return;
  }

  if (write_uint8_t(client_fd, 1) != (ssize_t)sizeof(uint8_t)) {
    return;
  }

  write_fd(g_ctx.modules[index].companion_fd, client_fd);
}

static void handle_get_module_dir(int client_fd) {
  size_t index = 0;
  if (read_size_t(client_fd, &index) != (ssize_t)sizeof(size_t)) {
    return;
  }

  if (index >= g_ctx.len || !g_ctx.modules[index].valid) {
    return;
  }

  char dir_path[PATH_MAX];
  snprintf(dir_path, sizeof(dir_path), "%s/%s", MODULES_DIR, g_ctx.modules[index].name);

  int dir_fd = open(dir_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (dir_fd < 0) {
    PLOGE("open module dir %s", dir_path);
    return;
  }

  write_fd(client_fd, dir_fd);
  close(dir_fd);
}

static void handle_zygote_restart(void) {
  LOGI("Handling Zygote restart in zygiskd");

  if (g_ctx.clean_mns_fd >= 0) {
    close(g_ctx.clean_mns_fd);
    g_ctx.clean_mns_fd = -1;
  }

  if (g_ctx.mounted_mns_fd >= 0) {
    close(g_ctx.mounted_mns_fd);
    g_ctx.mounted_mns_fd = -1;
  }

  g_ctx.first_app_started = false;

  for (size_t i = 0; i < g_ctx.len; i++) {
    struct zxd_module *m = &g_ctx.modules[i];
    if (m->companion_fd >= 0) {
      close(m->companion_fd);
      m->companion_fd = -1;
    }
    if (m->valid && m->lib_path != NULL) {
      m->companion_fd = spawn_companion(m->lib_path);
    }
  }
}

static void handle_update_mns(int client_fd) {
  uint32_t target_pid = 0;
  uint8_t state_raw = 0;

  if (read_uint32_t(client_fd, &target_pid) != (ssize_t)sizeof(uint32_t) ||
      read_uint8_t(client_fd, &state_raw) != (ssize_t)sizeof(uint8_t)) {
    return;
  }

  enum MountNamespaceState state = (state_raw == (uint8_t)Clean) ? Clean : Mounted;
  int *cached_fd = (state == Clean) ? &g_ctx.clean_mns_fd : &g_ctx.mounted_mns_fd;

  if (*cached_fd < 0) {
    *cached_fd = save_mns_fd((pid_t)target_pid, state);
  }

  if (*cached_fd < 0) {
    write_uint32_t(client_fd, 0);
    write_uint32_t(client_fd, 0);
    return;
  }

  uint32_t our_pid = (uint32_t)getpid();
  uint32_t ns_fd = (uint32_t)(*cached_fd);
  write_uint32_t(client_fd, our_pid);
  write_uint32_t(client_fd, ns_fd);
}

static void handle_remove_module(int client_fd) {
  size_t index = 0;
  if (read_size_t(client_fd, &index) != (ssize_t)sizeof(size_t)) {
    return;
  }

  if (index >= g_ctx.len) {
    write_uint8_t(client_fd, 0);
    return;
  }

  struct zxd_module *m = &g_ctx.modules[index];
  LOGW("Removing unloadable module %s (index=%zu)", m->name != NULL ? m->name : "<unknown>", index);

  if (m->companion_fd >= 0) {
    close(m->companion_fd);
  }
  free(m->name);
  free(m->lib_path);

  if (index + 1 < g_ctx.len) {
    memmove(&g_ctx.modules[index], &g_ctx.modules[index + 1],
            (g_ctx.len - index - 1) * sizeof(struct zxd_module));
  }

  g_ctx.len--;
  write_uint8_t(client_fd, 1);
}

static void handle_client(int client_fd) {
  uint8_t action_raw = 0;
  if (read_uint8_t(client_fd, &action_raw) != (ssize_t)sizeof(uint8_t)) {
    close(client_fd);
    return;
  }

  switch ((enum DaemonSocketAction)action_raw) {
    case ZygoteInjected:
      notify_monitor_zygote_injected();
      break;
    case GetProcessFlags:
      handle_get_process_flags(client_fd);
      break;
    case GetInfo:
      handle_get_info(client_fd);
      break;
    case ReadModules:
      handle_read_modules(client_fd);
      break;
    case RequestCompanionSocket:
      handle_request_companion(client_fd);
      break;
    case GetModuleDir:
      handle_get_module_dir(client_fd);
      break;
    case ZygoteRestart:
      handle_zygote_restart();
      break;
    case UpdateMountNamespace:
      handle_update_mns(client_fd);
      break;
    case RemoveModule:
      handle_remove_module(client_fd);
      break;
    default:
      LOGW("Unknown daemon socket action: %u", action_raw);
      break;
  }

  close(client_fd);
}

static int create_daemon_socket(void) {
  unlink(PATH_CP_NAME);
  set_socket_create_context("u:r:zygote:s0");

  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    PLOGE("socket daemon");
    set_socket_create_context("u:r:init:s0");
    return -1;
  }

  struct sockaddr_un addr = {
    .sun_family = AF_UNIX
  };
  strncpy(addr.sun_path, PATH_CP_NAME, sizeof(addr.sun_path) - 1);

  if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
    PLOGE("bind %s", PATH_CP_NAME);
    close(fd);
    set_socket_create_context("u:r:init:s0");
    return -1;
  }

  if (listen(fd, 64) != 0) {
    PLOGE("listen %s", PATH_CP_NAME);
    close(fd);
    set_socket_create_context("u:r:init:s0");
    return -1;
  }

  chmod(PATH_CP_NAME, 0666);
  chcon_path(PATH_CP_NAME, "u:object_r:zygotex_file:s0");
  set_socket_create_context("u:r:init:s0");

  return fd;
}

void zygiskd_start(void) {
  signal(SIGPIPE, SIG_IGN);

  load_modules_list();

  int server_fd = create_daemon_socket();
  if (server_fd < 0) {
    LOGE("Failed to create ZygoteX daemon socket");
    return;
  }

  LOGI("Listening on %s (%zu modules loaded)", PATH_CP_NAME, g_ctx.len);

  while (true) {
    int client_fd = accept4(server_fd, NULL, NULL, SOCK_CLOEXEC);
    if (client_fd < 0) {
      if (errno == EINTR) continue;
      PLOGE("accept4");
      break;
    }

    handle_client(client_fd);
  }

  close(server_fd);
}
