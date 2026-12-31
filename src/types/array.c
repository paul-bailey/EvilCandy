/*
 * array.c - Code for managing numerical arrays and tuples
 *
 * Arrays are called "lists" in the documentation, since
 *      1) that's what Python calls them, so why not, and
 *      2) calling them "arrays" is misleading because it makes you think
 *         they are fast like C arrays.  They are not.
 *
 * But here I call them "arrays" because I started writing this
 * file before I thought things through.
 */
#include <evilcandy/debug.h>
#include <evilcandy/string_writer.h>
#include <evilcandy/types/array.h>
#include <evilcandy/types/number_types.h>
#include <evilcandy/vm.h>
#include <evilcandy/err.h>
#include <evilcandy/ewrappers.h>
#include <evilcandy/global.h>
#include <internal/uarg.h>
#include <internal/errmsg.h>
#include <internal/type_registry.h>
#include <internal/types/sequential_types.h>
/*
 * FIXME: replace any vm_get_arg(fr, 0) with something like
 * vm_get_owner_arg(fr) and remove this include.
 */
#include <internal/vm.h>

#include <stdlib.h> /*< XXX for qsort only, will be made manua later */
#include <string.h>

#define V2ARR(v_)       ((struct arrayvar_t *)(v_))
#define V2SQ(v_)        ((struct seqvar_t *)(v_))

/* flags args */
enum {
        AF_STRICT       = 0x001,
        AF_RIGHT        = 0x002,
};

static void
array_resize(Object *array, int n_items)
{
        struct arrayvar_t *va = V2ARR(array);
        size_t new_size = va->alloc_size;
        size_t needsize = n_items * sizeof(Object *);

        if (needsize == 0) {
                /* 1-element size, just so we don't have aNULL .items */
                new_size = sizeof(Object *);
                goto resize;
        }

        /* 0 times X is still 0, would spinlock algorithm below */
        if (new_size == 0)
                new_size = sizeof(Object *);

        /*
         * Similar to our hash table algorithm, except we don't need to
         * worry about collisions, so alpha=.75 is fine.  This causes
         * amortization so that we aren't resizing all the time.
         */
        while (((new_size * 3) / 4) <= needsize)
                new_size *= 2;

        if (new_size != va->alloc_size)
                goto resize;

        /* maybe shrink, do so if <50% */
        while ((new_size / 4) > needsize)
                new_size /= 4;

        if (new_size == va->alloc_size)
                return;

resize:
        bug_on(needsize > new_size);
        va->alloc_size = new_size;
        va->items = erealloc(va->items, new_size);
}

/**
 * array_getitem - seq_methods_t .getitem callback
 *
 * Given extern linkage since some internal code needs it
 */
Object *
array_getitem(Object *array, size_t idx)
{
        struct arrayvar_t *va = V2ARR(array);

        bug_on(!va || !va->items);
        bug_on(idx >= seqvar_size(array));
        VAR_INCR_REF(va->items[idx]);
        return va->items[idx];
}

/**
 * like array_getitem, but do not consume reference
 */
Object *
array_borrowitem(Object *array, size_t idx)
{
        Object *ret = array_getitem(array, idx);
        if (ret)
                VAR_DECR_REF(ret);
        return ret;
}

/**
 * array_reverse - Reverse the order of an array
 */
void
array_reverse(Object *array)
{
        Object **low = array_get_data(array);
        Object **high = &low[seqvar_size(array) - 1];
        while (low < high) {
                Object *tmp = *high;
                *high = *low;
                *low = tmp;
                high--;
                low++;
        }
}

static enum result_t
array_extend_one_item(Object *item, void *data)
{
        Object *array = (Object *)data;
        array_append(array, item);
        return RES_OK;
}

/**
 * array_extend - CAPI version of "array.extend(seq);"
 */
enum result_t
array_extend(Object *array, Object *seq)
{
        bug_on(!array || !seq);
        bug_on(!isvar_array(array));
        if (isvar_array(seq)) {
                /* good, we can try to be fast */
                return array_insert_chunk(
                                array, seqvar_size(array),
                                array_get_data(seq), seqvar_size(seq));
        }

        return var_traverse(seq, array_extend_one_item,
                            (void *)array, "extend");
}

