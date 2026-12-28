#ifndef EVC_INC_INTERNAL_TYPES_STRING_H
#define EVC_INC_INTERNAL_TYPES_STRING_H

#include <lib/buffer.h>
#include <evilcandy/debug.h>
#include <internal/type_protocol.h>
#include <internal/type_registry.h>
#include <string.h>
#include <stdint.h>

/* TODO: remove .s_ascii, since it can be derived by value of .s_maxchr. */
/* TODO: rename .s_maxchr, since that name is just plain wrong. */
struct stringvar_t {
        struct seqvar_t base;
        uint32_t s_maxchr;      /* first-found biggest-width char */
        char *s_utf8;           /* the UTF8-encoded C string */
        size_t s_utf8_len;      /* # of bytes in .s_utf8 */
        uint32_t *s_unicode;    /* Unicode array */
        int s_ascii;            /* true if ASCII */
        hash_t s_hash;          /* 0 until string_hash() call */
};

enum { EVC_UNICODE_WIDTH = 4 };

/*
 * string helpers - Only call these if you already type-checked @v
 */
extern const char *string_fill_utf8__(Object *v);

/*
 * TODO: Replace string_cstring()'s and string_nbytes()'s direct
 * return with a lazy-fill.  Not all strings need the extra UTF-8
 * encoding.
 */
/* may be different from seqvar_size if not entirely ASCII */
static inline size_t
string_nbytes(Object *v)
{
        if (!((struct stringvar_t *)v)->s_utf8)
                string_fill_utf8__(v);
        return ((struct stringvar_t *)v)->s_utf8_len;
}
static inline bool string_isascii(Object *v)
        { return !!((struct stringvar_t *)v)->s_ascii; }
static inline uint32_t *string_data(Object *v)
        { return ((struct stringvar_t *)v)->s_unicode; }

static inline const char *
string_cstring(Object *v)
{
        bug_on(!isvar_string(v));
        const char *ret = ((struct stringvar_t *)v)->s_utf8;
        return ret ? ret : string_fill_utf8__(v);
}

/*
 * string_eq - similar to string's .cmp, but for dictionary/set lookups.
 * Things like a == b, a->v_type == b->v_type, & hash values have already
 * been checked upstream by calling code.
 */
static inline bool
string_eq(Object *a, Object *b)
{
        size_t len;
        len = seqvar_size(a);
        if (len != seqvar_size(b))
                return false;
        return memcmp(string_data(a), string_data(b), len * EVC_UNICODE_WIDTH) == 0;
}

extern hash_t string_update_hash__(Object *v);
static inline hash_t
string_hash(Object *v)
{
        struct stringvar_t *vs = (struct stringvar_t *)v;
        return vs->s_hash ? vs->s_hash : string_update_hash__(v);
}

#endif /* EVC_INC_INTERNAL_TYPES_STRING_H */
