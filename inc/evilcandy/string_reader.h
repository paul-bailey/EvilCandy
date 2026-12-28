/*
 * XXX REVISIT: Used only by strto.c, and too awkwardly specific
 * to be more general-purpose than that anyway.  It's meant to be able
 * to abstract a C string and string object from the interface.  See
 * where used in string_span_float.
 */
#ifndef EVC_STRING_READER_H
#define EVC_STRING_READER_H

#include <evilcandy/debug.h>
#include <evilcandy/types/string.h>
#include <evilcandy/var.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

struct string_reader_t {
        const char *line;
        Object *str;
        size_t len;
        size_t pos;
        int cstr; /* true if C string, false if string object */
};

static inline void
string_reader_init_cstring(struct string_reader_t *rd,
                           const char *s, size_t len)
{
        rd->line = s;
        rd->str = NULL;
        rd->len = len;
        rd->pos = 0;
        rd->cstr = 1;
}

static inline void
string_reader_init(struct string_reader_t *rd, Object *str, size_t startpos)
{
        rd->line = NULL;
        rd->str = str;
        rd->len = seqvar_size(str);
        if (startpos > rd->len)
                startpos = rd->len;
        rd->pos = startpos;
        rd->cstr = 0;
}

static inline long
string_reader_getc(struct string_reader_t *rd)
{
        long ret;
        if (rd->pos >= rd->len)
                return -1L;

        if (rd->cstr)
                ret = rd->line[rd->pos];
        else
                ret = string_ord(rd->str, rd->pos);
        rd->pos++;
        return ret;
}

static inline void
string_reader_backup(struct string_reader_t *rd, size_t amt)
{
        bug_on(amt > rd->pos);
        rd->pos -= amt;
}

static inline void
string_reader_ungetc(struct string_reader_t *rd, long c)
{
        if (c >= 0)
                rd->pos--;
}

static inline void
string_reader_setpos(struct string_reader_t *rd, size_t pos)
{
        if (pos >= rd->len)
                pos = rd->len;
        rd->pos = pos;
}

static inline size_t
string_reader_getpos(struct string_reader_t *rd)
{
        return rd->pos;
}

/* c is the last-read character */
static inline size_t
string_reader_getpos_lastread(struct string_reader_t *rd, long c)
{
        return c >= 0 ? rd->pos - 1 : rd->pos;
}



#endif /* EVC_STRING_READER_H */
