#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/system_properties.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <unistd.h>

#include "utils.h"

void get_property(const char *name, char *value) {
  if (value == NULL) return;
  value[0] = '\0';
  if (name == NULL) return;
  __system_property_get(name, value);
}

bool switch_mount_namespace(pid_t pid) {
  char ns_path[64];
  snprintf(ns_path, sizeof(ns_path), "/proc/%d/ns/mnt", pid);

  int fd = open(ns_path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    PLOGE("open %s", ns_path);
    return false;
  }

  bool ok = (setns(fd, CLONE_NEWNS) == 0);
  if (!ok) {
    PLOGE("setns %s", ns_path);
  }

  close(fd);
  return ok;
}

static bool should_umount_entry(const char *mount_point, const char *fs_type, const char *source) {
  if (strstr(mount_point, "/data/adb") != NULL) return true;
  if (strstr(source, "/data/adb") != NULL) return true;
  if (strcmp(source, "KSU") == 0 || strcmp(source, "APatch") == 0 || strcmp(source, "magisk") == 0) {
    return true;
  }

  if (strcmp(fs_type, "overlay") == 0) {
    if (strncmp(mount_point, "/system", 7) == 0 ||
        strncmp(mount_point, "/vendor", 7) == 0 ||
        strncmp(mount_point, "/product", 8) == 0 ||
        strncmp(mount_point, "/system_ext", 11) == 0 ||
        strncmp(mount_point, "/odm", 4) == 0) {
      return true;
    }
  }

  if (strcmp(fs_type, "tmpfs") == 0) {
    if (strncmp(mount_point, "/system", 7) == 0 ||
        strncmp(mount_point, "/vendor", 7) == 0 ||
        strncmp(mount_point, "/product", 8) == 0 ||
        strncmp(mount_point, "/system_ext", 11) == 0 ||
        strncmp(mount_point, "/odm", 4) == 0) {
      return true;
    }
  }

  return false;
}

void umount_root(void) {
  FILE *fp = fopen("/proc/self/mountinfo", "r");
  if (fp == NULL) {
    PLOGE("fopen /proc/self/mountinfo");
    return;
  }

  char **targets = NULL;
  size_t count = 0;
  size_t cap = 0;

  char line[2048];
  while (fgets(line, sizeof(line), fp) != NULL) {
    char *sep = strstr(line, " - ");
    if (sep == NULL) continue;

    *sep = '\0';
    const char *after_sep = sep + 3;

    char fs_type[64] = { 0 };
    char source[256] = { 0 };
    if (sscanf(after_sep, "%63s %255s", fs_type, source) < 2) continue;

    char *saveptr = NULL;
    const char *tok0 = strtok_r(line, " ", &saveptr);
    const char *tok1 = strtok_r(NULL, " ", &saveptr);
    const char *tok2 = strtok_r(NULL, " ", &saveptr);
    const char *tok3 = strtok_r(NULL, " ", &saveptr);
    const char *mount_point = strtok_r(NULL, " ", &saveptr);

    (void)tok0;
    (void)tok1;
    (void)tok2;
    (void)tok3;

    if (mount_point == NULL) continue;
    if (!should_umount_entry(mount_point, fs_type, source)) continue;

    if (count == cap) {
      size_t new_cap = cap == 0 ? 32 : cap * 2;
      char **tmp = realloc(targets, new_cap * sizeof(char *));
      if (tmp == NULL) break;
      targets = tmp;
      cap = new_cap;
    }

    char *dup = strdup(mount_point);
    if (dup != NULL) {
      targets[count++] = dup;
    }
  }

  fclose(fp);

  /* Unmount in reverse order (deepest mount points first) */
  for (size_t i = count; i > 0; i--) {
    const char *target = targets[i - 1];
    if (umount2(target, MNT_DETACH) == 0) {
      LOGD("Unmounted %s", target);
    }
    free(targets[i - 1]);
  }

  free(targets);
}