enum result_t
array_insert_chunk(Object *array, int at,
                   Object **children, size_t n_items)
{
        struct arrayvar_t *h = V2ARR(array);
        size_t i, j, size = seqvar_size(array);

        if (h->lock) {
                err_locked();
                return RES_ERROR;
        }

        array_resize(array, size + n_items);

        if (size > at) {
                Object **src = &h->items[at];
                Object **dst = &h->items[at + n_items];
                size_t movsize = (size - at) * sizeof(Object *);
                memmove(dst, src, movsize);
        }

        j = at;
        for (i = 0; i < n_items; i++) {
                bug_on(j >= size + n_items);
                VAR_INCR_REF(children[i]);
                h->items[j++] = children[i];
        }

        seqvar_set_size(array, size + n_items);
        return RES_OK;
}

/**
 * array_delete_chunk - Delete a section of an array and collapse it down
 * @array: Array to delete from
 * @at: Start position in array
 * @n_items: Number of items to remove
 *
 * Return: RES_OK or RES_ERROR
 *
 * The statement
 *        array_delete_chunk(array, at, n_items);
 *
 * is functionally equivalent to, but faster than
 *        while (n_items--)
 *                array_setitem(array, at, NULL);
 */
enum result_t
array_delete_chunk(Object *array, size_t at, size_t n_items)
{
        struct arrayvar_t *h = V2ARR(array);
        ssize_t i, size = seqvar_size(array);
        ssize_t movsize;

        bug_on(!isvar_array(array));

        if (at >= size)
                return RES_OK;
        if (size - at < n_items)
                n_items = size - at;

        for (i = at; i < at + n_items; i++)
                VAR_DECR_REF(h->items[i]);

        movsize = (size - (at + n_items)) * sizeof(Object *);
        if (movsize > 0)
                memmove(&h->items[at], &h->items[at + n_items], movsize);

        seqvar_set_size(array, size - n_items);
        array_resize(array, size - n_items);
        return RES_OK;
}

/* comparisons, helpers to array_getslice */
static bool slice_cmp_lt(ssize_t a, ssize_t b) { return a < b; }
static bool slice_cmp_gt(ssize_t a, ssize_t b) { return a > b; }

Object *
array_getslice(Object *obj, ssize_t start, ssize_t stop, ssize_t step)
{
        Object *ret, **src;
        bool (*cmp)(ssize_t, ssize_t);
        size_t n;

        bug_on(!isvar_array(obj));

        ret = arrayvar_new(0);

        n = seqvar_size(obj);
        if (!n)
                return ret;

        if (start == stop)
                return ret;

        cmp = start < stop ? slice_cmp_lt : slice_cmp_gt;
        src = array_get_data(obj);

        while (cmp(start, stop)) {
                array_append(ret, src[start]);
                start += step;
        }
        return ret;
}

static Object **
slice_src(Object *x)
{
        if (isvar_array(x)) {
                return array_get_data(x);
        } else if (isvar_tuple(x)) {
                return tuple_get_data(x);
        } else {
                err_setstr(TypeError,
                           "Cannot set list slice from type %s",
                           typestr(x));
                return NULL;
        }
}

static enum result_t
array_setslice_1step(Object *obj, ssize_t start,
                     ssize_t stop, ssize_t step, Object *val)
{
        Object **src, **dst;
        ssize_t nslc, nsrc, ndiff, i, k;

        bug_on(!isvar_array(obj));

        dst = array_get_data(obj);
        src = slice_src(val);
        if (!src)
                return RES_ERROR;

        bug_on(!isvar_seq(val));

        if (step < 0) {
                ssize_t tmp = stop + 1;
                stop = start + 1;
                start = tmp;
                step = -step;
        }

        nslc = stop - start;
        /* could happend if [length(obj):] */
        if (nslc < 0)
                nslc = 0;
        nsrc = seqvar_size(val);
        ndiff = nsrc - nslc;
        k = ndiff >= 0 ? nslc : nsrc;
        for (i = 0; i < k; i++) {
                VAR_DECR_REF(dst[i + start]);
                dst[i + start] = VAR_NEW_REF(src[i]);
        }
        if (ndiff > 0) {
                array_insert_chunk(obj, start + k,
                                   &src[k], ndiff);
        } else if (ndiff < 0) {
                array_delete_chunk(obj, start + k, -ndiff);
        }

        return RES_OK;
}

