/*
 * string_writer.c - Similar to buffer.c, but specifically for Unicode.
 *
 * Using buffer.c's binary API would be too verbose for writing strings,
 * so this exists independently.
 */
#include <evilcandy/string_writer.h>
#include <evilcandy/debug.h>
#include <evilcandy/err.h>
#include <evilcandy/ewrappers.h>
#include <lib/helpers.h>
#include <string.h>

/*
 * FIXME: move EVC_UNICODE_WIDTH to evilcandy/enums.h
 * so I don't have to include this internal header here.
 */
#include <internal/types/string.h>

/*
 * string_writer_init - Initialize a string writer.
 * @wr: Writer to initialize
 */
void
string_writer_init(struct string_writer_t *wr)
{
        wr->pts = NULL;
        wr->idx = wr->n_alloc = 0;
}

/**
 * string_writer_get_ascii - fill leading characters of @buf into
 *                      @wr if they are ASCII.
 * @wr: String writer to fill
 * @buf: Buffer to get characters from
 * @max: Size of buf.
 *
 * Return: Number of leading characters in @buf that have been processed
 */
size_t
string_writer_get_ascii(struct string_writer_t *wr,
                        const void *buf, size_t max)
{
        size_t n_ascii;
        const unsigned char *u8, *end;

        n_ascii = mem_find_nonascii(buf, max);
        if (!n_ascii)
                return 0;

        u8 = buf;
        end = u8 + n_ascii;
        while (u8 < end) {
                string_writer_append(wr, *u8 & 0xff);
                u8++;
        }

        return n_ascii;
}

/**
 * string_writer_append - Append a Unicode point
 * @wr: Writer to append to
 * @c:  Unicode point, from 0 <= c <= 0x10ffff
 */
void
string_writer_append(struct string_writer_t *wr, unsigned long c)
{
        enum { STR_INIT_SIZE = 64 };

        if (wr->idx >= wr->n_alloc) {
                if (!wr->n_alloc) {
                        /* Initial character */
                        bug_on(wr->pts != NULL);
                        wr->n_alloc = STR_INIT_SIZE;
                } else {
                        size_t nr_alloc = wr->n_alloc;
                        /*
                         * Need to grow.
                         *
                         * In most cases we expect not to get here, because the
                         * majority of strings are small, like dictionary keys
                         * or class attribute names.
                         */

                        /*
                         * Make sure below multiplication is meaningful.  We
                         * could have been called AFTER a previous call to
                         * string_writer_get_ascii() but BEFURE
                         * string_writer_finish().
                         */
                        if (nr_alloc < STR_INIT_SIZE)
                                nr_alloc = STR_INIT_SIZE;
                        /*
                         * Multiply by 1.5, not 2: we still have amortization
                         * but not so much trailing space as with x2, which
                         * matters if the string becomes enormous.  We don't
                         * want to overdo it with temporary unused real estate.
                         */
                        nr_alloc = nr_alloc + nr_alloc / 2;

                        /* If new grow size exceeds size_t length, just die */
                        if (nr_alloc < wr->n_alloc)
                                fail("allocation grow size exceeds size_t");
                        wr->n_alloc = nr_alloc;
                        if (wr->n_alloc > SIZE_MAX / EVC_UNICODE_WIDTH)
                                fail("Cannot allocate any more Unicode points");
                }
                wr->pts = erealloc(wr->pts, wr->n_alloc * EVC_UNICODE_WIDTH);
        }

        wr->pts[wr->idx] = c;
        wr->idx++;
}

/**
 * string_writer_appends - Append an ASCII C string.
 * @wr:   Writer to append to
 * @cstr: An ASCII C string.  DO NOT use UTF-8 or Latin1 strings.
 */
void
string_writer_appends(struct string_writer_t *wr, const char *cstr)
{
        while (*cstr != '\0') {
                string_writer_append(wr, (unsigned char)*cstr);
                cstr++;
        }
}

static long
string_writer_getidx(struct string_writer_t *wr, size_t idx)
{
        bug_on(idx >= string_writer_size(wr));
        return wr->pts[idx];
}

/*
 * helper to string_writer_swap, only called if @idx is known
 * to be in range
 */
static void
string_writer_setidx(struct string_writer_t *wr,
                     size_t idx, unsigned long point)
{
        bug_on(idx >= string_writer_size(wr));
        wr->pts[idx] = point;
}

/**
 * string_writer_appendb - Append a Unicode array
 * @wr: Writer to append to
 * @buf: Array of Unicode points
 * @len: Array size of @buf
 */
void
string_writer_appendb(struct string_writer_t *wr,
                      const uint32_t *buf, size_t len)
{
        size_t i;
        for (i = 0; i < len; i++)
                string_writer_append(wr, buf[i]);
}

/**
 * string_writer_swapchars - Swap two characters in string writer.
 * @wr: Writer to swap character in.
 * @apos: position of first character
 * @bpos: position of second character
 *
 * Return: RES_OK if swap occurred, RES_ERROR if apos or bpos are
 *         out of @wr's range.  Use string_writer_size() to check.
 */
enum result_t
string_writer_swapchars(struct string_writer_t *wr, size_t apos, size_t bpos)
{
        long apoint, bpoint;
        size_t size = string_writer_size(wr);
        if (apos >= size || bpos >= size)
                return RES_ERROR;

        bug_on(apos >= string_writer_size(wr) ||
               bpos >= string_writer_size(wr));

        apoint = string_writer_getidx(wr, apos);
        bpoint = string_writer_getidx(wr, bpos);

        string_writer_setidx(wr, apos, bpoint);
        string_writer_setidx(wr, bpos, apoint);
        return RES_OK;
}

/**
 * string_writer_finish - Get the string writer's Unicode array,
 *                        and length.
 * @wr:    String writer to get data from
 * @len:   Variable to store array length.
 *
 * Return: Pointer to a buffer whose array length is @len.  This is
 *         not zero-terminated.  Do not use @wr again unless
 *         you next call string_writer_init().
 */
uint32_t *
string_writer_finish(struct string_writer_t *wr, size_t *len)
{
        *len = wr->idx;
        if (wr->pts == NULL) {
                bug_on(*len != 0);
                return NULL;
        }

        return erealloc(wr->pts, wr->idx * EVC_UNICODE_WIDTH);
}

/**
 * string_writer_destroy - Alternative to string_writer_finish.
 *
 * This frees the Unicode array if anything had been added to it.  It's for
 * use by error handlers when the Unicode array is not to be used after all.
 */
void
string_writer_destroy(struct string_writer_t *wr)
{
        if (wr->pts != NULL)
                efree(wr->pts);
        wr->pts = NULL;
        wr->idx = wr->n_alloc = 0;
}

/*
 * Return array size Unicode points in string writer,
 * in points, not bytes.
 */
size_t
string_writer_size(struct string_writer_t *wr)
{
        return wr->idx;
}

