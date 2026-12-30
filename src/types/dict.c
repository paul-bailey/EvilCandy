/*
 * Definitions for the dictionary (ie. associative array) class of objects.
 *
 * JavaScript calls these "objects".  Python calls them "dictionaries".
 * Calling one kind of an object an 'object' to distinguish it from another
 * kind of object is kind of janky, so I'm going with Python on this one.
 *
 * TODO: For the sake of non-string keys, store the hash number with
 * d_keys, d_vals.
 */
#include <evilcandy/iterator.h>
#include <evilcandy/string_writer.h>
#include <evilcandy/vm.h>
#include <evilcandy/global.h>
#include <evilcandy/err.h>
#include <evilcandy/errmsg.h>
#include <evilcandy/ewrappers.h>
#include <evilcandy/hash.h>
#include <evilcandy/types/array.h>
#include <evilcandy/types/function.h>
#include <evilcandy/types/dict.h>
#include <evilcandy/types/string.h>
#include <evilcandy/types/tuple.h>
#include <evilcandy/types/number_types.h>
#include <internal/errmsg.h>
#include <internal/uarg.h>
#include <internal/type_registry.h>
#include <internal/types/string.h>
#include <internal/types/internal_types.h>
#include <lib/helpers.h>

#include <limits.h>

/**
 * struct dictvar_t - Descriptor for an object handle
 * @d_size:             Array size of d_keys/d_vals, always a power of 2
 * @d_used:             Active entries in hash table
 * @d_count:            Active + removed ('dead') entries in hash table
 * @d_grow_size:        Next threshold for expanding
 * @d_shrink_size:      Next threshold for shrinking
 * @d_keys:             Array of keys
 * @d_vals:             Array of values, whose indices match those of keys.
 * @d_map:              Array mapping entries in order to their indices
 *                      in @d_keys/@d_vals.  Used for iterating.
 * @d_lock:             Display lock
 *
 * d_keys, d_vals, and d_map are allocated in one call each time the
 * table resizes.  The allocation pointer is at d_keys.
 */
struct dictvar_t {
        struct seqvar_t base;
        size_t d_size;
        size_t d_used;
        size_t d_count;
        size_t d_grow_size;
        size_t d_shrink_size;
        Object **d_keys;
        Object **d_vals;
        void *d_map;
        int d_lock;
};

#define V2D(v)          ((struct dictvar_t *)(v))
#define V2SQ(v)         ((struct seqvar_t *)(v))
#define OBJ_SIZE(v)     seqvar_size(v)


/* **********************************************************************
 *                      Hash table helpers
 ***********************************************************************/

#define BUCKET_DEAD     ((void *)-1)

/*
 * this initial size is small enough to not be a burden
 * but large enough that for 90% use-cases, no resizing
 * need occur.
 */
enum { INIT_SIZE = 16 };

static void
index_write__(void *p, size_t dsize, size_t idx, ssize_t val)
{
        bug_on(dsize > INT_MAX);
        if (dsize > 0x7fff)
                ((int32_t *)p)[idx] = val;
        else if (dsize > 0x7f)
                ((int16_t *)p)[idx] = val;
        else
                ((int8_t *)p)[idx] = val;
}

static void
index_write(struct dictvar_t *d, size_t idx, ssize_t val)
{
        index_write__(d->d_map, d->d_size, idx, val);
}

static ssize_t
index_read__(void *p, size_t dsize, size_t idx)
{
        bug_on(dsize > INT_MAX);
        if (dsize > 0x7fff)
                return ((int32_t *)p)[idx];
        else if (dsize > 0x7f)
                return ((int16_t *)p)[idx];
        else {
                /* Not so sure 8-bit signed is universally supported */
                ssize_t ret = ((int8_t *)p)[idx];
                return ret >= 128 ? -1 : ret;
        }
}

static ssize_t
index_read(struct dictvar_t *d, size_t idx)
{
        return index_read__(d->d_map, d->d_size, idx);
}

static size_t
index_width(size_t dsize)
{
        bug_on(dsize > INT_MAX);
        if (dsize > 0x7fff)
                return sizeof(int32_t);
        else if (dsize > 0x7f)
                return sizeof(int16_t);
        else
                return sizeof(int8_t);
}

/*
 * d_keys and d_vals will be clobbered, they're assumed to have
 * been saved.
 */
static void
bucket_alloc(struct dictvar_t *dict)
{
        /* d_keys, d_vals, and d_map are all alloc'd together */
        size_t nelem = dict->d_size;
        size_t wid = index_width(nelem);
        dict->d_keys = emalloc(nelem * (sizeof(Object *) * 2 + wid));
        dict->d_vals = &dict->d_keys[nelem];
        dict->d_map = (void *)(&dict->d_vals[nelem]);
        memset(dict->d_keys, 0, sizeof(Object *) * 2 * nelem);
        /* Don't need to memset map, that's done in transfer_table() */
}