static enum result_t
array_setslice(Object *obj, ssize_t start,
               ssize_t stop, ssize_t step, Object *val)
{
        size_t selfsize;

        bug_on(!isvar_array(obj));

        selfsize = seqvar_size(obj);
        if (step == 1 || step == -1) {
                if (val) {
                        return array_setslice_1step(obj, start,
                                                    stop, step, val);
                } else {
                        if (step == -1) {
                                ssize_t tmp = stop + 1;
                                stop = start + 1;
                                start = tmp;
                                step = -step;
                        }
                        array_delete_chunk(obj, start, stop - start);
                        return RES_OK;
                }
        }

        if (!val) {
                /* delete slice */
                if (step < 0) {
                        size_t slclen = var_slice_size(start, stop, step);
                        stop = start + 1;
                        start = stop - 1 + step * (slclen - 1);
                        step = -step;
                }
                bug_on(start < 0 || stop < 0);
                if (stop > selfsize)
                        stop = selfsize;

                /*
                 * XXX REVISIT: Lots of memmoves, probably lots of reallocs.
                 * Quicker to create a new Object array and put the inverse
                 * of slice into new one.  See floats.c for ex.
                 */
                while (start < stop) {
                        array_delete_chunk(obj, start, 1);
                        start += step - 1;
                        stop--;
                }
                return RES_OK;
        } else {
                /* insert/add slice */
                Object **dst, **src;
                ssize_t slclen, i;

                if (stop >= selfsize)
                        stop = selfsize;

                dst = array_get_data(obj);
                if ((src = slice_src(val)) == NULL)
                        return RES_ERROR;

                bug_on(!isvar_seq(val));

                slclen = var_slice_size(start, stop, step);
                if (start >= selfsize || slclen != seqvar_size(val)) {
                        err_setstr(ValueError,
                                   "Cannot extend slice for step=%d",
                                   step);
                        return RES_ERROR;
                }

                for (i = 0; i < slclen; start += step, i++) {
                        bug_on(step < 0 && start <= stop);
                        bug_on(step > 0 && start >= stop);
                        VAR_DECR_REF(dst[start]);
                        VAR_INCR_REF(src[i]);
                        dst[start] = src[i];
                }

                return RES_OK;
        }
}

/* helper to array_sort */
static int
array_sort_cmp(const void *a, const void *b)
{
        int cmpres;
        enum result_t status;

        if (err_occurred())
                return 0;

        status = var_compare(*(Object **)a, *(Object **)b, &cmpres);
        if (status == RES_ERROR)
                return 0;
        return cmpres;
}

/* seq_methods_t .sort callback */
static enum result_t
array_sort(Object *array)
{
        struct arrayvar_t *a = V2ARR(array);
        if (seqvar_size(array) < 2)
                return RES_OK;
        bug_on(!a->items);
        qsort(a->items, seqvar_size(array),
              sizeof(Object *), array_sort_cmp);
        return err_occurred() ? RES_ERROR : RES_OK;
}

/**
 * array_setitem - Callback for sequence .setitem method
 * @array: Array to set an item in.
 * @i:     Index into the array to set the item
 * @child: New item to set into @array. If NULL, delete and shift
 *
 * Has extern linkage since some internal code needs it.
 */
