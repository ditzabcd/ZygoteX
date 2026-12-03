#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/ptrace.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <unistd.h>

#include "daemon.h"
#include "logging.h"
#include "misc.h"
#include "monitor.h"
#include "ptracer.h"

#define MONITOR_SOCKET_PATH TMP_PATH "/init_monitor"
#define ZYGISKD_BIN_PATH "/data/adb/modules/zygotex/bin/zygiskd" LP_SELECT("32", "64")
#define TARGET_ZYGOTE_NAME LP_SELECT("zygote", "zygote64")

struct monitor_msg_header {
  uint8_t cmd;
  uint32_t len;
  char data[0];
} __attribute__((packed));

enum monitor_cmd {
  CMD_ZYGOTE_INJECTED = 0
};

static pid_t daemon_pid = -1;
static pid_t traced_zygote_pid = -1;
static bool zygote_injected = false;

static void set_sockcreate_context(const char *context) {
  int fd = open("/proc/thread-self/attr/sockcreate", O_WRONLY | O_CLOEXEC);
  if (fd < 0) {
    char tid_path[128];
    snprintf(tid_path, sizeof(tid_path), "/proc/self/task/%d/attr/sockcreate", gettid());
    fd = open(tid_path, O_WRONLY | O_CLOEXEC);
  }
  if (fd >= 0) {
    ssize_t ignored = write(fd, context, strlen(context));
    (void)ignored;
    close(fd);
  }
}

static int create_monitor_socket(void) {
  unlink(MONITOR_SOCKET_PATH);
  set_sockcreate_context("u:r:zygote:s0");

  int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (fd == -1) {
    PLOGE("socket monitor");
    set_sockcreate_context("u:r:init:s0");
    return -1;
  }

  struct sockaddr_un addr = {
    .sun_family = AF_UNIX
  };
  strncpy(addr.sun_path, MONITOR_SOCKET_PATH, sizeof(addr.sun_path) - 1);

  if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) == -1) {
    PLOGE("bind %s", MONITOR_SOCKET_PATH);
    close(fd);
    set_sockcreate_context("u:r:init:s0");
    return -1;
  }

  chmod(MONITOR_SOCKET_PATH, 0666);
  lsetxattr(MONITOR_SOCKET_PATH, "security.selinux", "u:object_r:zygotex_file:s0",
            sizeof("u:object_r:zygotex_file:s0"), 0);

  set_sockcreate_context("u:r:init:s0");
  return fd;
}

static pid_t spawn_zygiskd(void) {
  pid_t pid = fork();
  if (pid < 0) {
    PLOGE("fork zygiskd");
    return -1;
  }

  if (pid == 0) {
    char *argv[] = {
      (char *)"zygiskd" LP_SELECT("32", "64"),
      NULL
    };
    execv(ZYGISKD_BIN_PATH, argv);
    PLOGE("execv %s", ZYGISKD_BIN_PATH);
    _exit(1);
  }

  LOGI("Started zygiskd" LP_SELECT("32", "64") " with pid %d", pid);
  return pid;
}

