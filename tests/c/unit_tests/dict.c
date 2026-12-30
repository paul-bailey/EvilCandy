#include <tests/unit_tests.h>
#include <evilcandy/hash.h>
#include <evilcandy/iterator.h>
#include <evilcandy/types/dict.h>
#include <evilcandy/types/number_types.h>
#include <evilcandy/types/string.h>

/* Unlike RETURN_IF_ERROR, preserve the cleanup path on a failed assertion. */
#define DICT_CHECK(cond_) \
        do { if (tap_test(tap, cond_) == RES_ERROR) goto out; } while (0)

/* Lookup and iteration both return owned references. */
static bool
lookup_is(Object *dict, Object *key, Object *expected)
{
        Object *value = dict_getitem(dict, key);
        bool ok = value == expected && !err_occurred();
        if (value && value != ErrorVar)
                VAR_DECR_REF(value);
        return ok;
}

/* Use the iterator, not dict_keys(), which enumerates bucket order. */
static bool
order_is(Object *dict, Object **keys, size_t count)
{
        Object *it = iterator_get(dict);
        Object *key;
        size_t i = 0;
        bool ok = true;

        if (!it || it == ErrorVar)
                return false;
        while ((key = iterator_next(it)) != NULL) {
                if (key == ErrorVar) {
                        ok = false;
                        break;
                }
                if (i >= count || key != keys[i])
                        ok = false;
                VAR_DECR_REF(key);
                i++;
                /* Bound traversal even if a broken iterator never finishes. */
                if (i > count) {
                        ok = false;
                        break;
                }
        }
        VAR_DECR_REF(it);
        return ok && i == count && !err_occurred();
}

static void
test_dict_collisions(struct tap_t *tap)
{
        enum { NKEYS = 6 };
        Object *dict = dictvar_new();
        Object *keys[NKEYS] = { NULL };
        Object *expected[NKEYS];
        size_t i, n = 0;
        long long candidate;
        bool ok;

        /* All keys start in bucket zero at the initial capacity of 16.
         * Select by actual hash so this also works with narrow hash_t. */
        for (candidate = 1; n < NKEYS && candidate < 100000; candidate++) {
                Object *key = intvar_new(candidate);
                hash_t hash = var_hash(key);
                if (hash != HASH_ERROR && (hash & 15) == 0)
                        keys[n++] = key;
                else
                        VAR_DECR_REF(key);
        }
        DICT_CHECK(n == NKEYS);
        for (i = 0; i < NKEYS; i++)
                DICT_CHECK(dict_setitem(dict, keys[i], keys[i]) == RES_OK);
        DICT_CHECK(order_is(dict, keys, NKEYS));

        /* Remove the head and middle of a probe chain. */
        DICT_CHECK(dict_setitem(dict, keys[0], NULL) == RES_OK);
        DICT_CHECK(dict_setitem(dict, keys[2], NULL) == RES_OK);
        DICT_CHECK(seqvar_size(dict) == NKEYS - 2);
        ok = true;
        for (i = 0; i < NKEYS; i++)
                ok &= lookup_is(dict, keys[i], i == 0 || i == 2 ? NULL : keys[i]);
        DICT_CHECK(ok);
        expected[0] = keys[1];
        expected[1] = keys[3];
        expected[2] = keys[4];
        expected[3] = keys[5];
        DICT_CHECK(order_is(dict, expected, NKEYS - 2));
        DICT_CHECK(dict_setitem_exclusive(dict, keys[3], keys[4]) == RES_ERROR_NORAISE);
        DICT_CHECK(dict_setitem_replace(dict, keys[0], keys[4]) == RES_ERROR_NORAISE);
        DICT_CHECK(!err_occurred());
        DICT_CHECK(seqvar_size(dict) == NKEYS - 2);
        DICT_CHECK(lookup_is(dict, keys[3], keys[3]));
        DICT_CHECK(lookup_is(dict, keys[0], NULL));
        DICT_CHECK(order_is(dict, expected, NKEYS - 2));
        DICT_CHECK(dict_setitem(dict, keys[0], NULL) == RES_ERROR_NORAISE);
        DICT_CHECK(!err_occurred());

        DICT_CHECK(dict_setitem(dict, keys[2], keys[2]) == RES_OK);
        DICT_CHECK(dict_setitem(dict, keys[0], keys[0]) == RES_OK);
        expected[4] = keys[2];
        expected[5] = keys[0];
        DICT_CHECK(seqvar_size(dict) == NKEYS);
        DICT_CHECK(order_is(dict, expected, NKEYS));
        for (i = 0; i < NKEYS; i++)
                DICT_CHECK(lookup_is(dict, keys[i], keys[i]));

out:
        VAR_DECR_REF(dict);
        for (i = 0; i < n; i++)
                VAR_DECR_REF(keys[i]);
        err_clear();
}

