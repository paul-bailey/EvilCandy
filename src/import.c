#include <evilcandy/assemble.h>
#include <evilcandy/debug.h>
#include <evilcandy/vm.h>
#include <evilcandy/err.h>
#include <evilcandy/errmsg.h>
#include <evilcandy/ewrappers.h>
#include <evilcandy/global.h>
#include <evilcandy/types/array.h>
#include <evilcandy/types/bytes.h>
#include <evilcandy/types/function.h>
#include <evilcandy/types/dict.h>
#include <evilcandy/types/number_types.h>
#include <evilcandy/types/string.h>
#include <internal/path.h>
#include <internal/import.h>
#include <internal/types/sequential_types.h>
#include <internal/type_registry.h>
#include <internal/global.h>

#include <sys/stat.h>
#include <string.h>

/* import runtime state */
struct gbl_import_subsys_t {
        Object *import_dict;
};

struct import_key_t {
        dev_t dev;
        ino_t ino;
};

enum {
        MODULE_ERROR = 0,
        MODULE_LOADING,
        MODULE_LOADED,
};

enum {
        MODIDX_VALUE = 0,
        MODIDX_STATE = 1,
        MODIDX_NAME = 2,
        MODULE_ARRAY_SIZE = 3,
};

static Object *
module_makekey(FILE *fp, const char *file_name)
{
        struct import_key_t key;
        struct stat statbuf;

        /*
         * Key imports by file identity rather than normalized path.
         * push_path() does no path-redundancy cleanup, so symlinks and hard
         * links can still name the same file different ways. fstat()
         * also lets us reject unsupported non-regular files after
         * opening.
         */
        if (fstat(fileno(fp), &statbuf) < 0) {
                err_errno("Cannot access '%s' properly", file_name);
                return ErrorVar;
        }
        /*
         * XXX REVISIT: Here I am limiting imports to just regular files,
         * but could it ever make sense to "import" a socket or pipe?
         */
        if ((statbuf.st_mode & S_IFMT) != S_IFREG) {
                err_setstr(NotImplementedError,
                           "cannot import '%s': currently only regular files are supported",
                           file_name);
                return ErrorVar;
        }
        memset(&key, 0, sizeof(key));
        key.dev = statbuf.st_dev;
        key.ino = statbuf.st_ino;
        return bytesvar_new((unsigned char *)&key, sizeof(key));
}

static Object *
compile_and_execute(Frame *fr, FILE *fp, const char *file_name)
{
        Object *xptr, *func, *ret;

        xptr = assemble(file_name, fp, NULL);
        fclose(fp);
        if (!xptr || xptr == ErrorVar) {
                if (!err_occurred()) {
                        err_setstr(RuntimeError,
                                   "Failed to import module '%s'", file_name);
                }
                return ErrorVar;
        }
        func = funcvar_new_user(xptr, NULL);
        VAR_DECR_REF(xptr);

        ret = vm_exec_func(fr, func, NULL, NULL);
        VAR_DECR_REF(func);
        return ret;
}

static void
module_cache_insert(Object *module, Object *key)
{
        enum result_t res;
        struct gbl_import_subsys_t *import;

        import = gbl_get_import_subsys();
        if (!import->import_dict)
                import->import_dict = dictvar_new();
        res = dict_setitem(import->import_dict, key, module);
        bug_on(res == RES_ERROR);
        (void)res;
}

static Object *
module_cache_lookup(Object *key)
{
        struct gbl_import_subsys_t *import;

        import = gbl_get_import_subsys();
        if (!import->import_dict)
                return NULL;
        return dict_getitem(import->import_dict, key);
}

/* Done early to catch cyclic loads */
static Object *
module_new(Object *key, const char *name)
{
        Object *mod, *stack[MODULE_ARRAY_SIZE];
        stack[MODIDX_VALUE] = VAR_NEW_REF(NullVar);
        stack[MODIDX_STATE] = intvar_new(MODULE_LOADING);
        stack[MODIDX_NAME] = stringvar_new(name);
        mod = arrayvar_from_stack(stack, MODULE_ARRAY_SIZE, true);

        module_cache_insert(mod, key);
        return mod;
}

static void
module_set(Object *module, Object *value, int state)
{
        Object **data;
        bug_on(!isvar_array(module));
        bug_on(seqvar_size(module) != MODULE_ARRAY_SIZE);
        data = array_get_data(module);
        VAR_DECR_REF(data[MODIDX_VALUE]);
        VAR_DECR_REF(data[MODIDX_STATE]);
        data[MODIDX_VALUE] = VAR_NEW_REF(value);
        data[MODIDX_STATE] = intvar_new(state);
}

static Object *
reimport(Object *module)
{
        Object *ret;
        int state = MODULE_ERROR;
        const char *name = "";
        enum result_t res;

        res = vm_getargs_sv(module, "[<*>is!]", &ret, &state, &name);
        bug_on(res == RES_ERROR);
        (void)res;

        if (state == MODULE_LOADED)
                return VAR_NEW_REF(ret);

        switch (state) {
        case MODULE_LOADING:
                err_setstr(RuntimeError, "cyclic load error");
                break;
        case MODULE_ERROR:
                err_setstr(RuntimeError,
                           "Cannot import %s: a previous initialization attempt failed",
                           name);
                break;
        default:
                DBUG("malformed module state %d", state);
                bug();
        }
        return ErrorVar;
}

/**
 * evc_import - Import a module
 * @fr: Frame to pass to interpreter while executing module code
 * @file_name: File name of the module.
 *
 * Return: Executed return value of the module at @file_name.  This may
 * be cached already, in which case the cached value will be returned.
 *
 * TODO: Add "force" flag if reimport() finds a matching module in a
 * MODULE_ERROR state.  It will be useful for interactive mode import
 * retries.
 */
Object *
evc_import(Frame *fr, const char *file_name)
{
        FILE *fp;
        Object *key, *ret, *mod;

        fp = push_path(file_name);
        if (!fp) {
                err_errno("Cannot access '%s' properly", file_name);
                return ErrorVar;
        }

        ret = ErrorVar;

        key = module_makekey(fp, file_name);
        if (key == ErrorVar) {
                fclose(fp);
                goto out_pop_path;
        }

        mod = module_cache_lookup(key);
        if (mod) {
                fclose(fp);
                ret = reimport(mod);
        } else {
                /*
                 * XXX: here name will be diagnostic only, so a
                 * platform-abstract notdir() function would be useful.
                 */
                mod = module_new(key, file_name);
                /* fp closed by compile_and_execute() */
                ret = compile_and_execute(fr, fp, file_name);
                if (ret == ErrorVar) {
                        /* Don't save ErrorVar in mod. state will tell */
                        module_set(mod, NullVar, MODULE_ERROR);
                } else {
                        module_set(mod, ret, MODULE_LOADED);
                }
        }

        VAR_DECR_REF(mod);
        VAR_DECR_REF(key);
out_pop_path:
        pop_path();
        return ret;
}

struct gbl_import_subsys_t *
import_init_gbl(void)
{
        /* nothing to do; dict will be created only if needed */
        return ecalloc(sizeof(struct gbl_import_subsys_t));
}

void
import_deinit_gbl(struct gbl_import_subsys_t *subsys)
{
        if (subsys->import_dict) {
                VAR_DECR_REF(subsys->import_dict);
                subsys->import_dict = NULL;
        }
        efree(subsys);
}

