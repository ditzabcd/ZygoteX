#ifndef MISC_H
#define MISC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __LP64__
  #define LP_SELECT(a, b) b
#else
  #define LP_SELECT(a, b) a
#endif

#define APP_ID(uid) ((uid) % 100000)
#define IS_ISOLATED_SERVICE(uid) (APP_ID(uid) >= 90000)

struct kernel_version {
  int major;
  int minor;
  int patch;
};

struct map_entry {
  uintptr_t start;
  uintptr_t end;
  off_t offset;
  dev_t dev;
  ino_t inode;
  int perms;
  bool is_private;
  char *path;
};

struct maps_info {
  struct map_entry *maps;
  size_t length;
};

struct kernel_version parse_kversion(void);

int parse_int(const char *str);

bool parse_maps(const char *pid, struct maps_info *maps);

void free_maps(struct maps_info *maps);

ssize_t read_loop(int fd, void *buf, size_t count);

ssize_t read_loop_offset(int fd, void *buf, size_t count, off_t offset);

ssize_t write_loop(int fd, const void *buf, size_t count);

#endif /* MISC_H */
