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
#include <internal/type_registry.h>
#include <internal/types/number_types.h>
#include <lib/helpers.h>

#include <math.h>
#include <string.h>

#define V2F(v)  ((struct floatvar_t *)(v))

/*
 * 'bug' because code in var.c ought to have trapped
 * non-number before calling us.
 */
#define DOUBLE(v, d) do {                       \
        if (isvar_float(v))                     \
                d = floatvar_tod(v);            \
        else if (isvar_int(v))                  \
                d = (double)intvar_toll(v);     \
        else {                                  \
                d = 0.0; /* happy, compiler? */ \
                bug();                          \
        }                                       \
} while (0)

Object *
floatvar_new(double v)
{
        Object *ret = var_new(&FloatType);
        V2F(ret)->f = v;
        return ret;
}

static Object *
float_pow(Object *a, Object *b)
{
        double fa, fb;
        DOUBLE(a, fa);
        DOUBLE(b, fb);

        /*
         * Try to prevent any 'nan' answers.
         *
         * Cody & Waite, _Software Manual for the Elementary Functions_
         * was shockingly unhelpful here.
         */
        if (fa < 0.0 && fb != floor(fb)) {
                bug_on(!ComplexType.opm || !ComplexType.opm->pow);
                return ComplexType.opm->pow(a, b);
        }

        if (fa == 0.0) {
                if (fb < 0.0) {
                        err_setstr(NumberError,
                                "0 ** Negative number would divide by zero");
                        return ErrorVar;
                }
        }

        return floatvar_new(pow(fa, fb));
}

static Object *
float_mul(Object *a, Object *b)
{
        double fa, fb;
        DOUBLE(a, fa);
        DOUBLE(b, fb);
        return floatvar_new(fa * fb);
}

static Object *
float_div(Object *a, Object *b)
{
        double fa, fb;
        DOUBLE(a, fa);
        DOUBLE(b, fb);

        if (fb == 0.0) {
                err_setstr(NumberError, "Divide by zero");
                return ErrorVar;
        }

        return floatvar_new(fa / fb);
}

static Object *
float_mod(Object *a, Object *b)
{
        double fa, fb;
        DOUBLE(a, fa);
        DOUBLE(b, fb);

        if (fb == 0.0) {
                err_setstr(NumberError, "Modulo by zero");
                return ErrorVar;
        }

        return floatvar_new(fmod(fa, fb));
}

static Object *
float_add(Object *a, Object *b)
{
        double fa, fb;
        DOUBLE(a, fa);
        DOUBLE(b, fb);
        return floatvar_new(fa + fb);
}

static Object *
float_sub(Object *a, Object *b)
{
        double fa, fb;
        DOUBLE(a, fa);
        DOUBLE(b, fb);
        return floatvar_new(fa - fb);
}

static enum result_t
float_cmp(Object *a, Object *b, int *result)
{
        double fa, fb;
        DOUBLE(a, fa);
        DOUBLE(b, fb);
        /*
         * FIXME: double has a 52-bit mantissa (53 bits of precision),
         * so when comparing a double with any integer <= (1ull << 53),
         * we could get a false match.
         */
        *result = OP_CMP(fa, fb);
        return RES_OK;
}

static enum result_t
float_cmpeq(Object *a, Object *b, bool *result)
{
        double fa, fb;
        DOUBLE(a, fa);
        DOUBLE(b, fb);
        *result = (fa == fb);
        return RES_OK;
}

static bool
float_cmpz(Object *a)
{
        return fpclassify(V2F(a)->f) == FP_ZERO;
}

static Object *
float_negate(Object *a)
{
        return floatvar_new(-(V2F(a)->f));
}

static Object *
float_abs(Object *a)
{
        return floatvar_new(fabs(V2F(a)->f));
}

