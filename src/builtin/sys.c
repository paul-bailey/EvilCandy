#include <evilcandy/debug.h>
#include <evilcandy/vm.h>
#include <evilcandy/var.h>
#include <evilcandy/global.h>
#include <evilcandy/types/dict.h>
#include <evilcandy/types/string.h>
#include <evilcandy/types/tuple.h>
#include <evilcandy/err.h>
#include <internal/builtin/io.h>
#include <internal/builtin/sys.h>
#include <internal/init.h>
#include <internal/types/internal_types.h>
#include <internal/types/sequential_types.h>
#include <unistd.h>

/* FIXME: replace with gbl accessor functions */
#include <internal/global.h>

static Object *
sys_get_breadcrumbs(Frame *fr)
{
        Object *bc;
        if (vm_getargs(fr, "[!]{!}:breadcrumbs") == RES_ERROR)
                return ErrorVar;

        bc = gbl_borrow_breadcrumbs();
        bug_on(!bc);
        if (bc == ErrorVar)
                return ErrorVar;
        return tuplevar_from_stack(array_get_data(bc), seqvar_size(bc), false);
}

static Object *
sys_get_import_path(Frame *fr)
{
        Object *path;

        if (vm_getargs(fr, "[!]{!}:import_path") == RES_ERROR)
                return ErrorVar;

        path = gbl_borrow_import_path();
        bug_on(!path);
        if (path == ErrorVar)
                return ErrorVar;
        return tuplevar_from_stack(array_get_data(path),
                                   seqvar_size(path), false);
}

void
moduleinit_sys(void)
{
        Object *o, *k, *v, *ns;

        o = var_from_format("{O<xb>O<xb>}",
                            STRCONST_ID(breadcrumbs), sys_get_breadcrumbs, 0,
                            STRCONST_ID(import_path), sys_get_import_path, 0);
        /* Too early to fail gracefully */
        if (!o || o == ErrorVar)
                fail("Failed to create sys dictionary");

        v = evc_file_open(STDIN_FILENO, "<stdin>",
                          false, false, CODEC_UTF8, 1);
        bug_on(v == ErrorVar);
        k = stringvar_from_ascii("stdin");
        dict_setitem(o, k, v);
        VAR_DECR_REF(v);
        VAR_DECR_REF(k);

        v = evc_file_open(STDOUT_FILENO, "<stdout>",
                          false, false, CODEC_UTF8, 1);
        bug_on(v == ErrorVar);
        k = stringvar_from_ascii("stdout");
        dict_setitem(o, k, v);
        VAR_DECR_REF(v);
        VAR_DECR_REF(k);

        k = stringvar_from_ascii("stderr");
        v = evc_file_open(STDERR_FILENO, "<stderr>",
                          false, false, CODEC_UTF8, 1);
        bug_on(v == ErrorVar);
        dict_setitem(o, k, v);
        VAR_DECR_REF(v);
        VAR_DECR_REF(k);

        k = stringvar_from_ascii("sys");
        dict_setitem(GlobalObject, STRCONST_ID(_sys), o);
        ns = namespacevar_new(o, k);
        if (!ns || ns == ErrorVar)
                fail("Failed to create sys namespace");

        vm_add_global(k, ns);
        VAR_DECR_REF(k);

        VAR_DECR_REF(o);
        VAR_DECR_REF(ns);
}

Object *
sys_getitem(Object *key)
{
        Object *ret, *o;

        o = dict_getitem(GlobalObject, STRCONST_ID(_sys));
        bug_on(!o);
        ret = var_getitem(o, key);
        VAR_DECR_REF(o);
        return ret;
}

Object *
sys_getitem_cstr(const char *key)
{
        Object *ret, *okey;

        okey = stringvar_new(key);
        ret = sys_getitem(okey);
        VAR_DECR_REF(okey);
        return ret;
}