enum result_t
array_setitem(Object *array, size_t i, Object *child)
{
        struct arrayvar_t *va = V2ARR(array);
        bug_on(!isvar_array(array) && !isvar_tuple(array));

        bug_on(i >= seqvar_size(array));

        if (child) {
                /* delete old entry */
                bug_on(va->items[i] == NULL);
                VAR_DECR_REF(va->items[i]);

                va->items[i] = VAR_NEW_REF(child);
        } else {
                return array_delete_chunk(array, i, 1);
        }
        return RES_OK;
}

static enum result_t
array_hasitem(Object *array, Object *item, bool *result)
{
        size_t i, n;
        Object **data;

        bug_on(!isvar_array(array) && !isvar_tuple(array));
        n = seqvar_size(array);
        data = array_get_data(array);

        for (i = 0; i < n; i++) {
                bool matches;
                if (var_matches(data[i], item, &matches) == RES_ERROR)
                        return RES_ERROR;
                else if (matches) {
                        *result = true;
                        return RES_OK;
                }
        }
        *result = false;
        return RES_OK;
}

/**
 * array_append - Append an item to the tail of an array
 * @array: Array to append to
 * @child: Item to append to array WARNING!! DO NOT let @child be NULL.
 *
 * Has extern linkage since some internal code needs it.
 */
enum result_t
array_append(Object *array, Object *child)
{
        return array_insert_chunk(array, seqvar_size(array), &child, 1);
}

static Object *
arrayvar_new_common(int n_items, Object **src, bool consume)
{
        int i;
        Object *array = var_new(&ArrayType);
        struct arrayvar_t *va = V2ARR(array);
        va->alloc_size = 0;
        va->items = NULL;

        bug_on(consume && src == NULL);

        array_resize(array, n_items);
        seqvar_set_size(array, n_items);
        for (i = 0; i < n_items; i++) {
                Object *item = src ? src[i] : NullVar;
                /* effectively the same thing as consume */
                if (!consume)
                        VAR_INCR_REF(item);
                va->items[i] = item;
        }
        return array;
}

/**
 * arrayvar_new - Create a new array of size @n_items
 *
 * Return: new array.  Each slot is filled with NullVar.
 */
Object *
arrayvar_new(int n_items)
{
        return arrayvar_new_common(n_items, NULL, false);
}

/**
 * arrayvar_from_stack - Create a new array from the stack
 * @items: Pointer into the stack.  It doesn't have to be *the* stack,
 *         but the name implies that this array of pointers will be
 *         copied into a new array.
 * @n_items: Number of @items to add
 * @consume: True to consume references to @items.
 */
Object *
arrayvar_from_stack(Object **items, int n_items, bool consume)
{
        return arrayvar_new_common(n_items, items, consume);
}

/*
 * XXX REVISIT Improvement suggestion.  All the array_indexof*() functions
 * could have the same first three args (arr, item, result,...) and pass
 * them to the helper function below (also with the same first three args),
 * thereby reducing the C stack noodling.
 */

static enum result_t
array_indexof_(Object *arr, Object *item,
               size_t start, ssize_t stop,
               unsigned int flags, ssize_t *result)
{
        Object **data;
        ssize_t i, n;
        bool strict = !!(flags & AF_STRICT);

        bug_on(!isvar_array(arr));

        n = seqvar_size(arr);
        if (n == 0 || stop == start)
                goto notfound;

        data = array_get_data(arr);

        if (!(flags & AF_RIGHT)) {
                bug_on(stop < start);
                if (start >= n)
                        goto notfound;
                if (stop > n)
                        stop = n;
                for (i = start; i < stop; i++) {
                        bool matches;
                        if (strict && item->v_type != data[i]->v_type)
                                continue;

                        if (var_matches(item, data[i], &matches) == RES_ERROR)
                                return RES_ERROR;
                        if (matches) {
                                *result = i;
                                return RES_OK;
                        }
                }
                goto notfound;
        } else {
                if (start >= n)
                        start = n-1;
                if (stop < 0)
                        stop = -1;
                for (i = start; i > stop; i--) {
                        bool matches;
                        if (strict && item->v_type != data[i]->v_type)
                                continue;
                        if (var_matches(item, data[i], &matches) == RES_ERROR)
                                return RES_ERROR;
                        if (matches) {
                                *result = i;
                                return RES_OK;
                        }
                }
                goto notfound;
        }

notfound:
        *result = (ssize_t)-1;
        return RES_OK;
}