static enum result_t
key_match(Object *key1, Object *key2, hash_t key2_hash, bool *matches)
{
        /*
         * Since we already have the hash of key2 and since keys are
         * usually strings, try to fast-path this.
         */
        if (isvar_string(key1)) {
                if (isvar_string(key2)) {
                        if (var_hash(key1) != key2_hash) {
                                *matches = false;
                                return RES_OK;
                        }
                        *matches = string_eq(key1, key2);
                        return RES_OK;
                }
                *matches = false;
                return RES_OK;
        }

        return var_matches(key1, key2, matches);
}

static void
append_to_map(struct dictvar_t *dict, int i)
{
        index_write(dict, dict->d_count, i);
}

static inline int
bucketi(struct dictvar_t *dict, hash_t hash)
{
        return hash & (dict->d_size - 1);
}

enum {
        /* Key not found or unhashable. seek_helper() did not raise an exception */
        DICT_ERR_KEY = -1,
        /* Error returned from called function. We propagate these up. */
        DICT_ERR_OTHER = -2,
        /* (used by dict_insert) Error due to disagreement with flags arg */
        DICT_ERR_FLAG = -3,
};

/* Returns pos. index number if match, or a DICT_ERR_xxx if not */
static int
seek_helper(struct dictvar_t *dict, Object *key)
{
        Object *k;
        hash_t hash;
        unsigned long perturb;
        int i;

        hash = var_hash(key);
        if (hash == HASH_ERROR)
                return DICT_ERR_KEY;

        perturb = hash;
        i = bucketi(dict, hash);
        while ((k = dict->d_keys[i]) != NULL) {
                if (k != BUCKET_DEAD) {
                        bool match;
                        if (key_match(k, key, hash, &match) == RES_ERROR)
                                return DICT_ERR_OTHER;
                        if (match)
                                break;
                }
                /*
                 * Collision or dead entry.
                 *
                 * Way to cope with a power-of-2-sized hash table, esp.
                 * an open-address one.  Idea & algo taken from Python.
                 * See cpython source code, "Object/dictobject.c" at
                 *
                 *      https://github.com/python/cpython.git
                 *
                 * Don't just seek the next adjacent empty slot.  For any
                 * non-trivial alpha, this quickly degenerates into a
                 * linear array search.  "Perturb it" instead.  This will
                 * not spinlock because:
                 *
                 * 1. There is always at least one blank entry
                 *
                 * 2. We will eventually hit an empty slot, even in the
                 *    worst-case scenario, because after floor(64/5)=12
                 *    iterations, perturb will become zero, and
                 *    (i*5+1) % SIZE will eventually hit every index at
                 *    least once when size is a power of 2.  (I don't
                 *    know the proof, but every which way I've tested it,
                 *    it turns out to be true.  Also, very smart people
                 *    claim to have proven it and they're smart.)
                 */
                perturb >>= 5;
                i = bucketi(dict, i * 5 + perturb + 1);
        }
        bug_on(i < 0 || i >= dict->d_size);
        return i;
}

static void
transfer_table(struct dictvar_t *dict, size_t old_size)
{
        ssize_t i;  /* Old keys/vals index */
        ssize_t j;  /* New keys/vals index */
        ssize_t m;  /* Old map index */
        ssize_t n;  /* New map index */
        ssize_t iwid;
        Object **old_keys = dict->d_keys;
        Object **old_vals = dict->d_vals;
        void *old_map = dict->d_map;

        bucket_alloc(dict);

        n = 0;
        for (m = 0; m < old_size; m++) {
                unsigned long perturb;
                Object *k;
                hash_t hash;

                i = index_read__(old_map, old_size, m);
                if (i < 0)
                        continue;

                k = old_keys[i];
                if (k == NULL || k == BUCKET_DEAD)
                        continue;

                hash = var_hash(k);

                perturb = hash;
                j = bucketi(dict, hash);
                while (dict->d_keys[j] != NULL) {
                        perturb >>= 5;
                        j = bucketi(dict, j * 5 + perturb + 1);
                }
                dict->d_keys[j] = k; /* ie 'old_keys[i]' */
                dict->d_vals[j] = old_vals[i];
                index_write(dict, n, j);
                n++;
        }

        dict->d_count = dict->d_used = n;

        /* Default remaining d_map to -1 */
        iwid = index_width(dict->d_size);
        memset(voidp_add(dict->d_map, n * iwid),
               -1, (dict->d_size - n) * iwid);
        /*
         * old_vals, old_map were alloc'd with old_keys, so they're
         * freed here too.
         */
        efree(old_keys);
}

