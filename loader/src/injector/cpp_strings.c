#include <stdbool.h>
#include <stdint.h>
#include "cpp_strings.h"
/* libc++ std::basic_string<char> ABI layout (little-endian Android) */
struct libcxx_string_long {
  size_t cap;
  size_t size;
  const char *data;
};

struct libcxx_string_short {
  unsigned char size;
  char data[sizeof(struct libcxx_string_long) - 1];
};

union libcxx_string_rep {
  struct libcxx_string_long l;
  struct libcxx_string_short s;
};

static inline bool is_long_rep(const union libcxx_string_rep *rep) {
  return (rep->s.size & 1U) != 0;
}

const char *cpp_string_cstr(const void *cpp_string_obj) {
  if (cpp_string_obj == NULL) return NULL;

  const union libcxx_string_rep *rep = (const union libcxx_string_rep *)cpp_string_obj;
  if (is_long_rep(rep)) {
    return rep->l.data;
  }
  return rep->s.data;
}

size_t cpp_string_size(const void *cpp_string_obj) {
  if (cpp_string_obj == NULL) return 0;

  const union libcxx_string_rep *rep = (const union libcxx_string_rep *)cpp_string_obj;
  if (is_long_rep(rep)) {
    return rep->l.size;
  }
  return (size_t)(rep->s.size >> 1);
}
