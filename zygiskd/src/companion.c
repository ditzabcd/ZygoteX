#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "companion.h"
#include "constants.h"
#include "utils.h"

typedef void (*zygisk_companion_entry_t)(int);

struct companion_task {
  zygisk_companion_entry_t entry;
  int client_fd;
};

static void *entry_thread(void *arg) {
  struct companion_task *task = (struct companion_task *)arg;
  zygisk_companion_entry_t entry = task->entry;
  int client_fd = task->client_fd;
  free(task);

  struct stat st0;
  bool has_st0 = (fstat(client_fd, &st0) == 0);

  entry(client_fd);

  if (has_st0) {
    struct stat st1;
    if (fstat(client_fd, &st1) == 0 &&
        st0.st_dev == st1.st_dev &&
        st0.st_ino == st1.st_ino) {
      LOGD("Client fd %d was not closed by companion entry, closing", client_fd);
      close(client_fd);
    }
  } else {
    close(client_fd);
  }

  return NULL;
}

void zygotex_companion_start(int daemon_fd) {
  int library_fd = read_fd(daemon_fd);
  if (library_fd < 0) {
    LOGE("Companion failed to receive module library fd");
    close(daemon_fd);
    return;
  }

  char fd_path[64];
  snprintf(fd_path, sizeof(fd_path), "/proc/self/fd/%d", library_fd);

  void *handle = dlopen(fd_path, RTLD_NOW);
  close(library_fd);

  if (handle == NULL) {
    LOGE("Companion dlopen failed: %s", dlerror());
    write_uint8_t(daemon_fd, 0);
    close(daemon_fd);
    return;
  }

  void *sym = dlsym(handle, "zygisk_companion_entry");
  if (sym == NULL) {
    LOGD("Module has no zygisk_companion_entry symbol");
    write_uint8_t(daemon_fd, 0);
    dlclose(handle);
    close(daemon_fd);
    return;
  }

  zygisk_companion_entry_t entry = NULL;
  *(void **)(&entry) = sym;

  if (write_uint8_t(daemon_fd, 1) != (ssize_t)sizeof(uint8_t)) {
    LOGE("Companion failed to acknowledge readiness");
    dlclose(handle);
    close(daemon_fd);
    return;
  }

  while (true) {
    int client_fd = read_fd(daemon_fd);
    if (client_fd < 0) {
      break;
    }

    struct companion_task *task = malloc(sizeof(*task));
    if (task == NULL) {
      PLOGE("malloc companion_task");
      close(client_fd);
      continue;
    }

    task->entry = entry;
    task->client_fd = client_fd;

    pthread_t tid;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);

    if (pthread_create(&tid, &attr, entry_thread, task) != 0) {
      PLOGE("pthread_create companion");
      free(task);
      close(client_fd);
    }

    pthread_attr_destroy(&attr);
  }

  dlclose(handle);
  close(daemon_fd);
}