/**
 * array_indexof - Get index of @item in @arr
 * @arr: Array
 * @item: item to get index of
 * @result: index in @arr if found, -1 if not
 *
 * Return: RES_OK or RES_ERROR.  If RES_ERROR, @result is unreliable.
 *
 * This checks whether item **matches** anything in the array; it isn't
 * a pointer comparison.  It also matches for 1.0 == 1.
 */
enum result_t
array_indexof(Object *arr, Object *item, ssize_t *result)
{
        bug_on(!isvar_array(arr));
        return array_indexof_(arr, item, 0, seqvar_size(arr), 0, result);
}

enum result_t
array_indexof_from(Object *arr, Object *item, size_t start, ssize_t *result)
{
        bug_on(!isvar_array(arr));
        return array_indexof_(arr, item, start, seqvar_size(arr), 0, result);
}

/**
 * array_rindexof - Like array_indexof, but from the top going backwards
 */
enum result_t
array_rindexof(Object *arr, Object *item, ssize_t *result)
{
        bug_on(!isvar_array(arr));
        return array_indexof_(arr, item, seqvar_size(arr)-1, -1,
                              AF_RIGHT, result);
}

/**
 * array_indexof_strict - Like array_indexof, but do not match numbers of
 *                        different types, IE: 1.0 != 1 != 1.0+0j
 *
 * Thus far, this is only needed for putting together .rodata lists, see
 * where used in assembler.c.  Most UAPI stuff considers numbers of
 * different types to possibly match.
 */
enum result_t
array_indexof_strict(Object *arr, Object *item, ssize_t *result)
{
        return array_indexof_(arr, item, 0, seqvar_size(arr),
                              AF_STRICT, result);
}

/* type_t .reset callback */
static void
array_reset(Object *a)
{
        if (V2ARR(a)->items) {
                int i;
                Object **data = array_get_data(a);
                for (i = 0; i < seqvar_size(a); i++) {
                        VAR_DECR_REF(data[i]);
                }
                efree(V2ARR(a)->items);
        }
}

/* type_t .cmp callback */
static enum result_t
array_cmp(Object *a, Object *b, int *res)
{
        static long recursion = 0;
        int i, n;
        enum result_t status;
        Object **aitems, **bitems;

        bug_on(!isvar_array(a));
        if (!isvar_array(b)) {
                if (hasvar_len(b))
                        *res = (int)(seqvar_size(a) - seqvar_size(b));
                else
                        *res = 1;
                return RES_OK;
        }

        aitems = V2ARR(a)->items;
        bitems = V2ARR(b)->items;
        n = seqvar_size(a);
        if (n > seqvar_size(b))
                n = seqvar_size(b);

        bug_on(!aitems || !bitems);

        if (recursion >= RECURSION_MAX) {
                err_setstr(RecursionError, "Recurion limit reached");
                return RES_ERROR;
        }
        recursion++;

        status = RES_OK;
        for (i = 0; i < n; i++) {
                status = var_compare(aitems[i], bitems[i], res);
                if (status == RES_ERROR || *res != 0)
                        break;
        }

        recursion--;

        if (status == RES_OK && i == n)
                *res = seqvar_size(a) - seqvar_size(b);

        return status;
}

static enum result_t
array_cmpeq(Object *a, Object *b, bool *result)
{
        static long recursion = 0;

        size_t i, n;
        Object **aitems, **bitems;

        bug_on(!isvar_array(a));
        bug_on(!isvar_array(b));

        n = seqvar_size(a);
        if (n != seqvar_size(b)) {
                *result = false;
                return RES_OK;
        }

        aitems = array_get_data(a);
        bitems = array_get_data(b);
        bug_on(!aitems || !bitems);

        *result = true;

        if (recursion >= RECURSION_MAX) {
                err_setstr(RecursionError, "Recursion limit reached");
                return RES_ERROR;
        }
        recursion++;

        for (i = 0; i < n; i++) {
                bool matches;
                enum result_t res;

                res = var_matches(aitems[i], bitems[i], &matches);
                if (res == RES_ERROR) {
                        recursion--;
                        return RES_ERROR;
                }
                if (!matches) {
                        *result = false;
                        break;
                }
        }

        recursion--;
        return RES_OK;
}