int save_mns_fd(pid_t pid, enum MountNamespaceState state) {
  int sv[2];
  if (socketpair(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0, sv) != 0) {
    PLOGE("socketpair save_mns_fd");
    return -1;
  }

  pid_t fork_pid = fork();
  if (fork_pid < 0) {
    PLOGE("fork save_mns_fd");
    close(sv[0]);
    close(sv[1]);
    return -1;
  }

  if (fork_pid == 0) {
    close(sv[0]);

    if (!switch_mount_namespace(pid)) {
      close(sv[1]);
      _exit(1);
    }

    if (state == Clean) {
      umount_root();
    }

    int mns_fd = open("/proc/self/ns/mnt", O_RDONLY | O_CLOEXEC);
    if (mns_fd < 0) {
      PLOGE("open /proc/self/ns/mnt");
      close(sv[1]);
      _exit(1);
    }

    ssize_t sent = write_fd(sv[1], mns_fd);
    close(mns_fd);
    close(sv[1]);
    _exit(sent >= 0 ? 0 : 1);
  }

  close(sv[1]);
  int ns_fd = read_fd(sv[0]);
  close(sv[0]);

  int status = 0;
  pid_t waited;
  do {
    waited = waitpid(fork_pid, &status, 0);
  } while (waited == -1 && errno == EINTR);

  if (waited == -1) {
    PLOGE("waitpid save_mns_fd");
    if (ns_fd >= 0) close(ns_fd);
    return -1;
  }

  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    if (ns_fd >= 0) close(ns_fd);
    return -1;
  }

  return ns_fd;
}

bool set_socket_create_context(const char *context) {
  if (context == NULL) return false;

  int fd = open("/proc/thread-self/attr/sockcreate", O_WRONLY | O_CLOEXEC);
  if (fd < 0) {
    char path[128];
    snprintf(path, sizeof(path), "/proc/self/task/%d/attr/sockcreate", gettid());
    fd = open(path, O_WRONLY | O_CLOEXEC);
  }

  if (fd < 0) {
    PLOGE("open sockcreate");
    return false;
  }

  size_t len = strlen(context);
  ssize_t written = write(fd, context, len);
  close(fd);
  return written == (ssize_t)len;
}

bool chcon_path(const char *path, const char *context) {
  if (path == NULL || context == NULL) return false;
  if (lsetxattr(path, "security.selinux", context, strlen(context) + 1, 0) != 0) {
    PLOGE("lsetxattr %s -> %s", path, context);
    return false;
  }
  return true;
}

static ssize_t read_loop(int fd, void *buf, size_t count) {
  size_t total = 0;
  uint8_t *ptr = (uint8_t *)buf;

  while (total < count) {
    ssize_t n = read(fd, ptr + total, count - total);
    if (n < 0) {
      if (errno == EINTR) continue;
      return -1;
    }
    if (n == 0) break;
    total += (size_t)n;
  }

  return (ssize_t)total;
}

static ssize_t write_loop(int fd, const void *buf, size_t count) {
  size_t total = 0;
  const uint8_t *ptr = (const uint8_t *)buf;

  while (total < count) {
    ssize_t n = write(fd, ptr + total, count - total);
    if (n < 0) {
      if (errno == EINTR) continue;
      return -1;
    }
    if (n == 0) break;
    total += (size_t)n;
  }

  return (ssize_t)total;
}

ssize_t write_fd(int fd, int sendfd) {
  _Alignas(struct cmsghdr) char cmsgbuf[CMSG_SPACE(sizeof(int))];
  memset(cmsgbuf, 0, sizeof(cmsgbuf));

  uint8_t dummy = 1;
  struct iovec iov = {
    .iov_base = &dummy,
    .iov_len = sizeof(dummy)
  };

  struct msghdr msg = {
    .msg_iov = &iov,
    .msg_iovlen = 1,
    .msg_control = cmsgbuf,
    .msg_controllen = sizeof(cmsgbuf)
  };

  struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
  cmsg->cmsg_len = CMSG_LEN(sizeof(int));
  cmsg->cmsg_level = SOL_SOCKET;
  cmsg->cmsg_type = SCM_RIGHTS;
  memcpy(CMSG_DATA(cmsg), &sendfd, sizeof(int));

  ssize_t ret;
  do {
    ret = sendmsg(fd, &msg, 0);
  } while (ret == -1 && errno == EINTR);

  if (ret == -1) {
    PLOGE("sendmsg");
    return -1;
  }

  return ret;
}

