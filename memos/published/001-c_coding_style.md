# EVCMEM 001: C Coding Style

- Type: Process
- Status: Proposed
- Date: 2026-12-31
- Author: Paul Bailey

## 1. Abstract

This is a description of the desired (and for the most part, followed) C
programming style for EvilCandy.

## 2. General Principles

If you have read [Linux's C style guide](https://docs.kernel.org/process/coding-style.html),
then you are already half-way there.  It is *mostly* correct, insofar as it
favors the readability and simplicity of K&R style and has some excellent
naming conventions.  But there are some fundamental differences in my style.

EvilCandy's C code favors direct control flow, small helper functions, and
explicit ownership handling.  It prioritizes strict, verifiable guarantees
about program state and data rather than hiding complexity behind heavy layers
of interfaces or generic frameworks.

Do not try to outsmart the compiler.  Do not use cute tricks like Duff's
device.  Do not try to take advantage of undocumented hardware quirks,
oscillator arbitrage, legal loopholes, glitches in the Matrix, time echoes,
existential paradoxes, Schrödinger's cat, or the Mandela effect.
In other words, keep a copy of Kernighan and Plauger [^1] handy, lest your
hubris gets the better of you too.

Not all existing code follows these guidelines perfectly, but do not use that
as an excuse.

## 3. Common Project Helpers

Use existing project helpers and conventions:

- Use `emalloc`, `ecalloc`, `erealloc`, `efree`, `estrdup`, and related
  wrappers instead of raw allocation functions in interpreter code.  Do
  not call a stdlib memory-management function like `free` directly without
  good reason, and be sure to comment that good reason in the code.
- Use `bug_on()` for internal code assertions that should never fail no matter
  what invalid EvilCandy code is being interpreted.
- Return error values and set exceptions with `err_setstr()` (or one of its
  syntactic-sugar wrappers in `src/errmsg.c`) for user-visible or recoverable
  runtime errors.
- Use `VAR_INCR_REF()`, `VAR_DECR_REF()`, and `VAR_NEW_REF()` consistently for
  `Object *` ownership.

Tools under `tools/` are not a part of the EvilCandy binary and may use
ordinary libc allocation directly, but new runtime code should follow the
interpreter conventions.

## 4. Files and Includes

Use angle brackets when including project headers.

Use quotes when including a header in the local directory.

However, a header in the local directory is almost always the wrong
way of doing things.  If two files in the directory need a shared "private"
header, those private definitions are likely going to be useful to unit
test code as well, so instead place the header in an appropriate location
under `inc/internal/`.

Generated C code which is meant to be included by another C file rather
than linked—at best a necessary evil—should use one of the following name
conventions:

- `xxx_gen.h` — header-like definitions and functions declared `static inline`
- `xxx_gen.c.h` — executable C code

Headers use include guards, not `#pragma once`.  Since some headers in
different directories may have the same name, include guards should reflect
the full path from the `inc` directory.

```c
#ifndef EVILCANDY_TYPES_ARRAY_H
#define EVILCANDY_TYPES_ARRAY_H

...

#endif /* EVILCANDY_TYPES_ARRAY_H */
```

Use `extern` when forward-declaring public symbols in headers.

```c
extern Object *arrayvar_new(int n_items);
extern enum result_t array_append(Object *array, Object *child);
```

Except where common sense says otherwise, try to follow the rule of thumb
that each C module should have its corresponding header.

Small test programs whose sources are `tests/c/program_name/*.c` are an
exception to this.  They likely can get away with a single header
for the whole program, which is best situated as `inc/tests/program_name.h`.
In this case, group forward declarations of functions in the same C file
together and add a small comment above the functions naming which C file
they are in.

```c
/* snippets.c */
extern enum result_t test_snippets(void);

/* dict.c */
extern void test_dict(struct tap_t *tap);

/* locations.c */
extern void test_locations(struct tap_t *tap);
extern void test_unpack(struct tap_t *tap);
```

## 5. Indentation and Whitespace

Tabs are 8 characters.  Why would you even ask?

Replace tabs with spaces.  In Vim this is easy.  Add the line `set expandtab`
to your `.vimrc` file.  In Emacs you would...Idunno, write a thousand-line
elisp scri...actually, why the hell are you using Emacs?
[Ed man! !man ed](https://www.gnu.org/fun/jokes/ed-msg.txt).

Lines should be kept to within 80 columns.  (Some code in EvilCandy appears to
use a 73-column limit, but apparently we don't use IBM punched cards anymore.)
Wrap long lines as necessary to follow this rule.  Wrap long string literals as
well, but only at places where they make visual sense (such as after each `\n`); do
not wrap them if they only modestly violate the 80-character rule or if they
are string-literal arguments to `err_setstr()`.

Avoid using more than two adjacent blank lines.  As a visual separator, just
one blank line should do.

## 6. Braces and Control Flow

Use K&R-style braces for functions and control statements.

```c
static Object *
parseatomic(struct json_state_t *j)
{
        Object *child;

        if (j->recursion > 128)
                json_err(j, JE_RECURSION);
        ...
}
```

In a function definition, put the name of the function at the start of a new
line.  This is the one and only thing about GNU style that doesn't suck.
It makes grepping easier.

```c
static enum result_t
array_extend_one_item(Object *item, void *data)
{
        ...
}
```

Omit braces for simple one-line `if`, `while`, and `for` bodies.  And I mean
one-**line**.  If even a single statement line-wraps, put the braces back in.

```c
if (!dict)
        goto err;

while (s < end)
        hash = (hash * FNV_OFFSET) ^ *s++;
```

Use braces when a branch has multiple statements or when doing so improves
clarity in a larger block.

```c
if (size > at) {
        Object **src = &h->items[at];
        Object **dst = &h->items[at + n_items];
        size_t movsize = (size - at) * sizeof(Object *);
        memmove(dst, src, movsize);
}
```

`switch` and `case` keywords are flush with each other.

```c
switch (j->tok->t) {
case OC_INTEGER:
case OC_FLOAT:
        child = j->tok->v;
        break;
default:
        child = ErrorVar;
        json_err(j, JE_SYNTAX);
}
```

`goto` is acceptable for shared error handling or cleanup paths.  Use short,
descriptive labels such as `err:` or `resize:` and keep the target nearby.
`goto` may be used to break out of things like nested loops, but before you do
that, question whether your algorithm isn't what's at fault.

## 7. Names

Look at any file in the CPython source tree or any file written for Windows
before 1995 and do the exact opposite.  For naming variables, Linux is again
the best model.

Use lower_snake_case for functions and variables.  Use all caps for
enumeration constants and other constants, with underscores for clarity.

```c
static Object *vmframe_get_or_alloc(void);
struct json_state_t {
...
};
#define MAX_FREELIST_SIZE       64
enum {
        AF_STRICT       = 0x001,
        AF_RIGHT        = 0x002,
};
```

Keep function-scope variable names short.  If calling it `instance` instead
of `ins` is clearer, do so.  But don't get cute and abstract; in a for loop,
its name is `i`, not `iterator` (especially since "iterator" is a special thing
in EvilCandy!).  Calling a return value `ret` is conventional enough, but beware
of confusing scenarios such as when a variable `res` checks a function return
and (in the same function) another variable `ret` holds a return value.
Calling a C-string `s` is fine; enough people do that; but note that existing
convention in EvilCandy holds that `s` is an incrementing pointer while `buf`
or `line` is typically the start of the buffer or line.

Do not embed the type in the variable name.

## 8. Typedefs, Enums, and Other Custom Types

**Typedefs** should be used for only two purposes:

1. An integer type whose width and/or signedness must be specified, or
   (on rarer occasions) a bitfield which is more complicated than a simple group
   of flag enumerations.
2. A function pointer type, but *only* when writing out the function pointer
   type proper is too cumbersome.  This is rare.

EvilCandy also typedefs opaque objects, but *do not do this.*  I don't want a
surfeit of opaque objects obfuscating the code.  Adding another one should be
treated like a big deal...an EVCMEM should justify it.  Use explicit,
non-typedef'd structs instead of opaque objects, and embrace the verbosity.

Other than case 2 above, **NEVER TYPEDEF A POINTER**.

If a variable is declared an **enumeration** type, e.g. `enum result_t`, it
should only ever store an enumerated value.  Do not follow the example of some
older bad code and embed information (such as a positive calculated integer
value) into the same variable that could also hold `RES_ERROR`.

Do not think it fussy or excessively verbose to declare a variable as
`enum typename_t` instead of just `int`.  It's free documentation.

The **naming conventions** for types are as follows:

- `thing_t` for the first kind of acceptable typedef
- `thingfunc_t` for the second kind of acceptable typedef
- `Thing` for an opaque object
- `struct thing_t` for a struct
- `enum thing_t` for an enumeration

Yeah, yeah, I know that POSIX reserves the `_t` suffix for system types, but
they were (expletive) for doing that.  The `_t` naming convention is naturally
better suited for custom types, since they dominate large programs.

```
/* Use natural intuition to decide which line is clearer */
option option;
option_t option;
```

Use standard C types where no preferred project type exists.  Due to
variations between some platforms' implementations of supposedly standard C
functions (mostly the ones listed in `stdlib.h`), EvilCandy is implementing
an increasing number of them here in this source tree.  But aside from that
qualification, do not reinvent the standard C library.  `stdint.h` and
`stdbool.h` are especially useful for desired typedefs.  Do **NOT** make a
typedef like `typedef unsigned int u32;`!!

### 8.1. Writing Pointers and Declarations

Attach `*` to the declarator, not the base type.

```c
Object *obj;
struct var_mem_t *vm;
```

Declare locals at the top of the scope where they are needed.  If a variable
is not needed except inside the body of an `if` statement, declare it there
rather than at the top of the function.  Exception: when a function gets so
complicated that you accidentally redeclare a variable in a different scope
of the same function; this is legal in C but error-prone as all hell.  In that
case, either place the variable at the top of the function or rethink why you
wrote such a damn overcomplicated function to begin with.

Use `sizeof(*ptr)` when allocating an object through a pointer.

```c
new_array = ecalloc(nr_elem * sizeof(*new_array));
```

## 9. Functions

Keep functions focused.  Use file-local helpers to keep them manageable.
Always declare these helpers `static` if they are not needed outside the file.
Do not declare a static helper `inline` unless it is only a line or two;
otherwise let the compiler decide whether or not to inline it.

## 10. Comments and Documentation

For API functions, kernel-doc style is preferred.  Do not go overboard with
sigils and such; these comments will not be parsed.  I simply find that
kernel-doc style tends toward easy-to-read comments.

Regular multi-line comments have the following shape.

```c
/*
 * This is a multi-line comment.
 * Very similar to Linux style, isn't it?
 */
```

Do not use C++-style single-line comments (using `//`).
Always use `/*...*/`, even for single-line comments.

Do not turn your comments into code.  Code is for machines but comments are
for humans.  Do not add modelines to C files.
And **NEVER NEVER NEVER** write comments that look like this:

```c
/**
 * @{
 */
...
/**
 * @}
 */
```

Be sparing with comments like `XXX`, `TODO`, or `FIXME`.  These are better
placed in GitHub issues. They are likely to grow stale as an issue is fixed.

Instead of repeating what has been written elsewhere,
a comment could refer to the external source.
Two cases particular to EvilCandy:

- A FIXME or TODO almost always has a corresponding GitHub issue, so instead of
  rewriting the issue in a comment, write something like:

  ```c
  /* FIXME: See issue #87 */
  ```

  The convention of referring to a GitHub issue as `#` followed by a number is
  preferred.  It is easy to grep to remove stale comments after an issue is
  fixed.  Writing `issue` before it makes it even clearer.

- Some comments need to provide a rationale for strange or unusual code, but if
  the rationale has been provided by an EVCMEM, the comment could be reduced to
  something like:

  ```c
  /* See EVCMEM 051 7.4 for why we do this */
  ```

  Use the convention of `EVCMEM` followed by its number, and optionally by the
  section to cite.

  Likewise, if a broadly known document does a better job than you can of
  explaining your work, cite the document rather than try to explain it
  yourself.  A comment may benefit from referring to an RFC or to a well-known
  programming book.  Follow conventions but be abbreviated where you can.  Most
  programmers can easily decipher "Knuth TAOCP 4a 7.2.1.2" without having to
  guess what "TAOCP" stands for.

## 11. Memory and Object Ownership

Most interpreter allocation should go through the EvilCandy wrappers:

```c
ptr = emalloc(size);
ptr = erealloc(ptr, new_size);
efree(ptr);
```

`efree()` expects a non-NULL pointer.  Check for NULL before calling it if NULL
is possible.

For `Object *`, be explicit about reference ownership:

- `VAR_INCR_REF(obj)` creates an owned reference.
- `VAR_DECR_REF(obj)` consumes an owned reference.
- `VAR_NEW_REF(obj)` returns `obj` after incrementing its reference count.
- Functions named `borrow...` normally return a borrowed reference and should
  document and implement that contract carefully.

When storing an `Object *` in a container, increment the reference unless the
called API explicitly consumes one.

```c
VAR_INCR_REF(children[i]);
h->items[j++] = children[i];
```

When removing objects from containers, decrement references before overwriting or
discarding the slots.

```c
for (i = at; i < at + n_items; i++)
        VAR_DECR_REF(h->items[i]);
```

## 12. Error Handling and Assertions

Use `bug_on()` for internal programmer errors and impossible states.

```c
bug_on(!isvar_array(array));
bug_on(idx >= seqvar_size(array));
```

Use runtime error helpers for user-visible failures.

```c
if (h->lock) {
        err_locked();
        return RES_ERROR;
}
```

If a called function returns `RES_ERROR`, assume an exception has been set;
propagate the error upstream.  If you set a return value to `RES_ERROR` for
an error encountered in your own function, you must set the exception.
Exceptions are set or "raised" by calling `err_setstr()` or one of its
syntactic-sugar wrappers in `src/errmsg.c`.

`RES_ERROR` and `ErrorVar` mean the same thing: an error has been encountered
and an exception has been set.  `ErrorVar` is the error return value for
functions returning an object handle and `RES_ERROR` is the error return value
for functions returning an enumeration of type `enum result_t`.

Do not raise an exception and return NULL.  An example use of NULL as a return
value is to mean "item not found".  In some contexts this is not an error.
If it is an error, return ErrorVar or, if the pointer is not an object handle
type, return `RES_ERROR` and use a by-reference argument for the search result.

If a called function could return `RES_ERROR_NORAISE`, the caller should
intercept this and decide what to do.  `RES_ERROR_NORAISE`
is intended for two cases: a result is an error in some circumstances and not
in others, or two different callers wish to set the exception themselves, to
make the error's high-level meaning clearer.  So do not propagate
`RES_ERROR_NORAISE` upstream unless you know the cause of it and have included
it in your own function's documentation.  But always propagate `RES_ERROR`.

## 13. Preprocessor Style

Do not use macros where an enumeration will do.  Otherwise, use them sparingly
and as locally as possible.  Keep function-like macros parenthesized and use
`do { ... } while (0)` for multi-statement macros.

For no-op macros (perhaps where an action is taken in debug mode and not taken
in release mode), use `(void)0`.

```c
#define REGISTER_ALLOC(x) do { (void)0; } while (0)
```

Keep `#if` / `#else` / `#endif` comments when the block is nontrivial.

```c
#else /* !DBUG_REPORT_VARS_ON_EXIT */
...
#endif /* !DBUG_REPORT_VARS_ON_EXIT */
```

## 14. Structs

Put private structs in `.c` files or internal headers.  Public headers should
expose only what callers need.

## 15. References

[^1]: Kernighan and Plauger, *The Elements of Programming Style*, second ed.  New York: McGraw Hill, 1978.
