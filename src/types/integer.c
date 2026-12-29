#include <evilcandy/debug.h>
#include <evilcandy/enums.h>
#include <evilcandy/ewrappers.h>
#include <evilcandy/strto.h>
#include <evilcandy/vm.h>
#include <evilcandy/global.h>
#include <evilcandy/err.h>
#include <evilcandy/errmsg.h>
#include <evilcandy/hash.h>
#include <evilcandy/types/array.h>
#include <evilcandy/types/bytes.h>
#include <evilcandy/types/string.h>
#include <evilcandy/types/number_types.h>
#include <internal/uarg.h>
#include <internal/type_registry.h>
#include <internal/types/number_types.h>
#include <lib/helpers.h>

#include <limits.h>

#define V2I(v)  ((struct intvar_t *)v)

#define BUGCHECK_TYPES(A, B) \
                bug_on(!isvar_int(a) || !isvar_int(b))

/*
 * FIXME: EvilCandy integers are documented as being 64 bits,
 * but there's no guarantee that 'long long' is.
 */
#define LL_SQUARE_LIMIT  (1ull << 32)

/*
 * Algorithm taken straight from Wikipedia, "Exponentiation by squaring".
 * I C-ified and int-ified it and added some boundary checks.  I *assume*
 * this is faster than math.h's pow() function since I don't have to fuss
 * with floating point, but 99% of the time float.c's version--which does
 * use math.h--will get called anyway.
 */
static long long
ipow(long long x, long long y)
{
        long long a, sign;

        if (y <= 0LL) {
                if (y == 0LL)
                        return 1LL;
                return 0LL;
        }

        if (x == 0LL || x == 1LL)
                return x;

        sign = 1LL;
        if (x < 0LL) {
                if (!!(y & 1LL))
                        sign = -1;
                x = -x;
        }

        /*
         * TODO: some testing...
         * The smallest x and biggest y possible (before an overflow
         * detection would stop this algorithm) is 2**63.  A brute force
         * algorithm, just "y--" and "x *= x0", would take at most 63
         * iterations, then.  The following algorithm takes at most 7
         * iterations.  However, this algorithm has much more going on
         * than brute force, and the normal scenario has a y set to
         * something much smaler than 63.  So I'm not 100% convinced
         * this is faster in most cases.
         */
        a = 1LL;
        while (y > 1LL) {
                if (!!(y & 1LL)) {
                         a = x * a;
                         y--;
                }
                y >>= 1LL;
                if (x >= LL_SQUARE_LIMIT)
                        goto err;
                x *= x;
        }

        if ((x * a) < x)
                goto err;

        return (x * a) * sign;

err:
        err_setstr(NumberError, "boundary error for ** operator");
        return 0;
}

static Object *
int_pow(Object *a, Object *b)
{
        long long la, lb, res;
        BUGCHECK_TYPES(a, b);
        la = intvar_toll(a);
        lb = intvar_toll(b);

        err_clear();
        res = ipow(la, lb);
        if (err_occurred())
                return ErrorVar;
        return intvar_new(res);
}

static Object *
int_mul(Object *a, Object *b)
{
        long long la, lb;
        BUGCHECK_TYPES(a, b);
        la = intvar_toll(a);
        lb = intvar_toll(b);
        return intvar_new(la * lb);
}

static Object *
int_div(Object *a, Object *b)
{
        long long la, lb;
        BUGCHECK_TYPES(a, b);
        la = intvar_toll(a);
        lb = intvar_toll(b);
        if (lb == 0LL) {
                err_setstr(NumberError, "Divide by zero");
                return ErrorVar;
        }
        return intvar_new(la / lb);
}

static Object *
int_mod(Object *a, Object *b)
{
        long long la, lb;
        BUGCHECK_TYPES(a, b);
        la = intvar_toll(a);
        lb = intvar_toll(b);
        if (lb == 0LL) {
                err_setstr(NumberError, "Modulo zero");
                return ErrorVar;
        }
        return intvar_new(la % lb);
}

static Object *
int_add(Object *a, Object *b)
{
        long long la, lb;
        BUGCHECK_TYPES(a, b);
        la = intvar_toll(a);
        lb = intvar_toll(b);
        return intvar_new(la + lb);
}