static bool is_target_zygote(pid_t pid) {
  char cmdline_path[64];
  snprintf(cmdline_path, sizeof(cmdline_path), "/proc/%d/cmdline", pid);

  int fd = open(cmdline_path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;

  char cmdline[128] = { 0 };
  ssize_t n = read(fd, cmdline, sizeof(cmdline) - 1);
  close(fd);

  if (n <= 0) return false;
  return strcmp(cmdline, TARGET_ZYGOTE_NAME) == 0;
}

static void handle_sigchld(void) {
  int status = 0;
  pid_t pid;

  while ((pid = waitpid(-1, &status, WNOHANG | __WALL)) > 0) {
    if (pid == daemon_pid) {
      LOGE("zygiskd" LP_SELECT("32", "64") " exited (status=0x%x), restarting...", status);
      daemon_pid = spawn_zygiskd();
      continue;
    }

    if (WIFSTOPPED(status)) {
      int sig = WSTOPSIG(status);
      unsigned int event = (unsigned int)status >> 16;

      if (pid == 1 && event == PTRACE_EVENT_FORK) {
        unsigned long child_pid = 0;
        if (ptrace(PTRACE_GETEVENTMSG, 1, NULL, &child_pid) != -1 && child_pid > 0) {
          pid_t new_child = (pid_t)child_pid;
          if (is_target_zygote(new_child) && new_child != traced_zygote_pid) {
            LOGI("Detected new %s process: %d", TARGET_ZYGOTE_NAME, new_child);
            traced_zygote_pid = new_child;
            zygote_injected = false;
            zygotexd_zygote_restart();
            trace_zygote(new_child);
          }
        }
        ptrace(PTRACE_CONT, 1, NULL, NULL);
      } else if (pid == 1) {
        int forward_sig = (sig == SIGTRAP) ? 0 : sig;
        ptrace(PTRACE_CONT, 1, NULL, (void *)(intptr_t)forward_sig);
      } else {
        int forward_sig = (sig == SIGSTOP || sig == SIGTRAP) ? 0 : sig;
        ptrace(PTRACE_DETACH, pid, NULL, (void *)(intptr_t)forward_sig);
      }
    }
  }
}

static void handle_monitor_socket(int sock_fd) {
  uint8_t buf[512];
  ssize_t n = recv(sock_fd, buf, sizeof(buf), 0);
  if (n < (ssize_t)sizeof(struct monitor_msg_header)) return;

  const struct monitor_msg_header *hdr = (const struct monitor_msg_header *)buf;
  if (hdr->cmd == CMD_ZYGOTE_INJECTED) {
    zygote_injected = true;
    LOGI("Zygote injection confirmed via monitor socket (pid=%d)", traced_zygote_pid);
  }
}

void init_monitor(void) {
  LOGI("Starting ZygoteX monitor (" LP_SELECT("32-bit", "64-bit") ")");

  int sock_fd = create_monitor_socket();
  if (sock_fd < 0) {
    LOGE("Failed to initialize monitor socket");
    return;
  }

  daemon_pid = spawn_zygiskd();
  if (daemon_pid < 0) {
    close(sock_fd);
    return;
  }

  sigset_t mask;
  sigemptyset(&mask);
  sigaddset(&mask, SIGCHLD);
  sigaddset(&mask, SIGTERM);
  sigaddset(&mask, SIGINT);

  if (sigprocmask(SIG_BLOCK, &mask, NULL) == -1) {
    PLOGE("sigprocmask");
    close(sock_fd);
    return;
  }

  int sig_fd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
  if (sig_fd < 0) {
    PLOGE("signalfd");
    close(sock_fd);
    return;
  }

  if (ptrace(PTRACE_SEIZE, 1, NULL, (void *)PTRACE_O_TRACEFORK) == -1) {
    PLOGE("PTRACE_SEIZE(init)");
  }

  int epoll_fd = epoll_create1(EPOLL_CLOEXEC);
  if (epoll_fd < 0) {
    PLOGE("epoll_create1");
    close(sig_fd);
    close(sock_fd);
    return;
  }

  struct epoll_event ev_sock = { .events = EPOLLIN, .data.fd = sock_fd };
  struct epoll_event ev_sig = { .events = EPOLLIN, .data.fd = sig_fd };
  epoll_ctl(epoll_fd, EPOLL_CTL_ADD, sock_fd, &ev_sock);
  epoll_ctl(epoll_fd, EPOLL_CTL_ADD, sig_fd, &ev_sig);

  struct epoll_event events[8];
  bool running = true;

  while (running) {
    int nfds = epoll_wait(epoll_fd, events, 8, -1);
    if (nfds < 0) {
      if (errno == EINTR) continue;
      PLOGE("epoll_wait");
      break;
    }

    for (int i = 0; i < nfds; i++) {
      int fd = events[i].data.fd;
      if (fd == sock_fd) {
        handle_monitor_socket(sock_fd);
      } else if (fd == sig_fd) {
        struct signalfd_siginfo fdsi;
        while (read(sig_fd, &fdsi, sizeof(fdsi)) == sizeof(fdsi)) {
          if (fdsi.ssi_signo == SIGCHLD) {
            handle_sigchld();
          } else if (fdsi.ssi_signo == SIGTERM || fdsi.ssi_signo == SIGINT) {
            running = false;
          }
        }
      }
    }
  }

  ptrace(PTRACE_DETACH, 1, NULL, NULL);
  close(epoll_fd);
  close(sig_fd);
  close(sock_fd);
}