static Object *
float_str(Object *a)
{
        char buf[25 + 17];
        double d = V2F(a)->f;
        int i, len;

        memset(buf, 0, sizeof(buf));

        /* Handle some picky stuff first */
        if (isnan(d)) {
                strcpy(buf, "nan");
                goto done;
        } else if (isinf(d)) {
                double dab = fabs(d);
                if (dab == d)
                        strcpy(buf, "inf");
                else
                        strcpy(buf, "-inf");
                goto done;
        }

        len = evc_sprintf(buf, sizeof(buf), "%.17g", d);
        bug_on(len >= sizeof(buf));

        /*
         * We want '%g' instead of '%f' because for very large or very
         * small numbers, true precision will be lost in the expression.
         * We want '%g' instead of '%e' because guaranteeing scientific
         * notation is harder to read intuitively for small, say two- or
         * thee-digit numbers.
         *
         * The only pitfall of '%g' is that if nothing is beyond the
         * decimal, the result could be interpreted back as an integer.
         * So check if that's the case and add '.0' to the end if needed.
         * The '#' **should** take care of it for me, but I don't trust
         * that.
         */
        for (i = 0; i < len; i++) {
                if (buf[i] == '.' || buf[i] == 'e' || buf[i] == 'E')
                        break;
        }

        if (i == len) {
                bug_on(i >= sizeof(buf) - 2);
                buf[i++] = '.';
                buf[i++] = '0';
                buf[i++] = '\0';
                bug_on(i > sizeof(buf));
        }

done:
        return stringvar_new(buf);
}

static hash_t
calc_float_hash(Object *obj)
{
        bug_on(!isvar_float(obj));
        return double_hash(floatvar_tod(obj));
}

static Object *
float_conjugate(Frame *fr)
{
        Object *self;

        if (vm_getargs(fr, "<f>[!]{!}:conjugate", &self) == RES_ERROR)
                return ErrorVar;
        return VAR_NEW_REF(self);
}

static enum result_t
dbl_from_strobj(Object *str, size_t *pos, double *reslt)
{
        double d;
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

static Object *
float_create(Frame *fr)
{
        size_t argc;
        Object *args, *arg;

        if (vm_getargs(fr, "<[]>{!}:float", &args) == RES_ERROR)
                return ErrorVar;
        argc = seqvar_size(args);
        if (argc > 1) {
                err_maxargs(seqvar_size(args), 1);
                return ErrorVar;
        } else if (argc == 0) {
                return floatvar_new(0.0);
        }
        arg = array_getitem(args, 0);
        bug_on(!arg);
        VAR_DECR_REF(arg); /* just borrowing */

        if (isvar_float(arg)) {
                return VAR_NEW_REF(arg);
        } else if (isvar_int(arg)) {
                double d = (double)intvar_toll(arg);
                return floatvar_new(d);
        } else if (isvar_string(arg) || isvar_bytes(arg)) {
                size_t pos;
                double d;
                /*
                 * FIXME: does not distinguish between "overflow"
                 * and "cannot interpret"
                 */
                if (dbl_from_strobj(arg, &pos, &d) == RES_ERROR)
                        goto badstring;
                if (pos != seqvar_size(arg))
                        goto badstring;
                return floatvar_new(d);
        } else {
                err_setstr(TypeError,
                           "Expected real number or string but got '%s'",
                           typestr(arg));
                return ErrorVar;
        }

badstring:
        err_setstr(ValueError, "Could not parse as float: %N", arg);
        return ErrorVar;
}

static const struct type_method_t float_methods[] = {
        {"conjugate", float_conjugate},
        {NULL, NULL},
};

static const struct operator_methods_t float_primitives = {
        .pow            = float_pow,
        .mul            = float_mul,
        .div            = float_div,
        .mod            = float_mod,
        .add            = float_add,
        .sub            = float_sub,
        .negate         = float_negate,
        .abs            = float_abs,
};

struct type_t FloatType = {
        .flags  = OBF_NUMBER | OBF_REAL,
        .name   = "float",
        .opm    = &float_primitives,
        .cbm    = float_methods,
        .size   = sizeof(struct floatvar_t),
        .str    = float_str,
        .cmp    = float_cmp,
        .cmpz   = float_cmpz,
        .cmpeq  = float_cmpeq,
        .create = float_create,
        .hash   = calc_float_hash,
};

