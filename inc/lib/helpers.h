#ifndef EGQ_HELPERS_H
#define EGQ_HELPERS_H

#include <evilcandy/config.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h> /*< recommended BEFORE using below alias macros */
#include <sys/types.h>
#include <stdbool.h>

/* helpers.c */
extern char *evc_fallback_strrstr(const char *haystack, const char *needle);
#if !defined(HAVE_STRRSTR) || !HAVE_DECL_STRRSTR
# define strrstr evc_fallback_strrstr
#endif

extern size_t evc_fallback_strrspn(const char *s, const char *charset,
                                   const char *end);
#if !defined(HAVE_STRRSPN) || !HAVE_DECL_STRRSPN
# define strrspn evc_fallback_strrspn
#endif

extern char *evc_fallback_strchrnul(const char *s, int c);
#if !defined(HAVE_STRCHRNUL) || !HAVE_DECL_STRCHRNUL
# define strchrnul evc_fallback_strchrnul
#endif

extern char *evc_fallback_strrchrnul(const char *s, int c);
#if !defined(HAVE_STRRCHRNUL) || !HAVE_DECL_STRRCHRNUL
# define strrchrnul evc_fallback_strrchrnul
#endif

extern void *evc_fallback_memmem(const void *haystack, size_t hlen,
                                 const void *needle, size_t nlen);
#if !defined(HAVE_MEMMEM) || !HAVE_DECL_MEMMEM
# define memmem evc_fallback_memmem
#endif

extern void *evc_fallback_memrmem(const void *haystack, size_t hlen,
                                  const void *needle, size_t nlen);
#if !defined(HAVE_MEMRMEM) || !HAVE_DECL_MEMRMEM
# define memrmem evc_fallback_memrmem
#endif

#define ASCII_WS_CHARS " \t\r\n\v\f"
#define ASCII_NWS_CHARS 6

/* helpers.c */
extern ssize_t evc_sprintf(char *buf, size_t bufsize, const char *fmt, ...);
extern char *strchr_nonnull(const char *charset, int c);
extern int memcount(const void *haystack, size_t hlen,
                    const void *needle, size_t nlen);
extern int x2bin(int c);
static inline bool isodigit(int c) { return c >= '0' && c <= '7'; }
static inline bool isquote(int c) { return c == '"' || c == '\''; }
extern int bit_count64(uint64_t v);
extern char *slide(const char *s, const char *sep);
extern bool mem_is_ascii(const void *p, size_t size);
extern size_t mem_find_nonascii(const void *p, size_t size);

/* Why isn't this in stdlib.h? */
#define container_of(x, type, member) \
        ((type *)((uintptr_t)((void *)(x)) - offsetof(type, member)))
#ifndef ARRAY_SIZE
# define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
#endif

/*
 * can't just be a-b, because if they're floats, a non-zero result
 * might cast to 0.
 * Warning, evaluates args twice each.
 */
#define OP_CMP(a_, b_) (a_ == b_ ? 0 : (a_ < b_ ? -1 : 1))

/*
 *              void pointer arithmetic
 *
 * -pedantic in CFLAGS makes me do this.
 * void pointer arithmetic is a Gnu extension.
 */

static inline void *
voidp_add(const void *p, ssize_t offs)
{
        return (void *)((char *)p + offs);
}

static inline void
voidp_incr(const void **pp)
{
        *pp = voidp_add(*pp, 1);
}

static inline void
voidp_decr(const void **pp)
{
        *pp = voidp_add(*pp, -1);
}

static inline ssize_t
voidp_diff(const void *left, const void *right)
{
        return (size_t)((char *)left - (char *)right);
}

#define voidp_sub(p, offs) voidp_add(p, -(offs))

#endif /* EGQ_HELPERS_H */
