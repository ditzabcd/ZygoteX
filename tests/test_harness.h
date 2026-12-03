#ifndef ZYGOTEX_TEST_HARNESS_H
#define ZYGOTEX_TEST_HARNESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int total;
    int passed;
    int failed;
    bool current_failed;
} zx_test_ctx_t;

#define ZX_TEST_INIT(ctx) \
    zx_test_ctx_t ctx = { .total = 0, .passed = 0, .failed = 0, .current_failed = false }

#define ZX_ASSERT_TRUE(ctx, cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "  [FAIL] %s:%d: expected true: %s\n", __FILE__, __LINE__, #cond); \
        (ctx)->current_failed = true; \
        return; \
    } \
} while (0)

#define ZX_ASSERT_FALSE(ctx, cond) do { \
    if (cond) { \
        fprintf(stderr, "  [FAIL] %s:%d: expected false: %s\n", __FILE__, __LINE__, #cond); \
        (ctx)->current_failed = true; \
        return; \
    } \
} while (0)

#define ZX_ASSERT_EQ_INT(ctx, actual, expected) do { \
    long long _a = (long long)(actual); \
    long long _e = (long long)(expected); \
    if (_a != _e) { \
        fprintf(stderr, "  [FAIL] %s:%d: %s == %lld, expected %lld\n", \
                __FILE__, __LINE__, #actual, _a, _e); \
        (ctx)->current_failed = true; \
        return; \
    } \
} while (0)

#define ZX_ASSERT_EQ_SIZE(ctx, actual, expected) do { \
    size_t _a = (size_t)(actual); \
    size_t _e = (size_t)(expected); \
    if (_a != _e) { \
        fprintf(stderr, "  [FAIL] %s:%d: %s == %zu, expected %zu\n", \
                __FILE__, __LINE__, #actual, _a, _e); \
        (ctx)->current_failed = true; \
        return; \
    } \
} while (0)

#define ZX_ASSERT_EQ_STR(ctx, actual, expected) do { \
    const char *_a = (actual); \
    const char *_e = (expected); \
    if (_a == NULL || _e == NULL || strcmp(_a, _e) != 0) { \
        fprintf(stderr, "  [FAIL] %s:%d: \"%s\" != \"%s\"\n", \
                __FILE__, __LINE__, _a ? _a : "(null)", _e ? _e : "(null)"); \
        (ctx)->current_failed = true; \
        return; \
    } \
} while (0)

#define ZX_ASSERT_NOT_NULL(ctx, ptr) do { \
    if ((ptr) == NULL) { \
        fprintf(stderr, "  [FAIL] %s:%d: expected non-null: %s\n", __FILE__, __LINE__, #ptr); \
        (ctx)->current_failed = true; \
        return; \
    } \
} while (0)

#define ZX_ASSERT_NULL(ctx, ptr) do { \
    if ((ptr) != NULL) { \
        fprintf(stderr, "  [FAIL] %s:%d: expected null: %s\n", __FILE__, __LINE__, #ptr); \
        (ctx)->current_failed = true; \
        return; \
    } \
} while (0)

#define ZX_RUN_TEST(ctx, fn) do { \
    (ctx).total++; \
    (ctx).current_failed = false; \
    fn(&(ctx)); \
    if ((ctx).current_failed) { \
        (ctx).failed++; \
        fprintf(stderr, "[FAIL] %s\n", #fn); \
    } else { \
        (ctx).passed++; \
        printf("[PASS] %s\n", #fn); \
    } \
} while (0)

#define ZX_TEST_SUMMARY(ctx) do { \
    printf("\n=== Test Summary: %d/%d passed, %d failed ===\n", \
           (ctx).passed, (ctx).total, (ctx).failed); \
    return ((ctx).failed == 0) ? 0 : 1; \
} while (0)

#endif /* ZYGOTEX_TEST_HARNESS_H */