static void
refresh_grow_markers(struct dictvar_t *dict)
{
        /*
         * Grow when live plus dead entries exceed roughly two thirds of
         * capacity.  The shrink limit is about two ninths of capacity; keeping
         * it below half the growth limit prevents repeated grow/shrink cycles
         * near a single threshold.
         *
         * XXX REVISIT:
         * Review the minimum-capacity policy and make the shrink guard depend
         * on capacity rather than d_used <= INIT_SIZE.  Currently, clearing a
         * large table stops after one halving because the refreshed shrink
         * marker becomes zero.  Add focused tests for clearing large tables and
         * deleting down to small live counts.
         *
         * Before changing the load factor, benchmark lookup hits and misses,
         * insertion, deletion churn, and memory use.  Lower load trades a
         * larger table for fewer probes; amortized resize cost does not settle
         * that tradeoff.
         */
        dict->d_grow_size = (dict->d_size << 1) / 3;
        dict->d_shrink_size = dict->d_used <= INIT_SIZE
                            ? 0: dict->d_grow_size / 3;
}

static void
maybe_grow_table(struct dictvar_t *dict)
{
        size_t old_size = dict->d_size;
        while (dict->d_count > dict->d_grow_size) {
                /*
                 * size must always be a power of 2 or else the
                 * perturbation algo could spinlock.
                 */
                dict->d_size *= 2;
                refresh_grow_markers(dict);
        }

        if (dict->d_size != old_size)
                transfer_table(dict, old_size);
}

static void
maybe_shrink_table(struct dictvar_t *dict)
{
        size_t old_size = dict->d_size;
        while (dict->d_used < dict->d_shrink_size) {
                dict->d_size /= 2;
                refresh_grow_markers(dict);
        }

        if (dict->d_size < INIT_SIZE)
                dict->d_size = INIT_SIZE;

        if (dict->d_size != old_size)
                transfer_table(dict, old_size);
}

static void
insert_common(struct dictvar_t *dict, Object *key,
              Object *data, int i)
{
        dict->d_keys[i] = key;
        dict->d_vals[i] = data;
        dict->d_count++;
        dict->d_used++;
        maybe_grow_table(dict);
}

static void
dict_clear_noresize(struct dictvar_t *dict)
{
        int i;
        for (i = 0; i < dict->d_size; i++) {
                if (dict->d_keys[i] == BUCKET_DEAD) {
                        dict->d_keys[i] = NULL;
                } else if (dict->d_keys[i] != NULL) {
                        VAR_DECR_REF(dict->d_vals[i]);
                        VAR_DECR_REF(dict->d_keys[i]);
                        dict->d_keys[i] = NULL;
                        dict->d_vals[i] = NULL;
                }
        }
        dict->d_count = dict->d_used = 0;
        seqvar_set_size((Object *)dict, dict->d_used);
}

static void
dict_clear(struct dictvar_t *dict)
{
        dict_clear_noresize(dict);
        maybe_shrink_table(dict);
}

static enum result_t
dict_lock(struct dictvar_t *dict)
{
        if (dict->d_lock)
                return RES_ERROR;
        dict->d_lock++;
        return dict->d_lock;
}

static void
dict_unlock(struct dictvar_t *dict)
{
        dict->d_lock--;
        bug_on(dict->d_lock < 0);
}

enum {
        /* throw error if key does not exist */
        DF_SWAP = 1,
        /* throw error if key does exist */
        DF_EXCL = 2,
};

/* return DICT_ERR_XXX or 0 */
static int
dict_insert(Object *dict, Object *key,
            Object *attr, unsigned int flags)
{
        int i;
        struct dictvar_t *d;

        bug_on(!!(flags & DF_EXCL) && attr == NULL);
        bug_on(!!(flags & DF_SWAP) && attr == NULL);
        bug_on((flags & (DF_SWAP|DF_EXCL)) == (DF_SWAP|DF_EXCL));
        bug_on(!isvar_dict(dict));

        d = V2D(dict);

        i = seek_helper(d, key);
        if (i < 0) {
                if (i == DICT_ERR_KEY)
                        err_hashable(key, NULL);
                return i;
        }

        /* @child is either the former entry replaced by @attr or NULL */
        if (attr) {
                /* insert */
                if (d->d_keys[i] != NULL) {
                        /* replace old, don't grow table */
                        if (!!(flags & DF_EXCL))
                                return DICT_ERR_FLAG;

                        VAR_INCR_REF(attr);
                        VAR_INCR_REF(key);
                        VAR_DECR_REF(d->d_vals[i]);
                        VAR_DECR_REF(d->d_keys[i]);
                        d->d_keys[i] = key;
                        d->d_vals[i] = attr;
                } else {
                        /* put */
                        if (!!(flags & DF_SWAP))
                                return DICT_ERR_FLAG;

                        VAR_INCR_REF(key);
                        VAR_INCR_REF(attr);
                        append_to_map(d, i);
                        insert_common(d, key, attr, i);
                        bug_on(d->d_used != seqvar_size(dict) + 1);
                        seqvar_set_size(dict, d->d_used);
                }
        } else {
                /* remove */
                if (d->d_keys[i] == NULL)
                        return DICT_ERR_FLAG;

                VAR_DECR_REF(d->d_vals[i]);
                VAR_DECR_REF(d->d_keys[i]);
                d->d_keys[i] = BUCKET_DEAD;
                d->d_used--;
                maybe_shrink_table(d);
                bug_on(d->d_used != seqvar_size(dict) - 1);
                seqvar_set_size(dict, d->d_used);
        }
        /*
         * XXX: If !attr and !b, trying to remove something that doesn't
         * exist.  Throw error and print msg?
         */
        return 0;
}