static Object *
int_sub(Object *a, Object *b)
{
        long long la, lb;
        BUGCHECK_TYPES(a, b);
        la = intvar_toll(a);
        lb = intvar_toll(b);
        return intvar_new(la - lb);
}

/*
 * cmp is not an .opm operation, so @b may be non-integer.
 * var_compare made sure not to call us for non-real numbers,
 * so assume @b is either float or int.
 */
static enum result_t
int_cmp(Object *a, Object *b, int *result)
{
        bug_on(!isvar_int(a) || !isvar_int(b));

        long long la = intvar_toll(a);
        long long lb = intvar_toll(b);
        *result = OP_CMP(la, lb);
        return RES_OK;
}

static enum result_t
int_cmpeq(Object *a, Object *b, bool *result)
{
        bug_on(!isvar_int(a) || !isvar_int(b));
        long long la = intvar_toll(a);
        long long lb = intvar_toll(b);
        *result = (la == lb);
        return RES_OK;
}

static Object *
int_lshift(Object *a, Object *b)
{
        long long la, lb;
        BUGCHECK_TYPES(a, b);
        la = intvar_toll(a);
        lb = intvar_toll(b);
        return intvar_new(la << lb);
}

static Object *
int_rshift(Object *a, Object *b)
{
        long long la, lb;
        BUGCHECK_TYPES(a, b);
        la = intvar_toll(a);
        lb = intvar_toll(b);
        return intvar_new(la >> lb);
}

static Object *
int_bit_and(Object *a, Object *b)
{
        long long la, lb;
        BUGCHECK_TYPES(a, b);
        la = intvar_toll(a);
        lb = intvar_toll(b);
        return intvar_new(la & lb);
}

static Object *
int_bit_or(Object *a, Object *b)
{
        long long la, lb;
        BUGCHECK_TYPES(a, b);
        la = intvar_toll(a);
        lb = intvar_toll(b);
        return intvar_new(la | lb);
}

static Object *
int_xor(Object *a, Object *b)
{
        long long la, lb;
        BUGCHECK_TYPES(a, b);
        la = intvar_toll(a);
        lb = intvar_toll(b);
        return intvar_new(la ^ lb);
}

static bool
int_cmpz(Object *a)
{
        return V2I(a)->i == 0LL;
}

static Object *
int_bit_not(Object *a)
{
        return intvar_new(~(V2I(a)->i));
}

static Object *
int_negate(Object *a)
{
        return intvar_new(-(V2I(a)->i));
}

static Object *
int_abs(Object *a)
{
        long long v = intvar_toll(a);
        if (v < 0)
                v = -v;
        return intvar_new(v);
}

static Object *
int_str(Object *v)
{
        char buf[64];
        evc_sprintf(buf, sizeof(buf), "%lld", V2I(v)->i);
        return stringvar_new(buf);
}

static Object *
int_bit_length(Frame *fr)
{
        int count;
        unsigned long long ival;
        Object *self;

        if (vm_getargs(fr, "<i>[!]{!}:bit_length", &self) == RES_ERROR)
                return ErrorVar;

        ival = intvar_toll(self);

        count = 0;
        while (ival) {
                count++;
                ival >>= 1;
        }
        return intvar_new(count);
}

static Object *
int_bit_count(Frame *fr)
{
        int count;
        unsigned long long ival;
        Object *self;

        if (vm_getargs(fr, "<i>[!]{!}:bit_count", &self) == RES_ERROR)
                return ErrorVar;

        ival = intvar_toll(self);
        count = bit_count64(ival);
        return intvar_new(count);
}

static Object *
int_conjugate(Frame *fr)
{
        Object *self;
        if (vm_getargs(fr, "<i>[!]{!}:conjugate", &self) == RES_ERROR)
                return ErrorVar;
        return VAR_NEW_REF(self);
}

