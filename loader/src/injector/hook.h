#ifndef HOOK_H
#define HOOK_H

#include <jni.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "module.h"

void zx_install_hooks(void);

void zx_pre_app_specialize(JNIEnv *env, jclass clazz, struct app_specialize_args_v5 *args);

void zx_post_app_specialize(JNIEnv *env, jclass clazz, const struct app_specialize_args_v5 *args);

void zx_pre_server_specialize(JNIEnv *env, jclass clazz, struct server_specialize_args_v1 *args);

void zx_post_server_specialize(JNIEnv *env, jclass clazz, const struct server_specialize_args_v1 *args);

void zx_cleanup(void);

#endif /* HOOK_H */
