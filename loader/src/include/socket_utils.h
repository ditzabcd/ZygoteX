#ifndef SOCKET_UTILS_H
#define SOCKET_UTILS_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

int read_fd(int fd);
ssize_t write_fd(int fd, int sendfd);

ssize_t read_uint8_t(int fd, uint8_t *val);
ssize_t write_uint8_t(int fd, uint8_t val);

ssize_t read_uint32_t(int fd, uint32_t *val);
ssize_t write_uint32_t(int fd, uint32_t val);

ssize_t read_size_t(int fd, size_t *val);
ssize_t write_size_t(int fd, size_t val);

ssize_t read_string(int fd, char *buf, size_t buf_size);
char *read_string_alloc(int fd);
ssize_t write_string(int fd, const char *str);

#endif /* SOCKET_UTILS_H */
