/*
 * strto.c - String to something something code
 */
#include <evilcandy/evc_ctype.h>
#include <evilcandy/ewrappers.h>
#include <evilcandy/strto.h>
#include <evilcandy/string_reader.h>
#include <evilcandy/enums.h>
#include <evilcandy/debug.h>
#include <lib/buffer.h>
#include <lib/helpers.h>

#include <stdlib.h>
#include <stdbool.h>
#include <errno.h>
#include <ctype.h>
#include <math.h> /* yuck */

/**
 * evc_strtod - EvilCandy wrapper to stdlib's strtod
 * @s:          Input string
 * @endptr:     NULL or pointer to store end position
 * @d:          Result
 *
 * Return: RES_ERROR or RES_OK.  No exception will be set.
 */
enum result_t
evc_strtod(const char *s, char **endptr, double *d)
{
        char *ep2;

        errno = 0;
        *d = strtod(s, &ep2);
        if (ep2 == s)
                return RES_ERROR;

        if (errno == ERANGE) {
                /* error if overflow, ok if underflow */
                int fpclass;
                fpclass = fpclassify(*d);
                if (fpclass != FP_SUBNORMAL && fpclass != FP_ZERO)
                        return RES_ERROR;
                errno = 0;
        }

        if (endptr)
                *endptr = ep2;
        return RES_OK;
}

/**
 * evc_strtol - EvilCandy wrapper to stdlib's strtoll.
 * @s:          Input string
 * @endptr:     NULL or pointer to store end position
 * @v:          Result
 *
 * If the expression is positive but it sets the 64th bit, it will not
 * be regarded as an error; instead it will become a negative number,
 * the two's-complement value of its final bitfield.  This will slide over
 * leading whitespace but not trailing whitespace.
 *
 * Return: RES_ERROR or RES_OK.  No exception will be set.
 *
 * Errors: If return value is RES_ERROR, errno will be set to ERANGE if
 * there is an overflow error and EINVAL if its leading characters cannot
 * be interpreted as a number.
 */
enum result_t
evc_strtol(const char *s, char **endptr, int base, long long *v)
{
        static const unsigned long long MAXULL = ~0ull;
        long long sign;
        unsigned long long res;
        const char *header_start, *digit_start;
        unsigned long long maxmult;
        int maxchr;

        s = slide(s, NULL);
        if (*s == '-') {
                sign = -1LL;
                s++;
        } else {
                if (*s == '+')
                        s++;
                sign = 1LL;
        }

        header_start = s;
        if (base == 0) {
                if (s[0] == '0') {
                        if (s[1] == 'x' || s[1] == 'X') {
                                s += 2;
                                base = 16;
                        } else if (s[1] == 'b' || s[1] == 'B') {
                                s += 2;
                                base = 2;
                        } else if (s[1] == 'o' || s[1] == 'O') {
                                s += 2;
                                base = 8;
                        } else {
                                base = 10;
                        }
                } else {
                        base = 10;
                }
        } else if (s[0] == '0') {
                int c;
                switch (base) {
                case 2:
                        c = 'B';
                        break;
                case 8:
                        c = 'O';
                        break;
                case 16:
                        c = 'X';
                        break;
                default:
                        c = 0;
                }

                /* If we have a header, skip it */
                if (c && (s[1] == c || s[1] == ('a' - 'A') + c))
                        s += 2;
        }

        /*
         * XXX REVISIT: Arbitrary divide, yuck!
         * Replace with a per-base look-up table instead.
         */
        maxmult = MAXULL / base;

        digit_start = s;
        if (base <= 10) {
                maxchr = ('0' - 1) + base;
        } else {
                maxchr = ('A' - 11) + base;
        }
        res = 0LL;
        for (;;) {
                int c = toupper((int)*s);
                if (!c || c > maxchr)
                        break;
                if (isdigit(c))
                        c -= '0';
                else if (isalpha(c))
                        c -= ('A' - 10);
                else
                        break;
                if (maxmult < res)
                        goto range_error;
                res *= base;
                if (MAXULL - c < res)
                        goto range_error;
                res += c;
                s++;
        }

        if (s == digit_start) {
                /* back up and stop at "header" "0...", if we have it */
                if (digit_start == header_start)
                        goto malformed_error;
                bug_on(header_start[0] != '0');
                if (endptr)
                        *endptr = (char *)(header_start + 1);
                *v = 0LL;
                return RES_OK;
        }

        *v = (long long)(sign < 0 ? 0ULL - res : res);
        if (endptr)
                *endptr = (char *)s;
        return RES_OK;

range_error:
        errno = ERANGE;
        return RES_ERROR;

malformed_error:
        errno = EINVAL;
        return RES_ERROR;
}


