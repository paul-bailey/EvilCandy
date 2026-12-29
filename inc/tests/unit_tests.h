#ifndef EVC_INC_TESTS_UNIT_TESTS_H
#define EVC_INC_TESTS_UNIT_TESTS_H

#include <evilcandy/assemble.h>
#include <evilcandy/debug.h>
#include <evilcandy/global.h>
#include <evilcandy/vm.h>
#include <evilcandy/err.h>
#include <evilcandy/var.h>
#include <internal/init.h>
#include <internal/path.h>
#include <internal/locations.h>
#include <tests/tap.h>

#include <assert.h>
#include <sys/wait.h>
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
#include <string.h>
#include <errno.h>
#include <limits.h>

/* snippets.c */
extern enum result_t test_snippets(void);

/* dict.c */
extern void test_dict(struct tap_t *tap);

/* locations.c */
extern void test_locations(struct tap_t *tap);
extern void test_unpack(struct tap_t *tap);

#define RETURN_IF_ERROR(tap_, cond_) \
        do { if (tap_test(tap_, cond_) == RES_ERROR) return; } while (0)

#endif /* EVC_INC_TESTS_UNIT_TESTS_H */
