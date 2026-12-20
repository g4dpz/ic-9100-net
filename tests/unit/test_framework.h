#ifndef IC9100_TEST_FRAMEWORK_H
#define IC9100_TEST_FRAMEWORK_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_tests_run = 0;
static int g_tests_failed = 0;

#define TEST_ASSERT(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "  FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        g_tests_failed++; \
        return; \
    } \
} while (0)

#define TEST_ASSERT_EQ(a, b) do { \
    long long _va = (long long)(a); \
    long long _vb = (long long)(b); \
    if (_va != _vb) { \
        fprintf(stderr, "  FAIL: %s:%d: %s (%lld) != %s (%lld)\n", \
                __FILE__, __LINE__, #a, _va, #b, _vb); \
        g_tests_failed++; \
        return; \
    } \
} while (0)

#define TEST_ASSERT_MEM_EQ(a, b, len) do { \
    if (memcmp((a), (b), (len)) != 0) { \
        fprintf(stderr, "  FAIL: %s:%d: memory mismatch (%zu bytes)\n", \
                __FILE__, __LINE__, (size_t)(len)); \
        g_tests_failed++; \
        return; \
    } \
} while (0)

#define RUN_TEST(fn) do { \
    int _before = g_tests_failed; \
    g_tests_run++; \
    fn(); \
    if (g_tests_failed == _before) { \
        printf("  PASS: %s\n", #fn); \
    } \
} while (0)

#define TEST_SUMMARY() do { \
    printf("Executed %d tests, %d failed.\n", g_tests_run, g_tests_failed); \
    return g_tests_failed == 0 ? 0 : 1; \
} while (0)

#endif /* IC9100_TEST_FRAMEWORK_H */