static enum result_t
dict_hasitem(Object *dict, Object *key, bool *result)
{
        int i;
        if (!key) {
                *result = false;
                return RES_OK;
        }
        bug_on(!isvar_dict(dict));

        i = seek_helper(V2D(dict), key);
        if (i == DICT_ERR_OTHER)
                return RES_ERROR;

        *result = i >= 0 && (V2D(dict)->d_keys[i] != NULL);
        return RES_OK;
}

/*
 * dict_copyto - Copy contents of dicitonary @from to dictionary @to
 * @to:         Dictionary we're copying to
 * @from:       Dictionary we're copying from
 * @owner:      Owner of methods and properties (usually @from, but not
 *              necessarily.  This is only used if @flags is set
 * @flags:      currently unused
 *
 * Return: RES_OK or RES_ERROR
 */
static enum result_t
dict_copyto_with_flags(Object *to, Object *from,
                        Object *owner, unsigned int flags)
{
        int i;
        struct dictvar_t *d = V2D(from);

        bug_on(!isvar_dict(to) || !isvar_dict(from));
        for (i = 0; i < d->d_size; i++) {
                Object *k, *v;

                k = d->d_keys[i];
                if (k == NULL || k == BUCKET_DEAD)
                        continue;
                v = d->d_vals[i];
                if (dict_setitem(to, k, v) != RES_OK) {
                        return RES_ERROR;
                }
        }
        return RES_OK;
}



/* **********************************************************************
 *              Built-in Operator Callbacks
 ***********************************************************************/

static enum result_t
dict_cmpeq(Object *a, Object *b, bool *result)
{
        struct dictvar_t *da;
        size_t i;

        bug_on(!isvar_dict(a) && !isvar_dict(b));
        if (a == b) {
                *result = true;
                return RES_OK;
        }
        if (!isvar_dict(b)) {
                *result = false;
                return RES_OK;
        }
        if (seqvar_size(a) != seqvar_size(b)) {
                *result = false;
                return RES_OK;
        }

        da = V2D(a);
        if (dict_lock(da) == RES_ERROR) {
                err_locked();
                return RES_ERROR;
        }

        *result = true;
        for (i = 0; i < da->d_size; i++) {
                Object *k, *vb;
                k = da->d_keys[i];
                if (k == NULL || k == BUCKET_DEAD)
                        continue;

                vb = dict_getitem(b, k);
                if (vb == ErrorVar)
                        goto unlock_err;
                if (!vb) {
                        *result = false;
                        goto unlock;
                }
                if (var_matches(da->d_vals[i], vb, result)
                    == RES_ERROR) {
                        VAR_DECR_REF(vb);
                        goto unlock_err;
                }
                VAR_DECR_REF(vb);
                if (!(*result))
                        break;
        }

unlock:
        dict_unlock(da);
        return RES_OK;

unlock_err:
        dict_unlock(da);
        return RES_ERROR;
}

static bool
dict_cmpz(Object *obj)
{
        return seqvar_size(obj) == 0;
}

static void
dict_reset(Object *o)
{
        struct dictvar_t *dict = V2D(o);
        bug_on(!isvar_dict(o));

        dict_clear_noresize(dict);
        efree(dict->d_keys);
}

static Object *
dict_str(Object *o)
{
        struct dictvar_t *d;
        struct string_writer_t wr;
        int i, count;
        Object *ret;

        bug_on(!isvar_dict(o));
        d = V2D(o);

        if (dict_lock(d) == RES_ERROR)
                return VAR_NEW_REF(STRCONST_ID(locked_dict_str));

        string_writer_init(&wr);
        string_writer_append(&wr, '{');

        count = 0;
        for (i = 0; i < d->d_size; i++) {
                Object *k = d->d_keys[i];
                Object *vstr, *kstr;
                if (k == NULL || k == BUCKET_DEAD)
                        continue;

                if (count > 0)
                        string_writer_appends(&wr, ", ");

                kstr = var_str(d->d_keys[i]);
                vstr = var_str(d->d_vals[i]);
                string_writer_append_strobj(&wr, kstr);
                string_writer_appends(&wr, ": ");
                string_writer_append_strobj(&wr, vstr);
                VAR_DECR_REF(vstr);
                VAR_DECR_REF(kstr);

                count++;
        }

        string_writer_append(&wr, '}');
        ret = stringvar_from_writer(&wr);

        dict_unlock(d);
        return ret;
}

