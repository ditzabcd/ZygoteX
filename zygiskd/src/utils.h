#ifndef UTILS_H
#define UTILS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include "constants.h"

void get_property(const char *name, char *value);

bool switch_mount_namespace(pid_t pid);

int save_mns_fd(pid_t pid, enum MountNamespaceState state);

void umount_root(void);

bool set_socket_create_context(const char *context);

bool chcon_path(const char *path, const char *context);

int read_fd(int fd);
ssize_t write_fd(int fd, int sendfd);

ssize_t read_uint8_t(int fd, uint8_t *val);
ssize_t write_uint8_t(int fd, uint8_t val);

ssize_t read_uint32_t(int fd, uint32_t *val);
ssize_t write_uint32_t(int fd, uint32_t val);

ssize_t read_size_t(int fd, size_t *val);
ssize_t write_size_t(int fd, size_t val);

ssize_t read_string(int fd, char *buf, size_t buf_size);
ssize_t write_string(int fd, const char *str);

bool exec_command(char *out, size_t out_size, const char *path, const char *const argv[]);

#endif /* UTILS_H */