static bool
array_cmpz(Object *arr)
{
        return seqvar_size(arr) == 0;
}

/* implement concatenation of a + b */
static Object *
array_cat(Object *a, Object *b)
{
        size_t size_a, size_b, i;
        Object **ppa, **ppb, **ppc, *c;

        if (!b)
                return arrayvar_new(0);

        size_a = seqvar_size(a);
        size_b = seqvar_size(b);
        ppa = V2ARR(a)->items;
        ppb = V2ARR(b)->items;
        c = arrayvar_new_common(size_a + size_b, NULL, false);
        ppc = V2ARR(c)->items;
        for (i = 0; i < size_a; i++) {
                VAR_DECR_REF(ppc[i]);
                VAR_INCR_REF(ppa[i]);
                ppc[i] = ppa[i];
        }

        for (i = 0; i < size_b; i++) {
                VAR_DECR_REF(ppc[i+size_a]);
                VAR_INCR_REF(ppb[i]);
                ppc[i + size_a] = ppb[i];
        }

        return c;
}

/* type_t .str callbacks for array and tuple */
static Object *
array_str(Object *t)
{
        struct string_writer_t wr;
        Object *ret;
        size_t i, n;

        if (V2ARR(t)->lock)
                return VAR_NEW_REF(STRCONST_ID(locked_array_str));
        V2ARR(t)->lock = true;

        n = seqvar_size(t);

        string_writer_init(&wr);
        string_writer_append(&wr, '[');

        for (i = 0; i < n; i++) {
                Object *item;
                if (i > 0)
                        string_writer_appends(&wr, ", ");
                item = var_str(V2ARR(t)->items[i]);
                string_writer_append_strobj(&wr, item);
                VAR_DECR_REF(item);
        }

        string_writer_append(&wr, ']');
        ret = stringvar_from_writer(&wr);

        V2ARR(t)->lock = false;
        return ret;
}

/* implement 'x.append(y)' */
static Object *
do_array_append(Frame *fr)
{
        Object *self, *arg;

        if (vm_getargs(fr, "<[]>[<*>!]{!}:append", &self, &arg)
                       == RES_ERROR) {
                return ErrorVar;
        }

        array_append(self, arg);
        return NULL;
}

/* implement 'x.copy()' */
static Object *
do_array_copy(Frame *fr)
{
        Object *self;
        if (vm_getargs(fr, "<[]>[!]{!}:copy", &self) == RES_ERROR)
                return ErrorVar;
        return array_getslice(self, 0, seqvar_size(self), 1);
}

static Object *
array_getprop_length(Object *self)
{
        bug_on(!isvar_array(self));
        return intvar_new(seqvar_size(self));
}

/*
 * array.allocated() - Return number of actual slots available in the
 *                     array's memory.
 * This should always return a value greater than or equal to the return
 * value of array.len().  This is used for debugging the efficiency of
 * array_resize() above.  We don't want to trigger too many calls
 * to realloc(), but we don't want to have a ton of wasted real-estate
 * in RAM.
 */
static Object *
do_array_allocated(Frame *fr)
{
        Object *self;
        if (vm_getargs(fr, "<[]>[!]{!}:allocated", &self) == RES_ERROR)
                return ErrorVar;
        return intvar_new(V2ARR(self)->alloc_size
                          / sizeof(Object *));
}

static Object *
do_array_clear(Frame *fr)
{
        Object *self;
        if (vm_getargs(fr, "<[]>[!]{!}:clear", &self) == RES_ERROR)
                return ErrorVar;
        if (array_delete_chunk(self, 0, seqvar_size(self)) != RES_OK)
                return ErrorVar;
        return NULL;
}

