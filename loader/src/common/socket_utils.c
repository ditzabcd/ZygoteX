#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "logging.h"
#include "misc.h"
#include "socket_utils.h"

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

  if (received_fd == -1) {
    LOGE("Failed to receive fd: No valid SCM_RIGHTS ancillary data");
    return -1;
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
    LOGE("Failed to write string length");
    return -1;
  }

  if (len == 0) return 0;

  ssize_t written = write_loop(fd, str, len);
  if (written != (ssize_t)len) {
    LOGE("Failed to write string body (%zd != %zu)", written, len);
    return -1;
  }

  return written;
}

ssize_t read_string(int fd, char *buf, size_t buf_size) {
  if (buf == NULL || buf_size == 0) return -1;

  size_t len = 0;
  if (read_size_t(fd, &len) != (ssize_t)sizeof(size_t)) {
    LOGE("Failed to read string length");
    return -1;
  }

  if (len >= buf_size) {
    LOGE("String exceeds buffer capacity (%zu >= %zu)", len, buf_size);
    return -1;
  }

  if (len > 0) {
    ssize_t n = read_loop(fd, buf, len);
    if (n != (ssize_t)len) {
      LOGE("Failed to read string body (%zd != %zu)", n, len);
      return -1;
    }
  }

  buf[len] = '\0';
  return (ssize_t)len;
}

char *read_string_alloc(int fd) {
  size_t len = 0;
  if (read_size_t(fd, &len) != (ssize_t)sizeof(size_t)) {
    LOGE("Failed to read allocated string length");
    return NULL;
  }

  if (len > 1024 * 1024) {
    LOGE("Refusing oversized string allocation: %zu bytes", len);
    return NULL;
  }

  char *buf = malloc(len + 1);
  if (buf == NULL) {
    PLOGE("malloc string");
    return NULL;
  }

  if (len > 0) {
    ssize_t n = read_loop(fd, buf, len);
    if (n != (ssize_t)len) {
      LOGE("Failed to read allocated string body (%zd != %zu)", n, len);
      free(buf);
      return NULL;
    }
  }

  buf[len] = '\0';
  return buf;
}
