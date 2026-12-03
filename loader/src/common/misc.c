#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/mman.h>
#include <sys/sysmacros.h>
#include <sys/utsname.h>
#include <unistd.h>

#include "logging.h"
#include "misc.h"

struct kernel_version parse_kversion(void) {
  struct kernel_version kv = { 0, 0, 0 };
  struct utsname uts;

  if (uname(&uts) != 0) {
    PLOGE("uname");
    return kv;
  }

  if (sscanf(uts.release, "%d.%d.%d", &kv.major, &kv.minor, &kv.patch) < 2) {
    LOGW("Failed to parse kernel release: %s", uts.release);
  }

  return kv;
}

int parse_int(const char *str) {
  if (str == NULL || *str == '\0') return -1;

  char *endptr = NULL;
  errno = 0;
  long val = strtol(str, &endptr, 10);
  if (errno != 0 || endptr == str || *endptr != '\0' || val < 0 || val > INT_MAX) {
    return -1;
  }

  return (int)val;
}

void free_maps(struct maps_info *maps) {
  if (maps == NULL) return;

  for (size_t i = 0; i < maps->length; i++) {
    free(maps->maps[i].path);
  }

  free(maps->maps);
  maps->maps = NULL;
  maps->length = 0;
}

bool parse_maps(const char *pid, struct maps_info *maps) {
  if (pid == NULL || maps == NULL) return false;

  maps->maps = NULL;
  maps->length = 0;

  char maps_path[PATH_MAX];
  snprintf(maps_path, sizeof(maps_path), "/proc/%s/maps", pid);

  FILE *fp = fopen(maps_path, "r");
  if (fp == NULL) {
    PLOGE("fopen %s", maps_path);
    return false;
  }

  char *line = NULL;
  size_t line_cap = 0;
  ssize_t line_len = 0;
  size_t capacity = 0;

  while ((line_len = getline(&line, &line_cap, fp)) != -1) {
    while (line_len > 0 && (line[line_len - 1] == '\n' || line[line_len - 1] == '\r')) {
      line[--line_len] = '\0';
    }

    uintptr_t start = 0;
    uintptr_t end = 0;
    unsigned long long offset = 0;
    unsigned int maj = 0;
    unsigned int min = 0;
    unsigned long long inode = 0;
    char perms_str[8] = { 0 };
    int path_offset = 0;

    int parsed = sscanf(
      line,
      "%zx-%zx %7s %llx %x:%x %llu %n",
      &start, &end, perms_str, &offset, &maj, &min, &inode, &path_offset
    );

    if (parsed < 7) continue;

    if (maps->length == capacity) {
      size_t new_cap = capacity == 0 ? 64 : capacity * 2;
      struct map_entry *tmp = realloc(maps->maps, new_cap * sizeof(struct map_entry));
      if (tmp == NULL) {
        PLOGE("realloc maps");
        free(line);
        fclose(fp);
        free_maps(maps);
        return false;
      }
      maps->maps = tmp;
      capacity = new_cap;
    }

    int perms = PROT_NONE;
    if (perms_str[0] == 'r') perms |= PROT_READ;
    if (perms_str[1] == 'w') perms |= PROT_WRITE;
    if (perms_str[2] == 'x') perms |= PROT_EXEC;

    bool is_private = (perms_str[3] == 'p');

    const char *raw_path = (path_offset > 0 && path_offset <= line_len) ? (line + path_offset) : "";
    while (*raw_path == ' ' || *raw_path == '\t') raw_path++;

    char *path_copy = strdup(raw_path);
    if (path_copy == NULL) {
      PLOGE("strdup map path");
      free(line);
      fclose(fp);
      free_maps(maps);
      return false;
    }

    struct map_entry *entry = &maps->maps[maps->length++];
    entry->start = start;
    entry->end = end;
    entry->offset = (off_t)offset;
    entry->dev = makedev(maj, min);
    entry->inode = (ino_t)inode;
    entry->perms = perms;
    entry->is_private = is_private;
    entry->path = path_copy;
  }

  free(line);
  fclose(fp);
  return true;
}

ssize_t read_loop(int fd, void *buf, size_t count) {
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

ssize_t read_loop_offset(int fd, void *buf, size_t count, off_t offset) {
  size_t total = 0;
  uint8_t *ptr = (uint8_t *)buf;

  while (total < count) {
    ssize_t n = pread(fd, ptr + total, count - total, offset + (off_t)total);
    if (n < 0) {
      if (errno == EINTR) continue;
      return -1;
    }
    if (n == 0) break;
    total += (size_t)n;
  }

  return (ssize_t)total;
}

ssize_t write_loop(int fd, const void *buf, size_t count) {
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