static Object *
do_array_extend(Frame *fr)
{
        Object *arg, *self;

        if (vm_getargs(fr, "<[]>[<*>!]{!}:extend", &self, &arg)
            == RES_ERROR) {
                return ErrorVar;
        }

        return array_extend(self, arg) == RES_OK ? NULL : ErrorVar;
}

static Object *
do_array_remove(Frame *fr)
{
        Object *arg, *self, **data;
        int i, n;

        if (vm_getargs(fr, "<[]>[<*>!]{!}:remove", &self, &arg)
            == RES_ERROR) {
                return ErrorVar;
        }

        data = array_get_data(self);
        n = seqvar_size(self);
        for (i = 0; i < n; i++) {
                bool matches;
                enum result_t res;

                res = var_matches(data[i], arg, &matches);
                if (res == RES_ERROR)
                        return ErrorVar;

                if (matches) {
                        if (array_delete_chunk(self, i, 1) != RES_OK) {
                                bug_on(!err_occurred());
                                return ErrorVar;
                        }
                        return NULL;
                }
        }
        err_setstr(ValueError, "item not in list");
        return ErrorVar;
}

static Object *
do_array_pop(Frame *fr)
{
        Object *self;
        Object *ret;
        ssize_t at;

        at = 0;
        if (vm_getargs(fr, "<[]>[|z!]{!}:pop", &self, &at)
            == RES_ERROR) {
                return ErrorVar;
        }

        if (var_index_capi(seqvar_size(self), &at, NULL, ERRH_EXCEPTION)
            == RES_ERROR) {
                return ErrorVar;
        }

        if (at < 0 || at >= seqvar_size(self)) {
                err_setstr(RangeError, "index out of bounds");
                return ErrorVar;
        }
        if ((ret = array_getitem(self, at)) == ErrorVar)
                return ErrorVar;
        if (array_delete_chunk(self, at, 1) == RES_ERROR)
                return ErrorVar;

        return ret;
}

static Object *
do_array_insert(Frame *fr)
{
        Object *valarg, *self;
        ssize_t at;

        if (vm_getargs(fr, "<[]>[z<*>!]{!}:insert", &self, &at, &valarg)
            == RES_ERROR) {
                return ErrorVar;
        }

        if (at > seqvar_size(self)) {
                /*
                 * XXX REVISIT: Here I'm doing what Python does, quietly
                 * change the argument instead of throw an error.  I'm
                 * not so sure I like that.
                 */
                at = seqvar_size(self);
        }

        if (array_insert_chunk(self, at, &valarg, 1) == RES_ERROR)
                return ErrorVar;
        return NULL;
}

static Object *
do_array_index(Frame *fr)
{
        Object *self, *xarg;
        ssize_t start, stop, i, n;

        self = vm_get_arg(fr, 0);
        if (arg_type_check(self, &ArrayType) == RES_ERROR)
                return ErrorVar;

        n = seqvar_size(self);
        start = 0;
        stop = n;

        if (vm_getargs(fr, ".[<*>|zz!]:index", &xarg, &start, &stop)
            == RES_ERROR) {
                return ErrorVar;
        }

        if (n == 0)
                goto notfound;

        if (start < 0)
                start += n;
        if (start < 0)
                start = 0;
        if (stop < 0)
                stop += n;

        if (stop < start)
                goto notfound;

        if (array_indexof_(self, xarg, start, stop, 0, &i) == RES_ERROR)
                return ErrorVar;
        if (i < 0)
                goto notfound;

        return intvar_new(i);

notfound:
        err_setstr(ValueError, "item not in list");
        return ErrorVar;
}

static Object *
do_array_count(Frame *fr)
{
        Object *self, *xarg, **data;
        int i, n, count;

        if (vm_getargs(fr, "<[]>[<*>!]{!}:count", &self, &xarg)
            == RES_ERROR) {
                return ErrorVar;
        }

        n = seqvar_size(self);
        data = array_get_data(self);
        count = 0;
        for (i = 0; i < n; i++) {
                bool matches;
                if (var_matches(xarg, data[i], &matches) == RES_ERROR)
                        return ErrorVar;
                else if (matches)
                        count++;
        }
        return intvar_new(count);
}

