/*
 * instruction_name.c - Get an instruction name from an enum or vice-versa
 */
#include <evilcandy/err.h>
#include <evilcandy/debug.h>
#include <evilcandy/global.h>
#include <evilcandy/types/dict.h>
#include <evilcandy/types/string.h>
#include <evilcandy/types/number_types.h>
#include <internal/types/number_types.h>
#include <internal/vm.h>
#include <internal/instruction_name.h>

static const char *const INSTR_NAMES[N_INSTR] = {
#include "disassemble_gen.c.h"
};

static Object *
assert_dict_init(void)
{
        Object *ret = gbl_borrow_mns_dict(MNS_INSNAME);
        if (!ret) {
                int i;
                ret = dictvar_new();
                for (i = 0; i < N_INSTR; i++) {
                        Object *key, *value;
                        const char *s = INSTR_NAMES[i];
                        if (!s)
                                continue;
                        key = stringvar_new(s);
                        value = intvar_new(i);
                        dict_setitem(ret, key, value);
                        VAR_DECR_REF(key);
                        VAR_DECR_REF(value);
                }
                gbl_set_mns_dict(MNS_INSNAME, ret);
        }

        return ret;

}

const char *
instruction_name(int opcode)
{
        bug_on((unsigned)opcode >= N_INSTR);
        return INSTR_NAMES[opcode];
}

/**
 * instruction_from_key - Get an instruction number from its name
 * @key: instruction name
 * @instr: Where to store the result, which will be an INSTR_xxx enum
 *      or -1 if @key was not found
 *
 * Return: RES_OK or RES_ERROR.  If RES_ERROR, @instr will be unreliable.
 */
enum result_t
instruction_from_key(Object *key, int *instr)
{
        Object *v, *dict;
        int ival;

        dict = assert_dict_init();
        v = dict_getitem(dict, key);
        if (v == NULL || v == ErrorVar) {
                if (v == ErrorVar)
                        return RES_ERROR;
                *instr = -1;
                return RES_OK;
        }
        bug_on(!isvar_int(v));
        ival = intvar_toi(v);
        VAR_DECR_REF(v);
        bug_on(err_occurred() || ival < 0 || ival >= N_INSTR);
        *instr = ival;
        return RES_OK;
}

