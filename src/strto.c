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
 * the two's-complement value of its final bitfield.
 *
 * Return: RES_ERROR or RES_OK.  No exception will be set.
 */
enum result_t
evc_strtol(const char *s, char **endptr, int base, long long *v)
{
        char *ep2;
        long long sign;
        unsigned long long res;

        s = slide(s, NULL);
        if (*s == '-') {
                sign = -1LL;
                s++;
        } else {
                if (*s == '+')
                        s++;
                sign = 1LL;
        }

        /*
         * GNU/Linux has no problem parsing '0b', but that's apparently
         * not standard.  So, while we're at it, also allow the very-not-
         * standard '0o' header.
         */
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
                                base = 8;
                        }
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

                if (c && (s[1] == c || s[1] == ('a' - 'A') + c))
                        s += 2;
        }

        errno = 0;
        res = strtoull(s, &ep2, base);
        if (errno || ep2 == s) {
                errno = 0;
                return RES_ERROR;
        }

        *v = (long long)(sign < 0 ? 0ULL - res : res);
        if (endptr)
                *endptr = ep2;
        return RES_OK;
}

/*
 * TODO: Where appropriate, skip '_' underscores.
 */
static ssize_t
string_span_float(const char *s, int *may_be_int, bool interpret_enums)
{
        long c;
        const char *ssave = s;
        size_t n_ival, n_remval;
        bool maybeint = true;

        c = *s++;
        if (c != '+' && c != '-')
                --s;

        if (!c)
                return -1;

        if (c > 0 && interpret_enums) {
                if (!strcmp("inf", s) || !strcmp("INF", s)) {
                        s += 3;
                        maybeint = false;
                        goto done;
                }
                if (!strcmp("nan", s) || !strcmp("INF", s)) {
                        s += 3;
                        maybeint = false;
                        goto done;
                }
        }

        n_ival = 0;
        do {
                c = *s++;
                n_ival++;
        } while (c >= '0' && c <= '9');
        n_ival--;
        if (n_ival == 0 && c < 0)
                return -1;

        n_remval = 0;
        /*
         * TODO: We enforce LC_NUMERIC is "C", so make sure that is set
         * at init time.
         */
        if (c == '.') {
                maybeint = false;
                do {
                        c = *s++;
                        n_remval++;
                } while (c >= '0' && c <= '9');
                n_remval--;
        }
        if (n_ival == 0 && n_remval == 0)
                return -1;

        if (c == 'e' || c == 'E') {
                size_t n_expval;
                const char *exp_start = s;
                maybeint = false;
                c = *s++;
                if (c != '+' && c != '-')
                        --s;

                n_expval = 0;
                do {
                        c = *s++;
                        n_expval++;
                } while (c >= '0' && c <= '9');
                n_expval--;

                /*
                 * For "1.0e+A" the token is "1.0", leaving off at "e+A".
                 * For "1.0e+1" the token is the whole thing.
                 */
                if (n_expval == 0)
                        s = exp_start;
                else
                        maybeint = false;
        }

done:
        if (may_be_int)
                *may_be_int = maybeint;
        if (c >= 0)
                s--;
        return s - ssave;
}

/**
 * strtod_scanonly - Skip past the characters of a valid floating-point
 *                   expression.
 * @s:          C string to skip across
 * @may_be_int: If non-NULL, stores true if the expression found in @s may
 *              be either floating point or integer; false if the
 *              expression is definitely floating point.
 *
 * Return: Pointer to the first character in @s after the number, or NULL
 *      if @s does not contain a valid floating-point expression.
 *
 * Warning: This does not skip over any leading whitespace or delimiters.
 *      Calling code must do that first.
 */
char *
strtod_scanonly(const char *s, int *may_be_int)
{
        ssize_t nscanned;

        /*
         * FIXME: We're assuming this is called from tokenizer, hence
         * interpret_enums is false, but that may not forever be the case.
         */
        nscanned = string_span_float(s, may_be_int, false);
        return nscanned < 0 ? NULL : (char *)s + nscanned;
}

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
        errno = 0;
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

/* skip '0x', '0o' or '0b' */
static int
string_toll_header(struct string_reader_t *rd, int base, size_t startpos)
{
        long c, c2;
        switch (base) {
        case 2:
                c2 = 'B';
                break;
        case 8:
                c2 = 'O';
                break;
        case 16:
                c2 = 'X';
                break;
        default:
                return false;
        }
        c = string_reader_getc(rd);
        if (c != '0')
                goto nope;
        c = string_reader_getc(rd);
        if (c != c2 && c != (c2 + ('a' - 'A')))
                goto nope;
        return true;

nope:
        string_reader_setpos(rd, startpos);
        return false;
}

static int
isinbase(long c, int base)
{
        if (c < 0 || c > 127 || !isalnum(c))
                return false;
        if (base <= 10)
                return c >= '0' && c - '0' < base;
        return isdigit(c) || (toupper(c) - ('A' - 10) < base);
}

enum result_t
string_toll(Object *str, int base, size_t *pos, long long *reslt)
{
        struct buffer_t b;
        struct string_reader_t rd;
        size_t hdrpos, startpos, len;
        long c;
        char *endptr;
        enum result_t res;

        startpos = *pos;
        string_reader_init(&rd, str, startpos);

        c = string_reader_getc(&rd);
        if (c != '-' && c != '+')
                string_reader_ungetc(&rd, c);
        hdrpos = string_reader_getpos(&rd);
        if (!string_toll_header(&rd, base, hdrpos) && base == 0)
                base = 10;
        do {
                c = string_reader_getc(&rd);
        } while (isinbase(c, base));
        string_reader_ungetc(&rd, c);
        *pos = string_reader_getpos(&rd);
        len = *pos - hdrpos;
        if (!len)
                return RES_ERROR;

        len += hdrpos - startpos;
        string_reader_init(&rd, str, startpos);
        buffer_init(&b);
        while (len--) {
                long c = string_reader_getc(&rd);
                bug_on(c < 0 || c > 127);
                buffer_putc(&b, c);
        }
        res = evc_strtol(b.s, &endptr, base, reslt);
        if (res == RES_ERROR) {
                buffer_free(&b);
                return RES_ERROR;
        }
        if (*endptr != '\0') { /* XXX: Error, or bug? */
                buffer_free(&b);
                return RES_ERROR;
        }
        buffer_free(&b);
        return RES_OK;
}

