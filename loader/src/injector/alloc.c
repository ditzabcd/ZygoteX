#include <malloc.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

extern void __real_free(void *ptr);
extern void *__real_realloc(void *ptr, size_t new_size);

void __wrap_free(void *ptr) {
  if (ptr == NULL) return;

  size_t usable = malloc_usable_size(ptr);
  if (usable > 0) {
    memset(ptr, 0, usable);
  }

  __real_free(ptr);
}

void *__wrap_realloc(void *ptr, size_t new_size) {
  if (ptr == NULL) {
    return __real_realloc(NULL, new_size);
  }

  size_t usable = malloc_usable_size(ptr);

  if (new_size == 0) {
    if (usable > 0) memset(ptr, 0, usable);
    return __real_realloc(ptr, 0);
  }

  if (new_size < usable) {
    memset((uint8_t *)ptr + new_size, 0, usable - new_size);
    return ptr;
  }

  void *new_ptr = __real_realloc(ptr, new_size);
  return new_ptr;
}