static Object *
do_array_reverse(Frame *fr)
{
        Object *self;
        if (vm_getargs(fr, "<[]>[!]{!}:reverse", &self) == RES_ERROR)
                return ErrorVar;

        array_reverse(self);
        return NULL;
}

static enum result_t
array_create_append_one(Object *item, void *data)
{
        array_append((Object *)data, item);
        return RES_OK;
}

static Object *
array_create(Frame *fr)
{
        Object *arg, *ret;

        arg = NULL;
        if (vm_getargs(fr, "[|<*>!]{!}:list", &arg) == RES_ERROR)
                return ErrorVar;

        ret = arrayvar_new(0);
        if (!arg)
                return ret;

        if (var_traverse(arg, array_create_append_one,
                         (void *)ret, "list") == RES_ERROR) {
                VAR_DECR_REF(ret);
                ret = ErrorVar;
        }

        return ret;
}

/*
 *              Iterator methods
 */

struct array_iterator_t {
        Object base;
        Object *target;
        size_t i;
};

#define O2AIT(o)        ((struct array_iterator_t *)(o))

static Object *
array_iter_next(Object *it)
{
        struct array_iterator_t *ait = O2AIT(it);
        if (!ait->target) {
                return NULL;
        } else if (ait->i < seqvar_size(ait->target)) {
                Object **data = array_get_data(ait->target);
                Object *k = data[ait->i++];
                return VAR_NEW_REF(k);
        } else {
                VAR_DECR_REF(ait->target);
                ait->target = NULL;
                return NULL;
        }
}

static void
array_iter_reset(Object *it)
{
        struct array_iterator_t *ait = O2AIT(it);
        if (ait->target)
                VAR_DECR_REF(ait->target);
        ait->target = NULL;
}

struct type_t ArrayIterType = {
        .name = "list_iterator",
        .reset = array_iter_reset,
        .size = sizeof(struct array_iterator_t),
        .iter_next = array_iter_next,
};

static Object *
array_get_iter(Object *arr)
{
        Object *ret = var_new(&ArrayIterType);
        O2AIT(ret)->target = VAR_NEW_REF(arr);
        O2AIT(ret)->i = 0;
        return ret;
}

static const struct type_method_t array_cb_methods[] = {
        {"allocated",  do_array_allocated},
        {"append",     do_array_append},
        {"clear",      do_array_clear},
        {"copy",       do_array_copy},
        {"count",      do_array_count},
        {"extend",     do_array_extend},
        {"index",      do_array_index},
        {"insert",     do_array_insert},
        {"pop",        do_array_pop},
        {"remove",     do_array_remove},
        {"reverse",    do_array_reverse},
        /* TODO: sort */
        {NULL, NULL},
};

static const struct operator_methods_t array_op_methods = {
        .add            = array_cat,
};

static const struct seq_methods_t array_seq_methods = {
        .getitem        = array_getitem,
        .setitem        = array_setitem,
        .hasitem        = array_hasitem,
        .getslice       = array_getslice,
        .setslice       = array_setslice,
        .cat            = array_cat,
        .sort           = array_sort,
};

static const struct type_prop_t array_prop_getsets[] = {
        { .name = "length", .getprop = array_getprop_length, .setprop = NULL },
        { .name = NULL },
};

struct type_t ArrayType = {
        .flags = 0,
        .name = "list",
        .opm = &array_op_methods,
        .cbm = array_cb_methods,
        .mpm = NULL,
        .sqm = &array_seq_methods,
        .size = sizeof(struct arrayvar_t),
        .str = array_str,
        .cmp = array_cmp,
        .cmpz = array_cmpz,
        .cmpeq = array_cmpeq,
        .reset = array_reset,
        .prop_getsets = array_prop_getsets,
        .create = array_create,
        .hash = NULL,
        .get_iter = array_get_iter,
};
