#ifndef EVC_STRING_WRITER_H
#define EVC_STRING_WRITER_H

#include <stdint.h>
#include <stddef.h>
#include <sys/types.h> /*< ssize_t */

#include <evilcandy/typedefs.h>
#include <evilcandy/enums.h>

struct utf8_state_t {
        enum {
                /* Keep this order. Implementation depends on it */
                UTF8_STATE_ASCII = 0,
                UTF8_STATE_GET1,
                UTF8_STATE_GET2,
                UTF8_STATE_GET3,
                UTF8_STATE_ERR,
                UTF8_STATE_ERR_ORD,
        } state;
        char buf[5];
        unsigned long point;
        size_t idx;
        size_t cookiepos;
};

/**
 * struct string_writer_t - string writer struct
 * @pts: Array for writing Unicode points
 * @idx: Current index into @pts
 * @n_alloc: Number of unicode points allocated
 */
struct string_writer_t {
        uint32_t *pts;
        size_t idx;
        size_t n_alloc;
};

/* string_writer.c */
extern void string_writer_init(struct string_writer_t *wr);
extern void string_writer_append(struct string_writer_t *wr,
                                 unsigned long c);
extern void string_writer_appends(struct string_writer_t *wr,
                                  const char *cstr);
extern void string_writer_appendb(struct string_writer_t *wr,
                              const uint32_t *buf, size_t len);
extern size_t string_writer_get_ascii(struct string_writer_t *wr,
                                      const void *buf, size_t max);
extern enum result_t string_writer_swapchars(struct string_writer_t *wr,
                                             size_t apos, size_t bpos);
extern uint32_t *string_writer_finish(struct string_writer_t *wr, size_t *len);
extern void string_writer_destroy(struct string_writer_t *wr);

extern size_t string_writer_size(struct string_writer_t *wr);

static inline size_t
string_writer_cookiepos(struct utf8_state_t *state)
{
        return state->cookiepos;
}

/* types/string.c */
extern void string_writer_append_strobj(struct string_writer_t *wr,
                                        Object *str);
extern ssize_t string_writer_decode(struct string_writer_t *wr,
                                    const void *data, size_t datalen,
                                    ssize_t max, int codec,
                                    struct utf8_state_t *state);
extern Object *stringvar_from_writer(struct string_writer_t *wr);


#endif /* EVC_STRING_WRITER_H */