static Object *
dict_union(Object *a, Object *b)
{
        Object *c = dictvar_new();

        /*
         * Keep this order.  The policy for 'a | b' is to let 'b' clobber
         * 'a' for any of their matching keys.
         */
        if (dict_copyto(c, a) != RES_OK)
                goto err;
        if (dict_copyto(c, b) != RES_OK)
                goto err;

        return c;

err:
        if (!err_occurred())
                err_setstr(RuntimeError, "Failed to copy dict");
        VAR_DECR_REF(c);
        return ErrorVar;
}

/* **********************************************************************
 *                      Built-in Methods
 ***********************************************************************/

static Object *
do_dict_delitem(Frame *fr)
{
        Object *name, *self;
        if (vm_getargs(fr, "<{}>[<*>!]{!}:delitem", &self, &name)
            == RES_ERROR) {
                return ErrorVar;
        }
        if (dict_setitem(self, name, NULL) == RES_ERROR)
                return ErrorVar;
        /*
         * ...else, RES_OK and RES_ERROR_NORAISE.  The latter means we have
         * attempted to delete a non-existant entry, which we will treat as
         * permitted.
         */
        return NULL;
}

static Object *
do_dict_keys(Frame *fr)
{
        long long sorted;
        Object *self;

        sorted = 0ll;
        if (vm_getargs(fr, "<{}>[!]{|l}:keys", &self,
                       STRCONST_ID(sorted), &sorted) == RES_ERROR) {
                return ErrorVar;
        }
        return dict_keys(self, !!sorted);
}

static Object *dict_items(Object *from);

static Object *
do_dict_items(Frame *fr)
{
        Object *self;
        if (vm_getargs(fr, "<{}>[!]{!}:items", &self) == RES_ERROR)
                return ErrorVar;
        return dict_items(self);
}

static Object *
do_dict_values(Frame *fr)
{
        Object *ret, *self;
        struct dictvar_t *dict;
        int i, j;

        if (vm_getargs(fr, "<{}>[!]{!}:values", &self) == RES_ERROR)
                return ErrorVar;

        dict = V2D(self);
        ret = arrayvar_new(seqvar_size(self));
        j = 0;
        for (i = 0; i < dict->d_size; i++) {
                Object *k = dict->d_keys[i];
                if (k == NULL || k == BUCKET_DEAD)
                        continue;
                array_setitem(ret, j, dict->d_vals[i]);
                bug_on(j >= seqvar_size(self));
                j++;
        }
        return ret;
}

/*
 * .copy()      Duplicate myself
 *
 * This is not recursive.  If any of obj2's items are lists
 * or dictionaries, then they will still be copied by-reference.
 */
static Object *
do_dict_copy(Frame *fr)
{
        Object *self, *ret;

        if (vm_getargs(fr, "<{}>[!]{!}:copy", &self) == RES_ERROR)
                return ErrorVar;

        ret = dictvar_new();
        if (dict_copyto(ret, self) != RES_OK) {
                VAR_DECR_REF(ret);
                return ErrorVar;
        }
        return ret;
}

static Object *
do_dict_clear(Frame *fr)
{
        Object *self;
        if (vm_getargs(fr, "<{}>[!]{!}:clear", &self) == RES_ERROR)
                return ErrorVar;
        dict_clear(V2D(self));
        return NULL;
}

static Object *
do_dict_tonamespace(Frame *fr)
{
        Object *self;
        if (vm_getargs(fr, "<{}>[!]{!}:tonamespace", &self) == RES_ERROR)
                return ErrorVar;
        return namespacevar_new(self, NULL);
}

static Object *
dict_getprop_length(Object *self)
{
        bug_on(!isvar_dict(self));
        return intvar_new(seqvar_size(self));
}

static enum result_t
dict_append_one_iterable(Object *items, void *data)
{
        Object *it, *k, *v, *dict;
        enum result_t res = RES_ERROR;

        dict = (Object *)data;

        if ((it = iterator_errget(items, "dict")) == ErrorVar)
                return RES_ERROR;

        if (seqvar_size(items) != 2) {
                err_setstr(TypeError,
                        "expected sequence size of two for key-value pair");
                goto err_free_it;
        }

        k = iterator_next(it);
        if (k == ErrorVar)
                goto err_free_it;
        bug_on(!k);

        v = iterator_next(it);
        if (v == ErrorVar)
                goto err_free_k;
        bug_on(!v);

        res = dict_setitem(dict, k, v);
        VAR_DECR_REF(v);

err_free_k:
        VAR_DECR_REF(k);
err_free_it:
        VAR_DECR_REF(it);
        return res;
}

static enum result_t
dict_append_iterable(Object *dict, Object *arg)
{
        return var_traverse(arg, dict_append_one_iterable,
                            (void *)dict, "dict");
}

