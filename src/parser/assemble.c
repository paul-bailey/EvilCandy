#include <evilcandy/typedefs.h>
#include <evilcandy/assemble.h>
#include <evilcandy/err.h>
#include <evilcandy/global.h>

#include <stdio.h>
#include <stdbool.h>

Object *
assemble_b(const char *filename, FILE *fp, Object *localdict)
{
        err_setstr(NotImplementedError, "New/experimental version not ready yet");
        return ErrorVar;
}

Object *
assemble_string_b(const char *str, bool eval_only)
{
        err_setstr(NotImplementedError, "New/experimental version not ready yet");
        return ErrorVar;
}

