/*
 * strto.c - String to something something code
 */
#include <evilcandy/evc_ctype.h>
#include <evilcandy/ewrappers.h>
#include <evilcandy/strto.h>
#include <evilcandy/enums.h>
#include <evilcandy/debug.h>
#include <evilcandy/types/string.h>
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

