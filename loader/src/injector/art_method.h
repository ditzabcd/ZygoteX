#ifndef ART_METHOD_H
#define ART_METHOD_H

#include <jni.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct art_method_offsets {
  size_t method_size;
  size_t entry_point_from_jni_offset;
  bool resolved;
};

static inline bool resolve_art_method_offsets(JNIEnv *env, jclass clazz,
                                              jmethodID m1, void *fn1,
                                              jmethodID m2, void *fn2,
                                              struct art_method_offsets *out) {
  (void)env;
  (void)clazz;
  if (m1 == NULL || m2 == NULL || fn1 == NULL || fn2 == NULL || out == NULL) {
    return false;
  }

  uintptr_t a1 = (uintptr_t)m1;
  uintptr_t a2 = (uintptr_t)m2;
  out->method_size = (a2 > a1) ? (a2 - a1) : (a1 - a2);

  if (out->method_size == 0 || out->method_size > 256) {
    out->method_size = sizeof(void *) * 6;
  }

  uintptr_t *p1 = (uintptr_t *)a1;
  uintptr_t *p2 = (uintptr_t *)a2;
  size_t max_words = out->method_size / sizeof(uintptr_t);

  for (size_t i = 0; i < max_words; i++) {
    if (p1[i] == (uintptr_t)fn1 && p2[i] == (uintptr_t)fn2) {
      out->entry_point_from_jni_offset = i * sizeof(uintptr_t);
      out->resolved = true;
      return true;
    }
  }

  return false;
}

static inline void *art_method_get_jni_fn(jmethodID method, const struct art_method_offsets *offsets) {
  if (method == NULL || offsets == NULL || !offsets->resolved) return NULL;
  return *(void **)((uintptr_t)method + offsets->entry_point_from_jni_offset);
}

static inline void art_method_set_jni_fn(jmethodID method, const struct art_method_offsets *offsets, void *fn) {
  if (method == NULL || offsets == NULL || !offsets->resolved) return;
  *(void **)((uintptr_t)method + offsets->entry_point_from_jni_offset) = fn;
}

#endif /* ART_METHOD_H */