static Object *
dict_create(Frame *fr)
{
        Object *arg, *kwargs, *dict;

        arg = NULL;
        kwargs = NULL;
        if (vm_getargs(fr, "[|<*>!]<{}>!:dict", &arg, &kwargs)
            == RES_ERROR) {
                return ErrorVar;
        }

        dict = dictvar_new();
        if (arg) {
                if (isvar_dict(arg)) {
                        if (dict_copyto(dict, arg) == RES_ERROR)
                                goto err_free_dict;
                } else if (dict_append_iterable(dict, arg) == RES_ERROR) {
                        goto err_free_dict;
                }
        }
        if (dict_copyto(dict, kwargs) == RES_ERROR)
                goto err_free_dict;
        return dict;

err_free_dict:
        VAR_DECR_REF(dict);
        return ErrorVar;
}

/*
 * Wrapper needed for the callback
 */
static enum result_t
dict_setitem_cb(Object *dict, Object *key, Object *attr)
{
        enum result_t ret = dict_setitem(dict, key, attr);
        if (ret == RES_ERROR_NORAISE)
                ret = RES_OK;
        return ret;
}

static const struct type_method_t dict_cb_methods[] = {
        {"clear",     do_dict_clear},
        {"copy",      do_dict_copy},
        {"delitem",   do_dict_delitem},
        {"items",     do_dict_items},
        {"keys",      do_dict_keys},
        {"values",    do_dict_values},
        {"tonamespace", do_dict_tonamespace},
        {NULL, NULL},
};

static const struct type_prop_t dict_prop_getsets[] = {
        { .name = "length", .getprop = dict_getprop_length, .setprop = NULL },
        { .name = NULL },
};

static const struct operator_methods_t dict_op_methods = {
        .bit_or         = dict_union,
};

static const struct map_methods_t dict_map_methods = {
        .getitem = dict_getitem,
        .setitem = dict_setitem_cb,
        .hasitem = dict_hasitem,
};


/* **********************************************************************
 *                      Dict Items & Iterator
 ***********************************************************************/

struct dict_items_t {
        struct seqvar_t base;
        Object *target;
};

struct dict_items_iterator_t {
        struct seqvar_t base;
        Object *target;
        int i;
};

static Object *
dict_items_iterator_next(Object *it)
{
        struct dict_items_iterator_t *dit = (struct dict_items_iterator_t *)it;
        struct dictvar_t *d = (struct dictvar_t *)(dit->target);
        size_t idx = dit->i;

        if (!d)
                return NULL;
        for (; idx < d->d_size; idx++) {
                Object *key, *kv[2], *ret;
                ssize_t index = index_read(d, idx);
                if (index < 0)
                        continue;
                key = d->d_keys[index];
                if (key == NULL || key == BUCKET_DEAD)
                        continue;

                kv[0] = key;
                kv[1] = d->d_vals[index];
                ret = tuplevar_from_stack(kv, 2, false);

                dit->i = idx + 1;
                return ret;
        }

        VAR_DECR_REF(dit->target);
        dit->target = NULL;
        return NULL;
}

static void
dict_items_iterator_reset(Object *it)
{
        struct dict_items_iterator_t *dit = (struct dict_items_iterator_t *)it;
        if (dit->target)
                VAR_DECR_REF(dit->target);
        dit->target = NULL;
}

static Object *
dict_items_get_iter(Object *di)
{
        struct dict_items_iterator_t *ret;
        Object *target;

        bug_on(di->v_type != &DictItemsType);
        target = ((struct dict_items_t *)di)->target;
        ret = (struct dict_items_iterator_t *)var_new(&DictItemsIterType);
        ret->target = VAR_NEW_REF(target);
        ret->i = 0;
        return (Object *)ret;
}

static void
dict_items_reset(Object *di)
{
        struct dict_items_t *dis = (struct dict_items_t *)di;
        if (dis->target)
                VAR_DECR_REF(dis->target);
        dis->target = NULL;
}

static Object *
dict_items(Object *d)
{
        struct dict_items_t *ret;
        ret = (struct dict_items_t *)var_new(&DictItemsType);
        ret->target = VAR_NEW_REF(d);
        return (Object *)ret;
}

/* **********************************************************************
 *                      Dict Iterator
 ***********************************************************************/

struct dict_iterator_t {
        Object base;
        Object *target;
        size_t i;
};

static Object *
dict_iter_next(Object *it)
{
        struct dict_iterator_t *dit = (struct dict_iterator_t *)it;
        struct dictvar_t *d = (struct dictvar_t *)(dit->target);
        size_t idx = dit->i;

        if (!d)
                return NULL;
        for (; idx < d->d_size; idx++) {
                Object *key;
                ssize_t index = index_read(d, idx);
                if (index < 0)
                        continue;
                key = d->d_keys[index];
                if (key == NULL || key == BUCKET_DEAD)
                        continue;
                dit->i = idx + 1;
                return VAR_NEW_REF(key);
        }

        VAR_DECR_REF(dit->target);
        dit->target = NULL;
        return NULL;
}

static void
dict_iter_reset(Object *it)
{
        struct dict_iterator_t *dit = (struct dict_iterator_t *)it;
        if (dit->target)
                VAR_DECR_REF(dit->target);
        dit->target = NULL;
}

