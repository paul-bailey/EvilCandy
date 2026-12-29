#include <tests/unit_tests.h>

void
test_locations(struct tap_t *tap)
{
        enum { LOC_BUFSIZE = 128 };
        unsigned char buf[LOC_BUFSIZE];
        struct location_t loc;
        ssize_t size, size2;
        enum result_t res;

        memset(&loc, 0, sizeof(loc));
        loc.loc_startline = 0;
        loc.loc_instruction = 0;
        size = location_pack(buf, sizeof(buf), &loc);
        /* minimum 1 byte per field */
        RETURN_IF_ERROR(tap, size >= 2);

        res = location_unpack(buf, size, 0, &loc);
        RETURN_IF_ERROR(tap, res == RES_OK);
        RETURN_IF_ERROR(tap, loc.loc_startline == 0);
        RETURN_IF_ERROR(tap, loc.loc_instruction == 0);

        res = location_unpack(buf, size, 1, &loc);
        /* backup would have been used */
        RETURN_IF_ERROR(tap, res == RES_OK);
        RETURN_IF_ERROR(tap, loc.loc_startline == 0);
        RETURN_IF_ERROR(tap, loc.loc_instruction == 0);

        loc.loc_startline = 1;
        loc.loc_instruction = 1;
        size2 = location_pack(buf + size, sizeof(buf) - size, &loc);
        RETURN_IF_ERROR(tap, size2 >= 2);

        res = location_unpack(buf, size + size2, 0, &loc);
        RETURN_IF_ERROR(tap, res == RES_OK);
        RETURN_IF_ERROR(tap, loc.loc_startline == 0);
        RETURN_IF_ERROR(tap, loc.loc_instruction == 0);

        res = location_unpack(buf, size + size2, 1, &loc);
        RETURN_IF_ERROR(tap, res == RES_OK);
        RETURN_IF_ERROR(tap, loc.loc_startline == 1);
        RETURN_IF_ERROR(tap, loc.loc_instruction == 1);
}

void
test_unpack(struct tap_t *tap)
{
        unsigned char buf[20];
        long result;
        unsigned char *endptr;
        ssize_t pack_result, i;

        memset(buf, -1, sizeof(buf));
        result = unpack_value(buf, sizeof(buf), &endptr);
        RETURN_IF_ERROR(tap, result == -1L);

        memset(buf, 0, sizeof(buf));
        result = unpack_value(buf, sizeof(buf), &endptr);
        RETURN_IF_ERROR(tap, result == 0);
        RETURN_IF_ERROR(tap, endptr == &buf[1]);

        buf[0] = 'a';
        buf[1] = 'b';
        endptr = NULL;
        result = unpack_value(buf, sizeof(buf), &endptr);
        RETURN_IF_ERROR(tap, result == 'a');
        RETURN_IF_ERROR(tap, endptr > buf && *endptr == 'b');

        memset(buf, 0, sizeof(buf));
        pack_result = pack_value(buf, sizeof(buf), INT_MAX);
        RETURN_IF_ERROR(tap, pack_result > 0);
        endptr = NULL;
        result = unpack_value(buf, sizeof(buf), &endptr);
        RETURN_IF_ERROR(tap, result == INT_MAX);
        RETURN_IF_ERROR(tap, endptr == &buf[pack_result] && *endptr == 0);

        memset(buf, 0, sizeof(buf));
        pack_result = pack_value(buf, sizeof(buf), 0);
        RETURN_IF_ERROR(tap, pack_result == 1);

        memset(buf, 0, sizeof(buf));
        pack_result = pack_value(buf, sizeof(buf), -10L);
        RETURN_IF_ERROR(tap, pack_result > 0);
        result = unpack_value(buf, sizeof(buf), &endptr);
        RETURN_IF_ERROR(tap, result == -1L);

        memset(buf, 0, sizeof(buf));
        pack_result = pack_value(buf, sizeof(buf), LONG_MAX);
        RETURN_IF_ERROR(tap, pack_result > 0);
        result = unpack_value(buf, sizeof(buf), &endptr);
        RETURN_IF_ERROR(tap, result == LONG_MAX);
        RETURN_IF_ERROR(tap, endptr == &buf[pack_result]);

        memset(buf, 0, sizeof(buf));
        /* IE highest-magnitude negative number */
        pack_result = pack_value(buf, sizeof(buf),
                                 (unsigned long)LONG_MAX + 1);
        RETURN_IF_ERROR(tap, pack_result > 0);
        result = unpack_value(buf, sizeof(buf), &endptr);
        RETURN_IF_ERROR(tap, result == -1);

        for (i = 0; i < 9; i++)
                buf[i] = 0x80;
        buf[9] = 0x2;
        result = unpack_value(buf, sizeof(buf), &endptr);
        RETURN_IF_ERROR(tap, result == -1);
        buf[9] = 0;
        result = unpack_value(buf, sizeof(buf), &endptr);
        RETURN_IF_ERROR(tap, result == -1);

        buf[10] = 0x80;
        buf[11] = 0;
        result = unpack_value(buf, sizeof(buf), &endptr);
        RETURN_IF_ERROR(tap, result == -1);
        buf[11] = 4;
        result = unpack_value(buf, sizeof(buf), &endptr);
        RETURN_IF_ERROR(tap, result == -1);
}


