/*
 * XXX: Should be src/types/namespace.c instead of src/namespace.c, except
 * that it doesn't use its own struct type_t.
 */
#include <evilcandy/var.h>
#include <evilcandy/global.h>
#include <evilcandy/types/class.h>
#include <internal/type_protocol.h>
#include <internal/types/internal_types.h>

/**
 * namespacevar_new - Create a new namespace object.
 * @dict:       Dictionary of namespace members.
 * @name:       Borrowed namespace name: a string, or NullVar or NULL
 *              for an anonymous namespace. No reference is consumed,
 *              on either success or failure.
 *
 * Return: A namespace instantiation or ErrorVar if error.
 *
 * This is actually just a wrapper for creating a new instance object,
 * but one whose function-like attributes are not bound to the owner.
 * Useful for things like modules, which aren't meant to be thought of
 * as class instantiations.
 */
Object *
namespacevar_new(Object *dict, Object *name)
{
        Object *type, *ns;

        if (name == NullVar)
                name = NULL;

        type = typevar_new_intl(NULL, dict, name);
        if (type == ErrorVar)
                return ErrorVar;
        ((struct type_t *)type)->flags
                |= OBF_NO_BIND_FUNCTION_ATTRS;
        ns = instancevar_new(type, NULL, NULL, false);
        VAR_DECR_REF(type);
        return ns;
}