static Object *
dict_get_iter(Object *d)
{
        struct dict_iterator_t *ret;
        bug_on(!isvar_dict(d));
        ret = (struct dict_iterator_t *)var_new(&DictIterType);
        ret->target = VAR_NEW_REF(d);
        ret->i = 0;
        return (Object *)ret;
}

/* **********************************************************************
 *                             CAPI
 * *********************************************************************/

/**
 * dict_keys - Get a list of all the keys currently in the dictionary.
 * @sorted: If true, attempt to sort the keys.
 */
Object *
dict_keys(Object *obj, bool sorted)
{
        Object *keys;
        struct dictvar_t *d;
        int i;
        int array_i;

        bug_on(!isvar_dict(obj));
        d = V2D(obj);
        keys = arrayvar_new(OBJ_SIZE(obj));

        array_i = 0;

        for (i = 0; i < d->d_size; i++) {
                Object *ks = d->d_keys[i];
                if (ks == NULL || ks == BUCKET_DEAD)
                        continue;

                array_setitem(keys, array_i, ks);
                array_i++;
        }

        if (sorted)
                var_sort(keys);
        return keys;
}

/**
 * dictvar_new - Create a new empty dictionary
 */
Object *
dictvar_new(void)
{
        Object *o = var_new(&DictType);
        struct dictvar_t *d = V2D(o);
        seqvar_set_size(o, 0);

        d->d_size = INIT_SIZE;
        d->d_used = 0;
        d->d_count = 0;
        refresh_grow_markers(d);
        bucket_alloc(d);
        memset(d->d_map, -1, INIT_SIZE);
        return o;
}

/**
 * dictvar_from_methods - Create a dictionary from a methods lookup table
 * @parent: Dictionary to add methods to, or NULL to create a new dictionary
 * @tbl: A methods initialization table.
 * @bind: True if these are to be bound class methods, false otherwise.
 *
 * Return: @parent, or if it was NULL, a pointer to the new dictionary
 *
 * Used for early-initialization stuff and module initialization.
 */
Object *
dictvar_from_methods(Object *parent,
                     const struct type_method_t *tbl, bool bind)
{
        const struct type_method_t *t;
        Object *ret;
        if (parent)
                ret = parent;
        else
                ret = dictvar_new();

        if (!tbl)
                return ret;

        for (t = tbl; t->name != NULL; t++) {
                Object *func, *key;
                func = funcvar_from_lut(t, bind);
                key = stringvar_new(t->name);
                dict_setitem(ret, key, func);
                VAR_DECR_REF(func);
                VAR_DECR_REF(key);
        }
        return ret;
}

/**
 * dict_getitem - Get object attribute
 * @o:  Me
 * @s:  Key
 *
 * Return: child matching @key, NULL if not found, or ErrorVar
 *      if error encountered.
 *      Calling code must decide whether NULL is an error or not
 */
Object *
dict_getitem(Object *o, Object *key)
{
        struct dictvar_t *d;
        int i;

        d = V2D(o);
        bug_on(!isvar_dict(o));

        i = seek_helper(d, key);
        if (i < 0 || d->d_keys[i] == NULL) {
                if (i == DICT_ERR_OTHER)
                        return ErrorVar;
                return NULL;
        }

        VAR_INCR_REF(d->d_vals[i]);
        return d->d_vals[i];
}

/*
 * Sloppy slow way to get an entry with only a C string.
 * Don't use this if you can help it.  It forces a hash calculation
 * every time.
 */
Object *
dict_getitem_cstr(Object *o, const char *cstr_key)
{
        Object *key = stringvar_new(cstr_key);
        Object *res = dict_getitem(o, key);
        VAR_DECR_REF(key);
        return res;
}

/**
 * dict_setitem - Insert an attribute to dictionary if it doesn't exist,
 *                  or change the existing attribute if it does.
 * @self:       Dictionary object
 * @key:        Name of attribute key
 * @attr:       Value to set.  NULL means 'delete the entry'
 *
 * This does not touch the type's built-in-method attributes.
 *
 * Return: RES_OK, RES_ERROR, or RES_ERROR_NORAISE.  An unhashable key will
 * result in RES_ERROR.  An attempt to delete a non-existent item will result
 * in RES_ERROR_NORAISE.
 */
enum result_t
dict_setitem(Object *dict, Object *key, Object *attr)
{
        int res = dict_insert(dict, key, attr, 0);
        /*
         * DICT_ERR_FLAG in this case means we are attempting to remove a
         * non-existent member.
         *
         * TODO: Treat call as "remove if it exists" and return RES_OK instead?
         * Review all calling code and decide on a policy.
         */
        if (res == DICT_ERR_FLAG)
                return RES_ERROR_NORAISE;
        else if (res)
                return RES_ERROR;
        return RES_OK;
}

