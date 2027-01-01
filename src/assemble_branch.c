/*
 * Temporary hack while I rewrite the assembler.
 * assemble() calls installed assembler now.
 *      - assemble_a(), assemble_string_a(): Old assembler
 *      - assemble_b(), assemble_string_b(): New assembler, in progress
 */
#include <evilcandy/assemble.h>
#include <evilcandy/typedefs.h>
#include <internal/init.h>
#include <stdio.h>
#include <stdbool.h>

#define DEFAULT_ASSEMBLE_CB             assemble_a
#define DEFAULT_ASSEMBLE_STRING_CB      assemble_string_a

static Object *(*assemble_cb)(const char *, FILE *, Object *)
        = DEFAULT_ASSEMBLE_CB;
static Object *(*assemble_string_cb)(const char *, bool)
        = DEFAULT_ASSEMBLE_STRING_CB;

void
install_assembler(Object *(*assy)(const char *, FILE *, Object *),
                  Object *(*assy_str)(const char *, bool))
{
        assemble_cb = assy;
        assemble_string_cb = assy_str;
}

Object *
assemble(const char *filename, FILE *fp, Object *localdict)
{
        return assemble_cb(filename, fp, localdict);
}

Object *
assemble_string(const char *str, bool eval_only)
{
        return assemble_string_cb(str, eval_only);
}

