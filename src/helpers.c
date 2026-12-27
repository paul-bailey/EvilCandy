/*
 * helpers.c - Stuff that ought to be in the C standard library but isn't
 */
#include <evilcandy/config.h>
#include <lib/helpers.h>
#include <ctype.h>
#include <string.h>
#include <stdarg.h>
#include <limits.h>

/**
 * x2bin - interpret a hex char
 * @c: a character representing a hex digit
 *
 * Return; Interpreted @c or -1 if @c does not
 * represent a hex digit.
 */
int
x2bin(int c)
{
        if ((unsigned)c < 128) {
                if (isdigit(c))
                        return c - '0';
                else if (isxdigit(c))
                        return toupper(c) - ('A' - 10);
        }
        return -1;
}

/**
 * evc_sprintf - Similar to snprintf, but make sure there's a nullchar
 *               termination, so long as @bufsize >= 1;
 *
 * Some implmentations of snprintf do this, and some do not.  We play it
 * safe here, if a little slow.
 *
 * Return: Number of bytes written into buf.  The implementation is like
 * snprintf, but the return value is like sprintf.  Formatting errors
 * (anything that would cause standard sprintf to return -1) will result
 * in 0 being returned here.
 */
ssize_t
evc_sprintf(char *buf, size_t bufsize, const char *fmt, ...)
{
        va_list ap;
        ssize_t ret;

        if (bufsize <= 1) {
                if (bufsize == 1)
                        buf[0] = '\0';
                return 0;
        }
        memset(buf, 0, bufsize);

        va_start(ap, fmt);
        ret = vsnprintf(buf, bufsize, fmt, ap);
        va_end(ap);
        if (buf[bufsize-1] != '\0')
                buf[bufsize-1] = '\0';
        if (ret < 0) {
                buf[0] = '\0';
                return 0;
        }
        if ((size_t)ret >= bufsize)
                ret = bufsize - 1;
        return ret;
}

char *
evc_fallback_strrstr(const char *haystack, const char *needle)
{
        size_t nlen, hlen;
        const char *end;

        nlen = strlen(needle);
        hlen = strlen(haystack);
        if (nlen > hlen)
                return NULL;

        end = &haystack[hlen - nlen];
        while (end >= haystack) {
                if (!memcmp(end, needle, nlen))
                        return (char *)end;
                if (end == haystack)
                        break;
                end--;
        }
        return NULL;
}

/*
 * So the compiler sez to me one day, 'Hey, we support this, but we used
 * to not, so I'm just gonna warn you anyway, ok buddy?'...
 */
char *
evc_fallback_strchrnul(const char *s, int c)
{
        while (*s != '\0' && *s != (char)c)
                s++;
        return (char *)s;
}

/* Amazinglly, this is not in every C library */
char *
evc_fallback_strrchrnul(const char *s, int c)
{
        const char *ret = NULL;
        while (*s != '\0') {
                if (*s == (char)c)
                        ret = s;
                ++s;
        }
        return ret ? (char *)ret : (char *)s;
}

/*
 * {evc_fallback_}strrspn - Like strspn, but from the right
 * @s:          Input string
 * @charset:    Characters to filter
 * @end:        Pointer to last character in @s before the nullchar
 *              termination...it's not a very standard-looking arg,
 *              but our struct buffer_t's happen to already know this,
 *              forgoing our need for a strlen call.
 *
 * Return: Number of characters spanned.
 */
size_t
evc_fallback_strrspn(const char *s, const char *charset, const char *end)
{
        const char *end_save = end;
        while (end >= s && strchr(charset, *end)) {
                if (end == s)
                        return (size_t)(end_save - end) + 1;
                end--;
        }
        return (size_t)(end_save - end);
}

/**
 * srchr_nonnull - Like  strchr but return NULL if c is '\0'
 */
char *
strchr_nonnull(const char *charset, int c)
{
        if (c) while (*charset) {
                if (*charset == c)
                        return (char *)charset;
                charset++;
        }
        return NULL;
}

/*
 * FIXME: Need a width arg, otherwise it is only useful for
 * bytes types, not string types.
 */
/**
 * memcount - Count the non-overlapping occurrances of @needle within
 *            @haystack.
 * @haystack: Data buffer which might contain instances of @needle
 * @hlen:     Length of @haystack
 * @needle:   Data to compare sub-buffers of @haystack against
 * @nlen:     Length of @needle
 *
 * Return: count, or -1 if an integer overflow would occur.
 */
int
memcount(const void *haystack, size_t hlen,
         const void *needle, size_t nlen)
{
        size_t count = 0;
        size_t i;
        if (nlen == 1) {
                /*
                 * Honestly I don't know if every implementation of
                 * memchr disregards nullchar termination, so just do
                 * this manually.
                 */
                unsigned char *p8 = (unsigned char *)haystack;
                unsigned char c = *(unsigned char *)needle;
                for (i = 0; i < hlen; i++) {
                        if (p8[i] == c)
                                count++;
                }
        } else if (hlen >= nlen && nlen > 0) {
                i = 0;
                while (i <= hlen - nlen) {
                        if (!memcmp(voidp_add(haystack, i), needle, nlen)) {
                                count++;
                                i += nlen;
                        } else {
                                i++;
                        }
                }
        }
        if (count > INT_MAX)
                return -1;
        return count;
}