/* Check all live entries, all deleted entries, and the exact iteration order. */
static bool
prefix_is(Object *dict, Object **keys, size_t live, size_t total)
{
        size_t i;
        if (seqvar_size(dict) != live || !order_is(dict, keys, live))
                return false;
        for (i = 0; i < total; i++) {
                if (!lookup_is(dict, keys[i], i < live ? keys[i] : NULL))
                        return false;
                /* One caller reference, plus key and value references if live. */
                if (keys[i]->v_refcnt != (i < live ? 3 : 1))
                        return false;
        }
        return true;
}

static void
test_dict_resize(struct tap_t *tap)
{
        /* With the current load factor, 43 and 10923 fresh entries cross
         * the 8/16- and 16/32-bit map boundaries. Go beyond 21845 as well
         * to exercise bucket indices beyond INT16_MAX. These are behavioral
         * checks; they do not assert the private capacity or resize policy. */
        enum { NKEYS = 22000 };
        static const size_t checkpoints[] = {
                20, 42, 43, 85, 86, 10922, 10923, 21845, 21846, NKEYS
        };
        Object **keys = calloc(NKEYS, sizeof(*keys));
        Object *dict = dictvar_new();
        size_t i, n = 0, live = 0, checkpoint;
        int cycle;
        enum result_t res;
        bool refs_ok = true;

        DICT_CHECK(keys != NULL);
        for (i = 0; i < NKEYS; i++) {
                /* Spread low bits rather than placing every key near zero. */
                keys[i] = intvar_new(100000LL + 7919LL * i);
                n++;
        }
        DICT_CHECK(prefix_is(dict, keys, 0, NKEYS));
        for (cycle = 0; cycle < 2; cycle++) {
                checkpoint = 0;
                while (live < NKEYS) {
                        res = dict_setitem(dict, keys[live], keys[live]);
                        if (res != RES_OK)
                                DICT_CHECK(res == RES_OK);
                        live++;
                        if (live == checkpoints[checkpoint]) {
                                DICT_CHECK(prefix_is(dict, keys, live, NKEYS));
                                checkpoint++;
                        }
                }
                /* Delete the tail so reinsertion must restore the same order.
                 * Check around shrink boundaries too, in both cycles. */
                while (live > 0) {
                        res = dict_setitem(dict, keys[live - 1], NULL);
                        if (res != RES_OK)
                                DICT_CHECK(res == RES_OK);
                        live--;
                        if (live == 14564 || live == 14563 ||
                            live == 7281 || live == 7280 ||
                            live == 28 || live == 27 || live == 16 || live == 0)
                                DICT_CHECK(prefix_is(dict, keys, live, NKEYS));
                }
        }

out:
        VAR_DECR_REF(dict);
        for (i = 0; i < n; i++) {
                refs_ok &= keys[i]->v_refcnt == 1;
                VAR_DECR_REF(keys[i]);
        }
        tap_test(tap, refs_ok);
        free(keys);
        err_clear();
}