/*
 * CLEANUP FIXME: This should be the end of the file.
 * string_leading_ascii() should be in string.c, and there should be a bytes
 * counterpart bytes_leading_ascii() in bytes.c.  string_tod and string_toll
 * are only called from EvilCandy's integer() and float() constructors in
 * integer.c and float.c, so move those to those files.
 */

/*
 * TODO: Support bytes as well.  Needs work; to generalize it I would need
 * var_getitem(), but currently the string-only string_ord() is much faster.
 */
static char *
string_leading_ascii(Object *str)
{
        size_t i, len;
        struct buffer_t b;

        len = seqvar_size(str);
        buffer_init(&b);
        for (i = 0; i < len; i++) {
                long c = string_ord(str, i);

                /* Do not allow embedded nulchars */
                if (!c)
                        goto err;

                /*
                 * Allow sliding over non-ASCII whitespace.  ctype.c currently
                 * only bothers with ASCII, but that may change in the future.
                 * Since we only care about number conversion, convert any
                 * whitespace into ASCII ' '.
                 *
                 * TODO: Allow conversion of non-ASCII Unicode numbers to
                 * whitespace.  ctype.c might support that in the future too.
                 *
                 * TODO: Skip over underscore visual separators if they are in
                 * a valid location (both before and after a digit).
                 */
                if (evc_isspace(c))
                        buffer_putc(&b, ' ');
                else if (c > 127)
                        break;
                else
                        buffer_putc(&b, c);
        }

        if (i == 0)
                goto err;
        return buffer_trim(&b);

err:
        buffer_free(&b);
        return NULL;
}

/**
 * string_tod - Like evc_strtod, but for string objects
 * @str: String object expressing floating point value
 * @pos: Output.  This may not be NULL.  It will store the final
 *        position as well.
 * @result: Result
 *
 * Return: RES_ERROR or RES_OK.  No exception will be set.
 *
 * This interprets only the leading ASCII or whitespace characters.
 * If any non-ASCII Unicode characters exist, the @pos output will point
 * to no later than the first non-ASCII and non-whitespace character.
 * Any embedded nulchars in these leading characters is considered an
 * error.
 *
 * As an output, @pos will point to the first non-whitespace character
 * after the interpreted floating-point number, or to the end of the
 * string if no additional characters exist.
 */
enum result_t
string_tod(Object *str, size_t *pos, double *reslt)
{
        double d;
        char *endptr, *buf, *s;

        buf = s = string_leading_ascii(str);
        if (!s)
                return RES_ERROR;
        s = slide(s, NULL);
        if (evc_strtod(s, &endptr, &d) == RES_ERROR)
                goto err_free_buf;
        *reslt = d;
        *pos = (size_t)(slide(endptr, NULL) - buf);
        efree(buf);
        return RES_OK;

err_free_buf:
        efree(buf);
        return RES_ERROR;
}

enum result_t
string_toll(Object *str, int base, size_t *pos, long long *reslt)
{
        char *endptr, *buf, *s;

        buf = s = string_leading_ascii(str);
        if (!s)
                return RES_ERROR;
        errno = 0;
        s = slide(s, NULL);
        if (evc_strtol(s, &endptr, base, reslt) == RES_ERROR)
                goto err_free_buf;
        *pos = (size_t)(slide(endptr, NULL) - buf);
        efree(buf);
        return RES_OK;

err_free_buf:
        efree(buf);
        return RES_ERROR;
}