/**
 * evc_memmem - Like strstr, but for any kind of data
 *
 *              Portability warning!!
 * This does not alias to system memmem.  It seems that Gnu's
 * implementation and BSD/Darwin's implementation have different
 * return values for cases of zero-length needles/haystacks.  So
 * only call evc_memmem or evc_memrmem, never memmem or memrmem.
 *
 * Return value is NULL if hlen or nlen is zero; this matches my Darwin
 * implementation, but alas it does not match GNU implementation.
 */
void *
evc_memmem(const void *haystack, size_t hlen,
           const void *needle, size_t nlen)
{
        if (!nlen)
                return NULL;

        while (hlen >= nlen) {
                if (!memcmp(haystack, needle, nlen))
                        return (void *)haystack;
                hlen--;
                voidp_incr(&haystack);
        }
        return NULL;
}

/**
 * evc_memrmem - Like evc_memmem, but from the right
 */
void *
evc_memrmem(const void *haystack, size_t hlen,
            const void *needle, size_t nlen)
{
        const void *end;
        if (!nlen || nlen > hlen)
                return NULL;

        end = voidp_add(haystack, hlen - nlen);
        while (end >= haystack) {
                if (!memcmp(end, needle, nlen))
                        return (void *)end;
                if (end == haystack)
                        break;
                voidp_decr(&end);
        }
        return NULL;
}

/**
 * bit_count64 - Count the number of '1' bits in a 64-bit datum
 *
 * Credit to the book *Hacker's Delight" by Henry S. Warren, Jr.
 */
int
bit_count64(uint64_t v)
{
        v = (v & 0x5555555555555555ull) + ((v >> 1) & 0x5555555555555555ull);
        v = (v & 0x3333333333333333ull) + ((v >> 2) & 0x3333333333333333ull);
        v = (v & 0x0f0f0f0f0f0f0f0full) + ((v >> 4) & 0x0f0f0f0f0f0f0f0full);
        v = (v & 0x00ff00ff00ff00ffull) + ((v >> 8) & 0x00ff00ff00ff00ffull);
        v = (v & 0x0000ffff0000ffffull) + ((v >> 16) & 0x0000ffff0000ffffull);
        v = (v & 0x00000000ffffffffull) + ((v >> 32) & 0x00000000ffffffffull);
        return (int)v;
}

/**
 * slide - skip whitespace and separators
 * @src: Input string
 * @sep: If NULL, only skip whitespace.  If not NULL, this is a set
 *      of characters to skip in addition to whitespace.
 *
 * Return: Pointer into @s of the first non-whitespace, non-@sep
 *         character.
 */
char *
slide(const char *src, const char *sep)
{
        int c;
        while ((c = *src) != '\0' &&
               (isspace(c & 0xffu) || (sep && strchr(sep, c) != NULL))) {
                src++;
        }
        return (char *)src;
}

#define ALIGN SIZEOF_LONG
#if ALIGN == 4
# define ASCIILONG 0x80808080ul
#elif ALIGN == 8
# define ASCIILONG 0x8080808080808080ul
#else
# error "Cannot support value for sizeof(long)"
#endif

/*
 * MUST be bigger than ALIGN.
 * SHOULD be much much bigger than ALIGN.
*/
enum { MEMISASCII_BIG = 256 };

/* Optimized version for big arrays */
static bool
mem_is_ascii_big(const void *p, size_t size)
{
        const void *tmp_end, *true_end;
        size_t tlen;

        true_end = voidp_add(p, size);
        tlen = (size_t)p;
        tlen &= (ALIGN - 1);
        if (tlen)
                tlen = ALIGN - tlen;

        if (tlen > size)
                tlen = size;

        tmp_end = voidp_add(p, tlen);
        while (p < tmp_end) {
                if ((*(unsigned char *)p & 0x80) != 0)
                        return false;
                voidp_incr(&p);
        }

        /*
         * tmp_end should still be above p, due to check
         * made in mem_is_ascii() below.
         */
        tmp_end = voidp_add(true_end, -ALIGN);
        while (p < tmp_end) {
                unsigned long word = *((unsigned long *)p);
                if ((word & ASCIILONG) != 0)
                        return false;
                p = voidp_add(p, ALIGN);
        }

        while (p < true_end) {
                if ((*(unsigned char *)p & 0x80) != 0)
                        return false;
                voidp_incr(&p);
        }
        return true;
}

bool
mem_is_ascii(const void *p, size_t size)
{
        const unsigned char *u8 = (unsigned char *)p;
        size_t i;

        if (size > MEMISASCII_BIG)
                return mem_is_ascii_big(p, size);

        for (i = 0; i < size; i++) {
                if (u8[i] > 127)
                        return false;
        }
        return true;
}

size_t
mem_find_nonascii(const void *p, size_t size)
{
        const void *start = p;
        const void *end = voidp_add(p, size);
        while (p < end) {
                if ((*(unsigned char *)p & 0x80) != 0)
                        break;
                voidp_incr(&p);
        }
        return (size_t)((char *)p - (char *)start);
}

#undef ALIGN
#undef ASCIILONG