static void
test_dict_ownership(struct tap_t *tap)
{
        Object *dict = dictvar_new();
        Object *key = stringvar_new("dict-test-key");
        Object *equal_key = stringvar_new("dict-test-key");
        Object *missing = stringvar_new("dict-test-missing");
        Object *value = intvar_new(1234);
        Object *replacement = intvar_new(5678);
        Object *expected[1];

        DICT_CHECK(key != equal_key);
        DICT_CHECK(dict_setitem_exclusive(dict, key, value) == RES_OK);
        DICT_CHECK(key->v_refcnt == 2 && value->v_refcnt == 2);
        DICT_CHECK(lookup_is(dict, equal_key, value));
        DICT_CHECK(value->v_refcnt == 2);
        DICT_CHECK(equal_key->v_refcnt == 1);

        /* Failure must change neither contents nor ownership. */
        DICT_CHECK(dict_setitem_exclusive(dict, equal_key, replacement) == RES_ERROR_NORAISE);
        DICT_CHECK(!err_occurred());
        DICT_CHECK(dict_setitem_replace(dict, missing, replacement) == RES_ERROR_NORAISE);
        DICT_CHECK(!err_occurred());
        DICT_CHECK(seqvar_size(dict) == 1);
        DICT_CHECK(lookup_is(dict, key, value));
        DICT_CHECK(lookup_is(dict, missing, NULL));
        expected[0] = key;
        DICT_CHECK(order_is(dict, expected, 1));
        DICT_CHECK(key->v_refcnt == 2 && value->v_refcnt == 2);
        DICT_CHECK(equal_key->v_refcnt == 1 && missing->v_refcnt == 1);
        DICT_CHECK(replacement->v_refcnt == 1);

        /* Replacement takes references to the new key and value and releases
         * the old pair, even when the new key compares equal to the old one. */
        DICT_CHECK(dict_setitem_replace(dict, equal_key, replacement) == RES_OK);
        DICT_CHECK(key->v_refcnt == 1 && value->v_refcnt == 1);
        DICT_CHECK(equal_key->v_refcnt == 2 && replacement->v_refcnt == 2);
        expected[0] = equal_key;
        DICT_CHECK(order_is(dict, expected, 1));
        DICT_CHECK(lookup_is(dict, key, replacement));
        /* Replacing with the very same objects must also be safe. */
        DICT_CHECK(dict_setitem(dict, equal_key, replacement) == RES_OK);
        DICT_CHECK(equal_key->v_refcnt == 2 && replacement->v_refcnt == 2);
        DICT_CHECK(dict_setitem(dict, key, NULL) == RES_OK);
        DICT_CHECK(equal_key->v_refcnt == 1 && replacement->v_refcnt == 1);
        DICT_CHECK(seqvar_size(dict) == 0);
        DICT_CHECK(order_is(dict, expected, 0));
        DICT_CHECK(lookup_is(dict, key, NULL));
        DICT_CHECK(dict_setitem(dict, key, NULL) == RES_ERROR_NORAISE);
        DICT_CHECK(!err_occurred());

        /* Leave an entry for destruction to release. */
        DICT_CHECK(dict_setitem(dict, key, value) == RES_OK);

out:
        VAR_DECR_REF(dict);
        tap_test(tap, key->v_refcnt == 1 && equal_key->v_refcnt == 1);
        tap_test(tap, value->v_refcnt == 1 && replacement->v_refcnt == 1);
        tap_test(tap, missing->v_refcnt == 1);
        VAR_DECR_REF(key);
        VAR_DECR_REF(equal_key);
        VAR_DECR_REF(missing);
        VAR_DECR_REF(value);
        VAR_DECR_REF(replacement);
        err_clear();
}

void
test_dict(struct tap_t *tap)
{
        test_dict_collisions(tap);
        test_dict_resize(tap);
        test_dict_ownership(tap);
}