int read_fd(int fd) {
  _Alignas(struct cmsghdr) char cmsgbuf[CMSG_SPACE(sizeof(int))];
  memset(cmsgbuf, 0, sizeof(cmsgbuf));

  uint8_t dummy = 0;
  struct iovec iov = {
    .iov_base = &dummy,
    .iov_len = sizeof(dummy)
  };

  struct msghdr msg = {
    .msg_iov = &iov,
    .msg_iovlen = 1,
    .msg_control = cmsgbuf,
    .msg_controllen = sizeof(cmsgbuf)
  };

  ssize_t ret;
  do {
    ret = recvmsg(fd, &msg, MSG_WAITALL);
  } while (ret == -1 && errno == EINTR);

  if (ret <= 0) {
    if (ret == -1) PLOGE("recvmsg");
    return -1;
  }

  int received_fd = -1;
  for (struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg); cmsg != NULL; cmsg = CMSG_NXTHDR(&msg, cmsg)) {
    if (cmsg->cmsg_level != SOL_SOCKET ||
        cmsg->cmsg_type != SCM_RIGHTS ||
        cmsg->cmsg_len < CMSG_LEN(sizeof(int))) {
      continue;
    }

    int candidate = -1;
    memcpy(&candidate, CMSG_DATA(cmsg), sizeof(int));
    if (received_fd == -1) {
      received_fd = candidate;
    } else if (candidate >= 0) {
      close(candidate);
    }
  }

  return received_fd;
}

ssize_t read_uint8_t(int fd, uint8_t *val) {
  return read_loop(fd, val, sizeof(uint8_t));
}

ssize_t write_uint8_t(int fd, uint8_t val) {
  return write_loop(fd, &val, sizeof(uint8_t));
}

ssize_t read_uint32_t(int fd, uint32_t *val) {
  return read_loop(fd, val, sizeof(uint32_t));
}

ssize_t write_uint32_t(int fd, uint32_t val) {
  return write_loop(fd, &val, sizeof(uint32_t));
}

ssize_t read_size_t(int fd, size_t *val) {
  return read_loop(fd, val, sizeof(size_t));
}

ssize_t write_size_t(int fd, size_t val) {
  return write_loop(fd, &val, sizeof(size_t));
}

ssize_t write_string(int fd, const char *str) {
  size_t len = str != NULL ? strlen(str) : 0;
  if (write_size_t(fd, len) != (ssize_t)sizeof(size_t)) {
    return -1;
  }

  if (len == 0) return 0;

  ssize_t written = write_loop(fd, str, len);
  if (written != (ssize_t)len) {
    return -1;
  }

  return written;
}

ssize_t read_string(int fd, char *buf, size_t buf_size) {
  if (buf == NULL || buf_size == 0) return -1;

  size_t str_len = 0;
  if (read_size_t(fd, &str_len) != (ssize_t)sizeof(size_t)) {
    return -1;
  }

  if (str_len >= buf_size) {
    return -1;
  }

  if (str_len > 0) {
    ssize_t n = read_loop(fd, buf, str_len);
    if (n != (ssize_t)str_len) {
      return -1;
    }
  }

  buf[str_len] = '\0';
  return (ssize_t)str_len;
}

bool exec_command(char *out, size_t out_size, const char *path, const char *const argv[]) {
  if (out != NULL && out_size > 0) {
    out[0] = '\0';
  }

  int pipefd[2];
  if (pipe2(pipefd, O_CLOEXEC) != 0) {
    PLOGE("pipe2 exec_command");
    return false;
  }

  pid_t pid = fork();
  if (pid < 0) {
    PLOGE("fork exec_command");
    close(pipefd[0]);
    close(pipefd[1]);
    return false;
  }

  if (pid == 0) {
    close(pipefd[0]);
    if (dup2(pipefd[1], STDOUT_FILENO) < 0) {
      _exit(127);
    }
    close(pipefd[1]);

    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) {
      dup2(devnull, STDERR_FILENO);
      if (devnull > STDERR_FILENO) close(devnull);
    }

    execv(path, (char *const *)argv);
    _exit(127);
  }

  close(pipefd[1]);

  if (out != NULL && out_size > 1) {
    size_t total = 0;
    while (total < out_size - 1) {
      ssize_t n = read(pipefd[0], out + total, (out_size - 1) - total);
      if (n < 0) {
        if (errno == EINTR) continue;
        break;
      }
      if (n == 0) break;
      total += (size_t)n;
    }
    out[total] = '\0';
  }

  close(pipefd[0]);

  int status = 0;
  pid_t waited;
  do {
    waited = waitpid(pid, &status, 0);
  } while (waited == -1 && errno == EINTR);

  if (waited == -1) {
    PLOGE("waitpid exec_command");
    return false;
  }

  return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}