/*
 * like dict_setitem, but fail if @key already exists.
 * Used by the VM global dict to prevent duplicate declarations, and
 * also when building keyword dictionaries for function calls.
 *
 * @attr may not be NULL this time.
 *
 * Return: RES_OK, RES_ERROR, or RES_ERROR_NORAISE.  An unhashable key will
 * result in RES_ERROR.  An attempt to replace an item which already exists
 * will result in RES_ERROR_NORAISE.
 */
enum result_t
dict_setitem_exclusive(Object *dict, Object *key, Object *attr)
{
        int res = dict_insert(dict, key, attr, DF_EXCL);
        if (res == DICT_ERR_FLAG)
                return RES_ERROR_NORAISE;
        else if (res)
                return RES_ERROR;
        return RES_OK;
}

/*
 * like dict_setitem, but fail if @key does not exist.
 * Used by the VM global dict to change global variable values.
 *
 * @attr may not be NULL.
 *
 * Return: RES_OK, RES_ERROR, or RES_ERROR_NORAISE.  An unhashable key will
 * result in RES_ERROR.  An attempt to replace an item which does not yet exist
 * will result in RES_ERROR_NORAISE.
 */
enum result_t
dict_setitem_replace(Object *dict, Object *key, Object *attr)
{
        int res = dict_insert(dict, key, attr, DF_SWAP);
        if (res == DICT_ERR_FLAG)
                return RES_ERROR_NORAISE;
        else if (res)
                return RES_ERROR;
        return RES_OK;
}

/*
 * early-initialization function called from moduleinit_builtin.
 * Hacky way to not require loading an EvilCandy script every
 * time that says something like
 *      let print = __gbl__._builtins.print;
 *      let len   = __gbl__._builtins.len;
 *      ...
 *  ...and so on.
 */
void
dict_add_to_globals(Object *dict)
{
        int i;
        struct dictvar_t *d = V2D(dict);
        bug_on(!isvar_dict(dict));

        for (i = 0; i < d->d_size; i++) {
                Object *k = d->d_keys[i];
                if (k == NULL || k == BUCKET_DEAD)
                        continue;

                vm_add_global(k, d->d_vals[i]);
        }
}

/**
 * dict_copyto - Copy contents of dicitonary @from to dictionary @to
 *
 * Note: @to will receive functions from @from directly.
 *
 * Return: RES_OK or RES_ERROR
 */
int
dict_copyto(Object *to, Object *from)
{
        return dict_copyto_with_flags(to, from, from, 0);
}

struct type_t DictItemsIterType = {
        .flags          = 0,
        .name           = "dict_items_iterator",
        .opm            = NULL,
        .cbm            = NULL,
        .mpm            = NULL,
        .sqm            = NULL,
        .size           = sizeof(struct dict_items_iterator_t),
        .str            = NULL,
        .cmp            = NULL,
        .cmpz           = NULL,
        .cmpeq          = NULL,
        .reset          = dict_items_iterator_reset,
        .prop_getsets   = NULL,
        .create         = NULL,
        .hash           = NULL,
        .iter_next      = dict_items_iterator_next,
        .get_iter       = NULL,
};

struct type_t DictItemsType = {
        .flags          = 0,
        .name           = "dict_items",
        .opm            = NULL,
        .cbm            = NULL,
        .mpm            = NULL,
        .sqm            = NULL,
        .size           = sizeof(struct dict_items_t),
        .str            = NULL,
        .cmp            = NULL,
        .cmpz           = NULL,
        .cmpeq          = NULL,
        .reset          = dict_items_reset,
        .prop_getsets   = NULL,
        .create         = NULL,
        .hash           = NULL,
        .iter_next      = NULL,
        .get_iter       = dict_items_get_iter,
};

struct type_t DictIterType = {
        .flags          = 0,
        .name           = "dict_iterator",
        .opm            = NULL,
        .cbm            = NULL,
        .mpm            = NULL,
        .sqm            = NULL,
        .size           = sizeof(struct dict_iterator_t),
        .str            = NULL,
        .cmp            = NULL,
        .cmpz           = NULL,
        .cmpeq          = NULL,
        .reset          = dict_iter_reset,
        .prop_getsets   = NULL,
        .create         = NULL,
        .hash           = NULL,
        .iter_next      = dict_iter_next,
        .get_iter       = NULL,
};

struct type_t DictType = {
        .flags          = 0,
        .name           = "dict",
        .opm            = &dict_op_methods,
        .cbm            = dict_cb_methods,
        .mpm            = &dict_map_methods,
        .sqm            = NULL,
        .size           = sizeof(struct dictvar_t),
        .str            = dict_str,
        .cmp            = NULL,
        .cmpeq          = dict_cmpeq,
        .cmpz           = dict_cmpz,
        .reset          = dict_reset,
        .prop_getsets   = dict_prop_getsets,
        .create         = dict_create,
        .hash           = NULL,
        .iter_next      = NULL,
        .get_iter       = dict_get_iter,
};