static enum result_t
ll_from_strobj(Object *str, int base, size_t *pos, long long *reslt)
{
        char *endptr, *buf, *s;

        if (isvar_string(str)) {
                buf = string_get_numerical_asciibuf(str, ERRH_STRICT);
        } else {
                bug_on(!isvar_bytes(str));
                buf = bytes_get_numerical_asciibuf(str, ERRH_STRICT);
        }
        s = buf;
        if (!s)
                return RES_ERROR;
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

static Object *
int_create(Frame *fr)
{
        size_t argc;
        Object *arg, *v, *b;

        if (vm_getargs(fr, "<[]>{!}:integer", &arg) == RES_ERROR)
                return ErrorVar;

        argc = seqvar_size(arg);
        switch (argc) {
        case 0:
                return intvar_new(0);
        case 1:
                v = array_borrowitem(arg, 0);
                b = NULL;
                break;
        case 2:
                v = array_borrowitem(arg, 0);
                b = array_borrowitem(arg, 1);
                if (isvar_real(v)) {
                        err_setstr(TypeError,
                                "base argument invalid when converting type %s",
                                typestr(v));
                        return ErrorVar;
                }
                break;
        default:
                err_maxargs(argc, 2);
                return ErrorVar;
        }

        if (isvar_complex(v)) {
                err_setstr(TypeError,
                           "%s type invalid for int().  Did you mean abs()?",
                           typestr(v));
                return ErrorVar;
        } else if (isvar_int(v)) {
                return VAR_NEW_REF(v);
        } else if (isvar_float(v)) {
                return intvar_new((long long)floatvar_tod(v));
        } else if (isvar_string(v) || isvar_bytes(v)) {
                int base;
                size_t pos;
                long long ival;

                if (b) {
                        if (!isvar_int(b)) {
                                err_setstr(TypeError,
                                        "base argument must be an integer");
                                return ErrorVar;
                        }
                        base = intvar_toi(b);
                        if (base < 2 || base > 36 || err_occurred()) {
                                err_clear();
                                err_setstr(ValueError,
                                           "Base argument %lld out of range",
                                           intvar_toll(b));
                                return ErrorVar;
                        }
                } else {
                        base = 0;
                }
                if (ll_from_strobj(v, base, &pos, &ival) == RES_ERROR
                    || pos != seqvar_size(v))
                        goto bad;
                return intvar_new(ival);

bad:
                err_setstr(ValueError,
                          "Cannot convert string %N base %d to int",
                          v, base);
                return ErrorVar;
        }

        err_setstr(TypeError,
                "Invalid type '%s' for int()", typestr(v));
        return ErrorVar;
}

static hash_t
int_hash(Object *i)
{
        /* XXX: Can the compiler optimize out this check? */
        if (sizeof(hash_t) >= sizeof(long long)) {
                return good_hash(V2I(i)->i);
        } else {
                return calc_object_hash_generic(i);
        }
}

Object *
intvar_new(long long initval)
{
        Object *ret = var_new(&IntType);
        V2I(ret)->i = initval;
        return ret;
}

/**
 * intvar_toi - Like intvar_toll, but set an exception if result
 *              does not fit in an integer
 * @v: A variable already confirmed to be an IntType var.
 * Return: Integer value of @v, or undefined if out of integer range.
 *      If err_occurred() is false, then return value is valid.
 */
int
intvar_toi(Object *v)
{
        long long lli = intvar_toll(v);
        if (lli < INT_MIN || lli > INT_MAX)
                err_setstr(ValueError, "Integer overflow");
        return (int)lli;
}

static const struct type_method_t int_methods[] = {
        {"bit_length", int_bit_length},
        {"bit_count",  int_bit_count},
        {"conjugate",  int_conjugate},
        {NULL, NULL},
};

static const struct operator_methods_t int_primitives = {
        .pow            = int_pow,
        .mul            = int_mul,
        .div            = int_div,
        .mod            = int_mod,
        .add            = int_add,
        .sub            = int_sub,
        .lshift         = int_lshift,
        .rshift         = int_rshift,
        .bit_and        = int_bit_and,
        .bit_or         = int_bit_or,
        .xor            = int_xor,
        .bit_not        = int_bit_not,
        .negate         = int_negate,
        .abs            = int_abs,
};

struct type_t IntType = {
        .flags  = OBF_NUMBER | OBF_REAL,
        .name   = "integer",
        .opm    = &int_primitives,
        .cbm    = int_methods,
        .mpm    = NULL,
        .sqm    = NULL,
        .size   = sizeof(struct intvar_t),
        .str    = int_str,
        .cmpz   = int_cmpz,
        .cmp    = int_cmp,
        .cmpeq  = int_cmpeq,
        .create = int_create,
        .hash   = int_hash,
};

