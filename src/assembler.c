/*
 * 2025 update... I've been reading Aho/Ullman and now I see just how
 * hillbilly this file is.  Please don't look at it, it's embarrassing.
 *
 * FIXME: This whole file!  It parses, compiles, and assembles all at the
 * same time.  Aside from a few optimizations and function-and-label
 * resolutions in assemble_post.c, it does not separate any of the three
 * stages apart from each other.  It doesn't distinguish them, either; it
 * calls everything assemble_this, assemble_that, when it should say
 * parse_this or compile_that.
 *
 * The entry point is assemble().  The result will be a compiled XptrType
 * object to execute.  Since files are thought of as big functions nesting
 * little functions, multiple XptrType objects will likely be compiled in
 * one go.  The entry-point XptrType object will be the one returned. (See
 * big comment in xptr.h how these link to each other.)
 *
 * For a statement like
 *              let a = (x + y.z() * 2.0);
 * the parser's entry point is assemble_stmt().
 * The part to the right of the "="
 *              (x + y.z() * 2.0)
 * is evaluated starting at assemble_expr().
 *
 * Some other frequent helper functions:
 *      add_instr
 *              Append a new instruction
 *      ainstr_XXXX
 *              Wrap add_instr with some other stuff that needs to get done
 *      as_XXXX
 *              Little helper function
 *      assemble_XXXX
 *              BIG helper function!
 *      [^a].*_XXXX
 *              Poorly chosen function name :)
 */
#include <evilcandy/assemble.h>
#include <evilcandy/global.h>
#include <evilcandy/compiler.h>
#include <evilcandy/err.h>
#include <evilcandy/ewrappers.h>
#include <evilcandy/types/array.h>
#include <evilcandy/types/dict.h>
#include <evilcandy/types/tuple.h>
#include <evilcandy/types/number_types.h>
#include <internal/type_registry.h>
#include <internal/token.h>
#include <internal/assemble.h>
#include <internal/types/xptr.h>
#include <internal/types/string.h>
#include <internal/types/internal_types.h>

#include <limits.h>

#if DBUG_PROFILE_LOAD_TIME
# include <time.h>
#endif

/*
 * The @flags arg used in some of the functions below.
 * @FE_CONTINUE: We're the start of a loop where 'continue' may
 *          break us out.
 * @FE_TOP: Two things must be true: 1. We're in interactive mode
 *          or string mode, AND 2. we're at the top-level statement
 * @FE_CHECKTUPLE: Used by assemble_expr() to determine whether
 *          it should check if an expression is followed by a
 *          comma and, if so, build a tuple.  This supports lazy
 *          tuple expressions that don't use parentheses.
 * @FE_EVALONLY: If set, only parse evaluation expressions.
 * @FEE_MASK: (flags & FEE_MASK) create one of the three
 *          mutually-exclusive arguments to assemble_primary_elements()
 * @FEE_EVAL: Call to assemble_primary_elements from expression.
 *          Elements are to be treated as read-only, assignment
 *          operators are not allowed.
 * @FEE_ASGN: Call to assemble_primary_elements from statement.
 *          Check for assignment operators.
 * @FEE_DEL: Call to assemble_primary_elements from statement.
 *          At the final element in the 'a.b.c...' expression,
 *          Add instruction to delete that one.
 */
enum {
        FE_CONTINUE     = 0x02,
        FE_TOP          = 0x04,
        FE_SKIPNULLASSIGN=0x08,
        FE_CHECKTUPLE   = 0x10,
        FE_EVALONLY     = 0x20,

        /*
         * bits 8-9, three mutually-exclusive arguments to
         * assemble_primary_elements.
         */
        FEE_EVAL        = 0x000, /* use with FEE_MASK */
        FEE_ASGN        = 0x100,
        FEE_DEL         = 0x200,
        FEE_MASK        = 0x300,
};

enum {
        AE_GEN = 1,
        AE_BADTOK,
        AE_EXPECT,
        AE_OVERFLOW,

        AE_PAR,
        AE_LAMBDA,
        AE_BRACK,
        AE_BRACE,

        AE_PARSER,
};

enum { FUNC_INIT = 1 };

static int assemble_expr(struct assemble_t *a, unsigned int flags);
static int assemble_stmt(struct assemble_t *a, unsigned int flags,
                         int continueto);
static int assemble_expr5_atomic(struct assemble_t *a);
static int assemble_primary_elements(struct assemble_t *a,
                                     unsigned int flags);

static inline int
as_next_funcno(struct assemble_t *a)
{
        return a->func++;
}

static inline token_pos_t
as_savetok(struct assemble_t *a, struct token_t **tok)
{
        if (tok)
                *tok = a->oc;
        return token_get_pos(a->prog);
}

static inline struct token_t *
as_pos2tok(struct assemble_t *a, token_pos_t pos)
{
        /*
         * minus one because @pos is a return value of as_savetok().
         * The token returned from token_get_pos() will have been
         * incremented.
         */
        return get_tok_at(a->prog, pos - 1);
}

/* conclude what you started with as_frame_take() */
static void
as_frame_restore(struct assemble_t *a, struct as_frame_t *fr)
{
        list_add_tail(&fr->list, &a->active_frames);
        a->fr = fr;
}

/* Where swap can't be used due to recursion
 * going back to child instead of grandparent
 */
static struct as_frame_t *
as_frame_take(struct assemble_t *a)
{
        struct as_frame_t *parent, *child;

        child = a->fr;
        bug_on(!child);
        parent = list2frame(child->list.prev);

        /*
         * If we're the immediate child of top-level, there's no good
         * reason to be doing this, so tell caller "no"
         */
        if (&parent->list == &a->active_frames)
                return NULL;

        list_remove(&child->list);
        a->fr = parent;

        return child;
}

static void
as_unlex(struct assemble_t *a)
{
        unget_tok(a->prog, &a->oc);
}

WARN_UNUSED_RESULT static int
as_lex(struct assemble_t *a)
{
        /* if err, get_tok should have set exception */
        return get_tok(a->prog, &a->oc);
}

/* Return true if a->oc is an identifier matching @expect */
static bool
as_curtok_is_softkey(struct assemble_t *a, const char *expect)
{
        const char *s;

        if (!a->oc || a->oc->t != OC_IDENTIFIER)
                return false;
        bug_on(!a->oc->v || !isvar_string(a->oc->v));
        s = string_cstring(a->oc->v);

        /* if this, then tokenizer wouldn't call it an IDENTIFIER */
        bug_on(strlen(s) != string_nbytes(a->oc->v));

        return strcmp(s, expect) == 0;
}

static void
err_ae_expect(struct assemble_t *a, int exp)
{
        err_setstr(SyntaxError, "expected '%s' but got '%s'",
                   token_name(exp), token_name(a->oc->t));
}

static void
err_ae_brack(void)
{
        err_setstr(SyntaxError, "unbalanced bracket");
}

static void
err_ae_par(void)
{
        err_setstr(SyntaxError, "unbalanced parenthesis");
}

static void
err_ae_brace(void)
{
        err_setstr(SyntaxError, "unbalanced brace");
}

WARN_UNUSED_RESULT static int
as_errlex(struct assemble_t *a, int exp)
{
        if (as_lex(a) < 0)
                return -1;
        if (a->oc->t != exp) {
                err_ae_expect(a, exp);
                return -1;
        }
        return 0;
}

static inline token_pos_t
as_swap_pos(struct assemble_t *a, token_pos_t pos)
{
        int status;
        token_pos_t ret = token_swap_pos(a->prog, pos);
        as_unlex(a);
        status = as_lex(a);
        bug_on(status < 0);
        (void)status;
        return ret;
}

/* return true if variable is in our locals dict */
static bool
as_is_ialocal(struct assemble_t *a, Object *name)
{
        bool has;
        enum result_t status;

        if (!a->localdict)
                return false;
        bug_on(!isvar_string(name));

        status = var_hasitem(a->localdict, name, &has);
        bug_on(status == RES_ERROR);
        return has;
}

static enum result_t
as_closure_seek(struct assemble_t *a, Object *name, int *idx)
{
        ssize_t t_idx;
        if (array_indexof(a->fr->af_closures, name, &t_idx) == RES_ERROR)
                return RES_ERROR;
        if (t_idx > INT_MAX || t_idx < INT_MIN) {
                err_setstr(SyntaxError, "Cannot support %lld closures",
                                (long long)t_idx);
                return RES_ERROR;
        }
        *idx = (int)t_idx;
        return RES_OK;
}

/*
 * DOC: localmap_xxx() Helper Functions and Scope Visibility Stuff:
 *
 * Scope at the sub-function level--that is, using braces or program-flow
 * loops to limit a local variable's scope--is sort of an illusion in
 * EvilCandy.  The assembler manages it by simply preventing compilation
 * of instructions that would access out-of-scope variables; however, the
 * variables will still remain on the stack during the entirety of a
 * function's execution, whether they remain in scope or not, and not get
 * cleared until the function completes.
 *
 * .af_locals is the assembler's stack of variable names, growing and
 * shrinking while assembling a function, so that we know whether a name
 * exists in scope or not.  It has a parallel array, .af_localmap, which
 * translates an index in .af_locals to the actual stack index where the
 * variable will exist on the stack during runtime.  .af_nlocals keeps
 * track of how the runtime stack will grow. .af_names is its parallel,
 * used for debug purposes; it is an array of the names as they will
 * appear on the stack; it could contain the same name twice, then, in
 * the case of code like this:
 *
 *      {
 *              let x;
 *      }
 *      {
 *              let x;
 *      }
 *
 * Here, .af_names would then contain at least two entries matching 'x',
 * while .af_locals will still always have either one or zero entries
 * matching 'x'.
 *
 * The algorithm is this:
 *
 * When declaring variable:
 *      o Ensure its name is not in .af_locals, then append it.
 *      o Append an index number in .af_localmap equal to .af_nlocals
 *      o Append its name to .af_names for disassembly, etc.
 *      o Increment .af_nlocals by one
 *
 * When leaving a block statement or loop:
 *      o Shrink .af_locals to the appropriate spot
 *      o Shrink .af_localmap by the same amount
 *      o keep .af_nlocals and .af_names as they are
 *
 * This way, any newly declared variable will be assigned a new index
 * without clobbering an old variable.
 *
 * XXX: More memory-efficient to break .af_names into an array of 'short'
 * indices into a list of non-duplicate names.
 *
 * XXX: Non-clobbering is easy, but is it necessary?  The only bad effect
 * of clobbering is we'd have to give up the debug-usefulness of
 * .af_names, not that it's really that useful. On the other hand,
 * clobbering improves the chance that some variables will be freed
 * earlier when they are no longer needed, and it reduces stack usage.
 */

static size_t
localmap_size(struct assemble_t *a)
{
        return buffer_size(&a->fr->af_localmap) / sizeof(int);
}

/*
 * Helper to as_symbol_seek.  Convert a current-namespace index into the
 * actual stack position of a named local variable.
 * @idx is an index in a->fr->af_locals
 */
static int
localmap_idx(struct assemble_t *a, int idx)
{
        int *arr = (int *)(a->fr->af_localmap.s);
        bug_on(!arr);
        bug_on(idx >= localmap_size(a));
        bug_on(idx > arr[idx]);
        idx = arr[idx];
        bug_on(idx >= a->fr->af_nlocals);
        return idx;
}

static void
localmap_pop(struct assemble_t *a)
{
        struct buffer_t *b = &a->fr->af_localmap;
        bug_on(b->p < sizeof(int));
        b->p -= sizeof(int);
}

static void
localmap_push(struct assemble_t *a, int idx)
{
        buffer_putd(&a->fr->af_localmap, &idx, sizeof(int));
}

static void
assemble_frame_push(struct assemble_t *a, long long funcno, Object *name)
{
        struct as_frame_t *fr;

        fr = emalloc(sizeof(*fr));
        memset(fr, 0, sizeof(*fr));

        fr->af_locals   = arrayvar_new(0);
        fr->af_closures = arrayvar_new(0);
        fr->af_rodata   = arrayvar_new(0);
        fr->af_names    = arrayvar_new(0);
        fr->af_funcname = name ? VAR_NEW_REF(name) : NULL;
        /* memset did this, but just in case buffer.c internals change... */
        buffer_init(&fr->af_localmap);
        buffer_init(&fr->af_labels);
        buffer_init(&fr->af_instr);
        buffer_init(&fr->af_locations);

        fr->funcno = funcno;
        fr->line = a->oc ? a->oc->start_line : 1;

        list_init(&fr->list);
        list_add_tail(&fr->list, &a->active_frames);

        a->fr = fr;
}

/*
 * This doesn't destroy the frame.
 * It just removes the frame from the 'active' list.
 */
static void
assemble_frame_pop(struct assemble_t *a)
{
        struct as_frame_t *fr = a->fr;
        bug_on(list_is_empty(&a->active_frames));

        /*
         * first to start will be last to finish, so prepending these
         * instead of appending them will make it easier to put the entry
         * point first.
         */
        list_remove(&fr->list);
        list_add_front(&fr->list, &a->finished_frames);

        if (!list_is_empty(&a->active_frames))
                a->fr = list2frame(a->active_frames.prev);
}

/* arg may be NULL, it's the arg1 for LOAD/ASSIGN commands & such */
static enum result_t
as_symbol_seek(struct assemble_t *a, Object *name, int *arg, int *result)
{
        ssize_t i;
        int targ;
        struct as_frame_t *fr = a->fr;

        bug_on(!name || !isvar_string(name));
        /*
         * In the case of .af_locals, we search backwards, since locals
         * inside the current program flow block "{...}" take precedence
         * over higher-up locals.
         *
         * FIXME: Actually, that's wishful thinking.  We're also called
         * from as_add_local(), so stack-variable shadowing is prohibited
         * anyway.
         */
        if (array_rindexof(fr->af_locals, name, &i) == RES_ERROR)
                return RES_ERROR;
        if (i >= 0) {
                i = localmap_idx(a, i);
                targ = IARG_PTR_FP;
                goto found;
        }
        if (array_indexof(fr->af_closures, name, &i) == RES_ERROR)
                return RES_ERROR;
        if (i >= 0) {
                targ = IARG_PTR_CP;
                goto found;
        }
        *result = -1;
        return RES_OK;
found:
        if (arg)
                *arg = targ;
        *result = i;
        return RES_OK;
}

static void
add_instr(struct assemble_t *a, int code, int arg1, int arg2)
{
        instruction_t ii;

        bug_on((unsigned)code > 255);
        bug_on((unsigned)arg1 > 255);
        /* XXX: This is an error, not a bug */
        bug_on(arg2 >= 32768 || arg2 < -32768);

        ii.code = code;
        ii.arg1 = arg1;
        ii.arg2 = arg2;

        buffer_putd(&a->fr->af_instr, &ii, sizeof(ii));
}

/* "Yield" statements make us do this */
static void
insert_instr_at_bottom(struct assemble_t *a, int code, int arg1, int arg2)
{
        instruction_t ii, *instrs;
        ssize_t i, n;
        unsigned short *labels;

        /* first append it to make sure there's room */
        add_instr(a, code, arg1, arg2);

        /* now shift everything over and put the top onto the bottom */
        n = as_frame_ninstr(a->fr);
        instrs = (instruction_t *)a->fr->af_instr.s;
        ii = instrs[n - 1];
        for (i = n - 1; i >= 1; i--)
                instrs[i] = instrs[i - 1];
        instrs[0] = ii;

        /* Every label now needs to be one higher */
        n = as_frame_nlabel(a->fr);
        labels = (unsigned short *)a->fr->af_labels.s;
        for (i = 0; i < n; i++)
                labels[i] += 1;
}

/*
 * The assumption here is:
 *      1. @jmp is a return value from a prev. call to as_next_label
 *      2. You are inserting this BEFORE you add the next opcode.
 * If either are untrue, all hell will break loose when the disassembly
 * begins to execute.
 */
static int
as_set_label(struct assemble_t *a, int jmp)
{
        unsigned long val = as_frame_ninstr(a->fr);
        if (val > 32767) {
                err_setstr(RangeError,
                           "Cannot compile: instruction set too large for jump labels");
                return -1;
        }
        assemble_frame_set_label(a->fr, jmp, val);

        if (a->oc) {
                struct buffer_t *b = &a->fr->af_locations;
                struct token_t **locations = (struct token_t **)(b->s);
                bug_on(jmp >= buffer_size(b) / sizeof(void *));
                bug_on(locations[jmp] != NULL);
                locations[jmp] = a->oc;
        }

        return 0;
}

static int
as_next_label(struct assemble_t *a)
{
        /* Ensure location is available when calling as_set_label() */
        void *tmp_loc = NULL;
        buffer_putd(&a->fr->af_locations, &tmp_loc, sizeof(tmp_loc));

        return assemble_frame_next_label(a->fr);
}

static void
assemble_label_here(struct assemble_t *a)
{
        int res = as_set_label(a, as_next_label(a));
        bug_on(res < 0);
        (void)res;
}

static enum result_t
as_seek_rodata_tok(struct assemble_t *a, struct token_t *oc, int *result)
{
        return assemble_seek_rodata(a, oc->v, result);
}

static enum result_t
ainstr_load_const(struct assemble_t *a, struct token_t *oc)
{
        int idx;
        if (as_seek_rodata_tok(a, oc, &idx) == RES_ERROR)
                return RES_ERROR;
        add_instr(a, INSTR_LOAD_CONST, 0, idx);
        return RES_OK;
}

/*
 * Do not use for objects taken from tokens, unless you deliberately
 * produce a reference first.  This is meant for objects generated
 * here in this assembler.
 */
static enum result_t
ainstr_load_const_obj(struct assemble_t *a, Object *obj)
{
        int idx;
        if (assemble_seek_rodata(a, obj, &idx) == RES_ERROR) {
                VAR_DECR_REF(obj);
                return RES_ERROR;
        }
        VAR_DECR_REF(obj);
        add_instr(a, INSTR_LOAD_CONST, 0, idx);
        return RES_OK;
}

static enum result_t
ainstr_load_null(struct assemble_t *a)
{
        return ainstr_load_const_obj(a, VAR_NEW_REF(NullVar));
}

/*
 * like ainstr_load_const but from an integer, not token, since
 * loading zero is common enough.
 */
static enum result_t
ainstr_load_const_int(struct assemble_t *a, long long ival)
{
        Object *iobj = intvar_new(ival);
        return ainstr_load_const_obj(a, iobj);
}

static int
ainstr_push_block(struct assemble_t *a, int arg1, int arg2)
{
        struct as_frame_t *fr = a->fr;
        if (fr->nest >= FRAME_NEST_MAX) {
                err_setstr(SyntaxError, "frame/scope nest overflow");
                return -1;
        }

        fr->scope[fr->nest++] = fr->fp;

        fr->fp = seqvar_size(fr->af_locals);
        if (arg1 != IARG_BLOCK)
                add_instr(a, INSTR_PUSH_BLOCK, arg1, arg2);
        return 0;
}

/* helper to ainstr_pop_block */
static inline void
array_pop_to(Object *arr, size_t newsize)
{
        while (seqvar_size(arr) > newsize)
                array_setitem(arr, seqvar_size(arr)-1, NULL);
}

static void
ainstr_pop_block(struct assemble_t *a, int kind)
{
        struct as_frame_t *fr = a->fr;
        size_t reduce = seqvar_size(fr->af_locals) - fr->fp;
        bug_on(fr->nest <= 0);
        bug_on((int)reduce < 0);

        array_pop_to(fr->af_locals, fr->fp);
        while (reduce--)
                localmap_pop(a);
        fr->nest--;

        fr->fp = fr->scope[fr->nest];
        if (kind != IARG_BLOCK)
                add_instr(a, INSTR_POP_BLOCK, 0, 0);
}

static void
ainstr_return_null(struct assemble_t *a)
{
        /*
         * Identical to LOAD_CONST (null) and RETURN_VALUE, but this is
         * one instruction fewer.
         */
        add_instr(a, INSTR_END, 0, 0);
}

/*
 * Declare a local variable.
 * @name is name of variable being declared.
 *
 * return idx >= 0, or -1 if error;
 */
static int
as_add_local(struct assemble_t *a, Object *name)
{
        int idx;
        bug_on(!name);
        bug_on(!isvar_string(name));
        if (name) {
                int t_idx;
                if (as_symbol_seek(a, name, NULL, &t_idx) == RES_ERROR)
                        return -1;
                if (t_idx >= 0) {
                        err_setstr(SyntaxError, "Redefining variable (%N)", name);
                        return -1;
                }
        }

        idx = a->fr->af_nlocals;
        array_append(a->fr->af_locals, name);
        array_append(a->fr->af_names, name);
        localmap_push(a, idx);
        bug_on(localmap_size(a) != seqvar_size(a->fr->af_locals));
        a->fr->af_nlocals++;
        return idx;
}

/*
 * XXX: gather|cleanup_names's and gather|cleanup_args's routines
 * are sooo close to only having to use the same structs, we could
 * make this cleaner.
 */
struct names_t {
        struct list_t list;
        token_pos_t pos;
        int namei;
};

#define AS_LIST2NAMES(p)        (container_of(p, struct names_t, list))
#define AS_NAME2TOK(a_, n_)     as_pos2tok(a_, (n_)->pos)

static void
cleanup_names(struct list_t *names)
{
        struct list_t *p, *q;
        list_foreach_safe(p, q, names) {
                list_remove(p);
                /* list is first entry */
                efree(AS_LIST2NAMES(p));
        }
}

/*
 * common to assemble_unpacker and assemble_declarator stmt
 * This should stop at the first token following the comma-separated
 * names.
 */
static int
gather_names(struct assemble_t *a, struct list_t *names,
             int *star_idx, enum errhandler_t errhandler)
{
        struct names_t *name;
        int needsize = 0;
        int star = -1;
        const char *emsg = "";

        list_init(names);
        bug_on(a->oc->t != OC_IDENTIFIER && a->oc->t != OC_MUL);
        as_unlex(a);

        do {
                if (as_lex(a) < 0)
                        goto err;

                if (a->oc->t == OC_MUL) {
                        if (star >= 0)
                                goto epermit;
                        star = needsize;
                        if (as_lex(a) < 0)
                                goto err;
                }

                if (a->oc->t != OC_IDENTIFIER)
                        goto eident;

                name = emalloc(sizeof(*name));
                name->pos = as_savetok(a, NULL);
                list_add_front(&name->list, names);

                needsize++;

                if (as_lex(a) < 0)
                        goto err;
        } while (a->oc->t == OC_COMMA);

        bug_on(needsize < 1);
        if (needsize == 1 && star >= 0) {
                bug_on(star != 0);
                goto esingle;
        }
        *star_idx = star;
        return needsize;

eident:
        emsg = "expected: identifier";
        goto err;
epermit:
        emsg = "starred expression not allowed here";
        goto err;
esingle:
        emsg = "starred target cannot be a single item";
err:
        cleanup_names(names);
        switch (errhandler) {
        case ERRH_EXCEPTION:
                err_setstr(SyntaxError, "%s", emsg);
                break;
        case ERRH_RETURN:
                break;
        default:
                bug();
        }
        return -1;
}

struct arglist_t {
        struct list_t names;
        int star;
        int starstar;
        int n;
};

static void
cleanup_arglist(struct arglist_t *alist)
{
        struct list_t *p, *tmp;
        list_foreach_safe(p, tmp, &alist->names) {
                list_remove(p);
                efree(AS_LIST2NAMES(p));
        }
}

/*
 * parse args (for a function *definition*, not for a function *call*)
 * a->oc->t points at the opening parenthesis.
 */
static enum result_t
gather_arglist(struct assemble_t *a,
               struct arglist_t *alist,
               enum errhandler_t errhandler)
{
        const char *emsg = NULL;

        list_init(&alist->names);
        alist->star = -1;
        alist->starstar = -1;
        alist->n = 0;
        do {
                struct names_t *name;
                if (as_lex(a) < 0)
                        goto err_parser;

                if (a->oc->t == OC_RPAR)
                        break;
                if (alist->starstar >= 0)
                        goto err_posarg_after_kw;
                if (a->oc->t == OC_MUL) {
                        if (alist->star >= 0)
                                goto err_multi_variadic;
                        alist->star = alist->n;
                        if (as_lex(a) < 0)
                                goto err_parser;
                } else if (a->oc->t == OC_POW) {
                        alist->starstar = alist->n;
                        if (as_lex(a) < 0)
                                goto err_parser;
                } else {
                        /* normal */
                        if (alist->star >= 0)
                                goto err_posarg_after_variadic;
                }
                if (a->oc->t != OC_IDENTIFIER)
                        goto err_not_identifier;

                name = emalloc(sizeof(*name));
                name->pos = as_savetok(a, NULL);
                list_add_tail(&name->list, &alist->names);
                alist->n++;
                if (as_lex(a) < 0)
                        goto err_parser;
        } while (a->oc->t == OC_COMMA);
        if (a->oc->t != OC_RPAR)
                goto err_missing_rpar;
        return RES_OK;

err_parser:
        errhandler = ERRH_RETURN;
        goto err;
err_missing_rpar:
        emsg = "Expected ')' or ','";
        goto err;
err_not_identifier:
        emsg = "Function argument is not an identifier";
        goto err;
err_posarg_after_variadic:
        emsg = "You may not declare positional argument after variadic argument";
        goto err;
err_multi_variadic:
        emsg = "You may only declare one variadic argument";
        goto err;
err_posarg_after_kw:
        emsg = "You may not declare arguments after a keyword argument";
        goto err;
err:
        cleanup_arglist(alist);
        switch (errhandler) {
        case ERRH_EXCEPTION:
                err_setstr(SyntaxError, "%s", emsg);
                break;
        case ERRH_RETURN:
                break;
        default:
                bug();
        }
        /* FIXME: See #91 */
        return RES_ERROR;
}

/*
 * Parse either "i" of "x[i]" or "i:j:k" of "x[i:j:k]".
 * Return token state such that next as_lex() ought to point at
 * closing right bracket "]".
 */
static int
assemble_slice(struct assemble_t *a)
{
        int endmarker = OC_RBRACK;
        int i;

        for (i = 0; i < 3; i++) {
                if (as_lex(a) < 0)
                        return -1;
                if (a->oc->t == OC_COLON || a->oc->t == endmarker) {
                        /*
                         * ie. something like [:j] instead of [i:j:k]
                         * Use default for unprovided values:
                         *      i=0, j=null k=1
                         * where 'null' is interpreted as "length(x)"
                         */
                        if (i == 0) {
                                if (a->oc->t == endmarker) {
                                        err_setstr(SyntaxError,
                                                   "Empty subscript");
                                        return -1;
                                }
                                if (ainstr_load_const_int(a, 0) == RES_ERROR)
                                        return -1;
                        } else if (i == 1) {
                                if (ainstr_load_null(a) == RES_ERROR)
                                        return -1;
                        } else {
                                if (ainstr_load_const_int(a, 1) == RES_ERROR)
                                        return -1;
                        }
                } else {
                        /* value provided */
                        as_unlex(a);
                        if (assemble_expr(a, 0) < 0)
                                return -1;
                        if (as_lex(a) < 0)
                                return -1;
                }

                if (a->oc->t == endmarker) {
                        as_unlex(a);
                        if (i == 0) /* not a slice, just a subscript */
                                return 0;
                } else if (i != 2 && a->oc->t != OC_COLON) {
                        err_setstr(SyntaxError,
                                   "Expected: either ':' or '%s'",
                                   token_name(endmarker));
                        return -1;
                }
        }
        add_instr(a, INSTR_DEFTUPLE, 0, 3);
        return 0;
}

static Object *
as_make_argspec(int nargs, int optind, int kwind)
{
        Object *stack[3];

        stack[0] = intvar_new(nargs);
        stack[1] = intvar_new(optind);
        stack[2] = intvar_new(kwind);
        return tuplevar_from_stack(stack, 3, true);
}

/*
 * Helper to assemble_arrow_lambda() and assmeble_funcdef().
 *
 * return 0 if success, -1 if error
 */
static int
assemble_function_body(struct assemble_t *a,
                       bool lambda, struct arglist_t *alist, Object *name)
{
        int funcno = as_next_funcno(a);
        Object *tuple;

        if (ainstr_load_const_obj(a, idvar_new(funcno)) == RES_ERROR)
                return -1;
        tuple = as_make_argspec(alist->n, alist->star, alist->starstar);
        if (ainstr_load_const_obj(a, tuple) == RES_ERROR)
                return -1;
        add_instr(a, INSTR_DEFFUNC, 0, 0);

        assemble_frame_push(a, funcno, name);
        {
                struct list_t *p;
                bool have_brace;
                list_foreach(p, &alist->names) {
                        struct names_t *n = AS_LIST2NAMES(p);
                        struct token_t *tok = AS_NAME2TOK(a, n);
                        if (as_add_local(a, tok->v) < 0)
                                return -1;
                }

                if (as_lex(a) < 0)
                        return -1;
                have_brace = a->oc->t == OC_LBRACE;
                as_unlex(a);

                if (lambda && !have_brace) {
                        if (assemble_expr(a, FE_CHECKTUPLE) < 0)
                                return -1;
                        add_instr(a, INSTR_RETURN_VALUE, 0, 0);
                        add_instr(a, INSTR_END, 0, 0);
                } else {
                        if (assemble_stmt(a, 0, 0) < 0)
                                return -1;
                        /*
                         * This is often unreachable to the VM, but in
                         * case statement reached end without hitting
                         * "return", we need to prevent VM from over-
                         * running instruction set.
                         */
                        ainstr_return_null(a);
                }
        }
        assemble_frame_pop(a);
        return 0;
}

static int
assemble_funcdef(struct assemble_t *a, struct token_t *name)
{
        struct arglist_t alist;
        int ret;

        if (as_errlex(a, OC_LPAR) < 0)
                return -1;
        if (gather_arglist(a, &alist, ERRH_EXCEPTION) < 0)
                return -1;

        ret = assemble_function_body(a, false, &alist,
                                     name ? name->v : NULL);
        cleanup_arglist(&alist);
        return ret;
}

static int
assemble_arraydef(struct assemble_t *a)
{
        int n_items = 0;
        bool have_star = false;

        if (as_lex(a) < 0)
                return -1;
        if (a->oc->t == OC_RBRACK) /* empty array */
                goto done;
        as_unlex(a);

        do {
                bool star_here = false;
                if (as_lex(a) < 0)
                        return -1;
                /*
                 * sloppy ",]", but allow it anyway,
                 * since everyone else does.
                 */
                if (a->oc->t == OC_RBRACK)
                        break;
                if (a->oc->t == OC_MUL) {
                        add_instr(a, INSTR_DEFLIST, 0, n_items);
                        have_star = true;
                        star_here = true;
                } else {
                        as_unlex(a);
                }
                if (assemble_expr(a, 0) < 0)
                        return -1;
                if (have_star) {
                        int instr;
                        if (star_here)
                                instr = INSTR_LIST_EXTEND;
                        else
                                instr = INSTR_LIST_APPEND;
                        add_instr(a, instr, 0, 0);
                }
                if (as_lex(a) < 0)
                        return -1;
                n_items++;
        } while (a->oc->t == OC_COMMA);
        if (a->oc->t != OC_RBRACK) {
                err_ae_brack();
                return -1;
        }

done:
        if (!have_star)
                add_instr(a, INSTR_DEFLIST, 0, n_items);
        return 0;
}

/* return 1 (true) if arrow lambda, 0 if not, -1 if error */
static int
assemble_arrow_lambda(struct assemble_t *a)
{
        int ret;
        struct arglist_t alist;
        token_pos_t pos = as_savetok(a, NULL);

        /* FIXME: See #91 */
        if (gather_arglist(a, &alist, ERRH_RETURN) == RES_ERROR) {
                if (err_occurred())
                        goto err_clean;
                goto not_arrow;
        }

        if (as_lex(a) < 0)
                goto err_clean;
        if (a->oc->t != OC_RARROW)
                goto not_arrow;

        /* must be lambda, so error hereafter is for-real error */
        ret = assemble_function_body(a, true, &alist, NULL);
        cleanup_arglist(&alist);
        return ret < 0 ? ret : 1;

not_arrow:
        cleanup_arglist(&alist);
        (void)as_swap_pos(a, pos);
        return 0;

err_clean:
        /* parser error, don't suppress this one */
        cleanup_arglist(&alist);
        return -1;
}

/* return 1 if expression is (), 0 if not, -1 if error */
static int
assemble_zero_item_tuple(struct assemble_t *a)
{
        if (as_lex(a) < 0)
                return -1;
        if (a->oc->t == OC_RPAR) {
                add_instr(a, INSTR_DEFTUPLE, 0, 0);
                return 1;
        }
        as_unlex(a);
        return 0;
}

/* return 1 if item parsed, 0 if not, -1 if error */
static int
assemble_tuple_or_expression(struct assemble_t *a, bool check_rpar)
{
        int n_items = 0;
        bool must_be_tuple = false;
        bool have_star = false;

        do {
                bool star_here = false;

                must_be_tuple = n_items > 0; /* IE we got comma now */
                if (as_lex(a) < 0)
                        return -1;

                if ((check_rpar && a->oc->t == OC_RPAR) ||
                    (!check_rpar && a->oc->t == OC_SEMI)) {
                        break;
                } else if (a->oc->t == OC_MUL) {
                        add_instr(a, INSTR_DEFLIST, 0, n_items);
                        have_star = true;
                        star_here = true;
                } else {
                        as_unlex(a);
                }

                if (assemble_expr(a, 0) < 0)
                        return -1;

                if (have_star) {
                        int instr;
                        if (star_here)
                                instr = INSTR_LIST_EXTEND;
                        else
                                instr = INSTR_LIST_APPEND;
                        add_instr(a, instr, 0, 0);
                }

                n_items++;
                if (as_lex(a) < 0)
                        return -1;
        } while (a->oc->t == OC_COMMA);

        if (!check_rpar) {
                as_unlex(a);
        } else if (a->oc->t != OC_RPAR) {
                /*
                 * XXX REVISIT:  In the future this could be a
                 * comprehension like "(x + 2 for x in y)",
                 * so rather than throw an error, we should just restore
                 * the token position and return false.  But it would
                 * require us to be able to dry-run this, which is nearly
                 * impossible, since the assemble_expr() call will
                 * certainly add instructions.
                 */
                err_ae_par();
                return -1;
        }

        /* "(x,)" is a tuple.  "(x)" is whatever x is */
        if (must_be_tuple) {
                if (have_star)
                        add_instr(a, INSTR_CAST_TUPLE, 0, 0);
                else
                        add_instr(a, INSTR_DEFTUPLE, 0, n_items);
        } else {
                if (n_items != 1) {
                        /*
                         * we're called from top of assemble_expr() too, so
                         * a bad expression like 'let x = ;' would get us
                         * to this very spot.
                         */
                        bug_on(n_items != 0);
                        err_setstr(SyntaxError, "expected: expression");
                        return -1;
                }
                if (have_star) {
                        err_setstr(SyntaxError,
                                "cannot use starred expression here");
                        return -1;
                }
        }
        return 1;
}

/*
 * Assemble exprssion beginning with (...
 *      (args) =>...            lambda expression
 *      ()                      0-item tuple
 *      (expr,)                 1-item tuple
 *      (expr1, expr2...        multi-item tuple
 *      (expr)                  non-tuple expression
 */
static int
assemble_leftpar_expr(struct assemble_t *a, bool may_be_lambda)
{
        int res;

        /* Try lambda expression */
        if (may_be_lambda) {
                if ((res = assemble_arrow_lambda(a)) != 0)
                        return res < 0 ? res : 0;
        }

        /* Try "()," a zero-item tuple */
        if ((res = assemble_zero_item_tuple(a)) != 0)
                return res < 0 ? res : 0;

        /* Try "(expr)" or non-zero-sized tuple */
        if ((res = assemble_tuple_or_expression(a, true)) != 0)
                return res < 0 ? res : 0;

        err_setstr(SyntaxError,
                "expected: tuple, lambda, or parentheses-wrapped expression");
        return -1;
}

/*
 * called from assemble_setdef() as soon as it finds out it's
 * parsing a dict instead of a set
 */
static int
assemble_dictdef(struct assemble_t *a, int count, bool from_set)
{
        /* 'start' is the spot where assemble_setdef left off */
        if (from_set)
                goto start;

        do {
                if (as_lex(a) < 0)
                        return -1;

                if (a->oc->t == OC_RBRACE) {
                        /* comma after last elem */
                        break;
                }
                as_unlex(a);
                if (assemble_expr(a, 0) < 0)
                        return -1;
                if (as_errlex(a, OC_COLON) < 0)
                        return -1;
start:
                if (assemble_expr(a, 0) < 0)
                        return -1;
                if (as_lex(a) < 0)
                        return -1;
                count++;
        } while (a->oc->t == OC_COMMA);
        if (a->oc->t != OC_RBRACE) {
                err_ae_brace();
                return -1;
        }

        add_instr(a, INSTR_DEFDICT, 0, count);
        return 0;
}

struct object_literal_private_t {
        struct list_t list;
        struct token_t *tok;
};

#define LIST2PRIV(p) \
        (container_of(p, struct object_literal_private_t, list))

static void
add_private_datum(struct list_t *private_data_list, struct token_t *tok)
{
        struct object_literal_private_t *p = emalloc(sizeof(*p));
        p->tok = tok;
        list_init(&p->list);
        list_add_tail(&p->list, private_data_list);
}

static void
clean_private_data(struct list_t *private_data_list)
{
        struct list_t *p, *q;
        list_foreach_safe(p, q, private_data_list) {
                list_remove(p);
                efree(LIST2PRIV(p));
        }
}

/*
 * for class() {... and namespace {..., the opening brace has already
 * been collected.
 *
 * @private_data_list:
 *      If NULL, do not permit things like
 *              private .name = ...
 *      If not NULL, then it must have already been initialized with
 *      list_init(); this function will fill it in with any attribute
 *      names which were declared with the keyword 'private'; upon
 *      successful return, calling code must clean it up with
 *      clean_private_data().
 *
 * Return: -1 if error, count >= 0 for arg2 to INSTR_DEFDICT
 */
static int
assemble_object_literal(struct assemble_t *a,
                        struct list_t *private_data_list)
{
        int count = 0;

        do {
                bool collect_private = false;
                if (as_lex(a) < 0)
                        goto err_cleanup;
                if (a->oc->t == OC_RBRACE) {
                        /* comma after last elem */
                        break;
                }
                if (a->oc->t == OC_PRIVATE) {
                        if (!private_data_list) {
                                err_setstr(SyntaxError,
                                           "private not allowed here");
                                goto err_cleanup;
                        }
                        collect_private = true;
                        if (as_lex(a) < 0)
                                goto err_cleanup;
                }
                if (a->oc->t != OC_PER) {
                        err_ae_expect(a, OC_PER);
                        goto err_cleanup;
                }
                if (as_errlex(a, OC_IDENTIFIER) < 0)
                        goto err_cleanup;
                if (collect_private)
                        add_private_datum(private_data_list, a->oc);
                if (ainstr_load_const(a, a->oc) == RES_ERROR)
                        goto err_cleanup;
                if (as_errlex(a, OC_EQ) < 0)
                        goto err_cleanup;
                if (assemble_expr(a, 0) < 0)
                        goto err_cleanup;
                if (as_lex(a) < 0)
                        goto err_cleanup;
                count++;
        } while (a->oc->t == OC_COMMA);
        if (a->oc->t != OC_RBRACE) {
                err_ae_brace();
                goto err_cleanup;
        }
        return count;

err_cleanup:
        if (private_data_list)
                clean_private_data(private_data_list);
        return -1;
}

/*
 * Try parsing a set.  If it turns out this is a dict, call
 * assemble_dictdef() instead.
 */
static int
assemble_setdef(struct assemble_t *a)
{
        int count;

        if (as_lex(a) < 0)
                return -1;
        if (a->oc->t == OC_RBRACE) {
                /* actually an empty dict, not a set */
                add_instr(a, INSTR_DEFDICT, 0, 0);
                return 0;
        }

        count = 0;
        as_unlex(a);
        do {
                if (as_lex(a) < 0)
                        return -1;
                if (a->oc->t == OC_MUL) {
                        /* TODO: make necessary changes to allow this */
                        err_setstr(SyntaxError,
                                   "starred arguments not allowed here");
                        return -1;
                }

                /* comma after last elem */
                if (a->oc->t == OC_RBRACE)
                        break;

                as_unlex(a);
                if (assemble_expr(a, 0) < 0)
                        return -1;
                if (as_lex(a) < 0)
                        return -1;
                if (a->oc->t == OC_COLON) {
                        if (count > 0) {
                                err_ae_expect(a, OC_COMMA);
                                return -1;
                        }
                        return assemble_dictdef(a, count, true);
                }
                count++;
        } while (a->oc->t == OC_COMMA);
        if (a->oc->t != OC_RBRACE) {
                err_ae_brace();
                return -1;
        }
        add_instr(a, INSTR_DEFLIST, 0, count);
        add_instr(a, INSTR_DEFSET, 0, 0);
        return 0;
}

/*
 * saw "class", expect:
 *      [by name] (base) { ns }
 *      [by name] (bases,...) { ns }
 *      [by name] () { ns }
 *
 * FIXME: Much more intuitive to programmers if parentheses precede
 * the "by" soft keyword, but it requires documentation, examples, and
 * sample programs to all follow suit.
 */
static int
assemble_classdef(struct assemble_t *a, struct token_t *name)
{
        int res, count, priv_count;
        struct list_t priv_list, *p;
        unsigned char arg1;
        struct token_t *delegate = NULL;

        for (;;) {
                if (as_lex(a) < 0)
                        return -1;
                if (as_curtok_is_softkey(a, "by")) {
                        if (delegate) {
                                err_setstr(SyntaxError, "only one delegate permitted");
                                return -1;
                        }
                        if (as_errlex(a, OC_IDENTIFIER) < 0)
                                return -1;
                        delegate = a->oc;
                } else if (as_curtok_is_softkey(a, "as")) {
                        if (name) {
                                err_setstr(SyntaxError, "class may only have one name");
                                return -1;
                        }
                        if (as_errlex(a, OC_IDENTIFIER) < 0)
                                return -1;
                        name = a->oc;
                } else {
                        as_unlex(a);
                        break;
                }
        }

        if (as_errlex(a, OC_LPAR) < 0)
                return -1;
        if ((res = assemble_leftpar_expr(a, false)) < 0)
                return -1;
        if (as_errlex(a, OC_LBRACE) < 0)
                return -1;

        list_init(&priv_list);
        if ((count = assemble_object_literal(a, &priv_list)) < 0)
                return -1;
        add_instr(a, INSTR_DEFDICT, 0, count);

        if (name) {
                if (ainstr_load_const(a, name) == RES_ERROR)
                        goto err_clean_private_data;
        } else {
                if (ainstr_load_null(a) == RES_ERROR)
                        goto err_clean_private_data;
        }

        if (delegate) {
                if (ainstr_load_const(a, delegate) == RES_ERROR)
                        goto err_clean_private_data;
        } else {
                if (ainstr_load_null(a) == RES_ERROR)
                        goto err_clean_private_data;
        }

        /*
         * After optimization this will all reduce to a single
         * instruction INSTR_LOAD_CONST (names tuple)
         */
        priv_count = 0;
        list_foreach(p, &priv_list) {
                struct object_literal_private_t *name;
                name = LIST2PRIV(p);
                if (ainstr_load_const(a, name->tok) == RES_ERROR)
                        goto err_clean_private_data;
                priv_count++;
        }
        if (priv_count > 0) {
                add_instr(a, INSTR_DEFTUPLE, 0, priv_count);
                arg1 = IARG_HAVE_PRIVTUPLE;
        } else {
                arg1 = IARG_NO_PRIVTUPLE;
        }

        add_instr(a, INSTR_DEFCLASS, arg1, 0);
        clean_private_data(&priv_list);
        return 0;

err_clean_private_data:
        clean_private_data(&priv_list);
        return -1;
}

static int
assemble_namespace(struct assemble_t *a, struct token_t *name)
{
        int count;

        if (as_errlex(a, OC_LBRACE) < 0)
                return -1;

        if ((count = assemble_object_literal(a, NULL)) < 0)
                return -1;
        add_instr(a, INSTR_DEFDICT, 0, count);

        if (name) {
                if (ainstr_load_const(a, name) == RES_ERROR)
                        return -1;
        } else {
                if (ainstr_load_null(a) == RES_ERROR)
                        return -1;
        }
        add_instr(a, INSTR_DEFNS, 0, 0);
        return 0;
}

static int
assemble_fstring(struct assemble_t *a)
{
        int count = 0;
        do {
                if (assemble_expr(a, FE_CHECKTUPLE) < 0)
                        return -1;
                count++;
                if (as_lex(a) < 0)
                        return -1;
        } while (a->oc->t == OC_FSTRING_CONTINUE);

        if (a->oc->t != OC_FSTRING_END) {
                /*
                 * XXX bug? tokenizer should have trapped
                 * unterminated quote
                 */
                err_setstr(SyntaxError, "Expected: end of f-string");
                return -1;
        }

        add_instr(a, INSTR_DEFTUPLE, 0, count);
        if (ainstr_load_const(a, a->oc) == RES_ERROR)
                return -1;
        add_instr(a, INSTR_FORMAT, 0, 0);
        return 0;
}

/*
 * helper to ainstr_load_symbol, @name is not in local namespace,
 * check enclosing function before resorting to LOAD_GLOBAL
 * @idx will store index of closure, or -1 if it is not a closure.
 *
 * Return: RES_ERROR if an error was encountered (unrelated to whether
 *         idx was found), RES_OK otherwise.
 */
static enum result_t
maybe_closure(struct assemble_t *a, Object *name, token_pos_t pos, int *idx)
{
        /*
         * Check for closure.  When we started parsing this (child)
         * function, the parent-function parsing was at the build-a-
         * function-variable stage.  So we're able to switch back to
         * the parent to check if variable is in *its* scope...
         * evaluate it and add the command to add a closure.
         */
        struct as_frame_t *this_frame;
        bool success = false;
        int namei, target;

        this_frame = as_frame_take(a);
        if (!this_frame) {
                *idx = -1;
                return RES_OK;
        }

        if (as_symbol_seek(a, name, &target, &namei) == RES_ERROR) {
                as_frame_restore(a, this_frame);
                return RES_ERROR;
        }
        if (namei >= 0) {
                add_instr(a, INSTR_ADD_CLOSURE, target, namei);
                success = true;
        }
        as_frame_restore(a, this_frame);

        if (success)
                array_append(a->fr->af_closures, name);

        /* try this again */
        return as_closure_seek(a, name, idx);
}

/*
 * ainstr_load/assign_symbol
 *
 * @instr: either INSTR_LOAD_LOCAL, or INSTR_ASSIGN_LOCAL.  It will be
 *         changed to NAME or GLOBAL if necessary.
 * @pos:   Saved token position when saving name; needed to maybe pass to
 *         as_seek_rodata_tok().
 */
static int
ainstr_load_or_assign(struct assemble_t *a, int instr, token_pos_t pos)
{
        int idx, arg, namei;
        struct token_t *name = as_pos2tok(a, pos);

        /* first check if in local namespace */
        if (as_symbol_seek(a, name->v, &arg, &idx) == RES_ERROR)
                return -1;
        if (idx >= 0) {
                add_instr(a, instr, arg, idx);
                return 0;
        }

        /* check if in ancestor scope, maybe add closure */
        if (maybe_closure(a, name->v, pos, &idx) == RES_ERROR)
                return -1;
        if (idx >= 0) {
                add_instr(a, instr, IARG_PTR_CP, idx);
                return 0;
        }

        /* Must be global or interactive-mode top-level local */
        if (as_seek_rodata_tok(a, name, &namei) == RES_ERROR)
                return -1;
        if (instr == INSTR_ASSIGN_LOCAL) {
                if (as_is_ialocal(a, name->v))
                        instr = INSTR_ASSIGN_NAME;
                else
                        instr = INSTR_ASSIGN_GLOBAL;
        } else {
                bug_on(instr != INSTR_LOAD_LOCAL);
                if (as_is_ialocal(a, name->v))
                        instr = INSTR_LOAD_NAME;
                else
                        instr = INSTR_LOAD_GLOBAL;
        }
        add_instr(a, instr, 0, namei);
        return 0;
}

static int
ainstr_load_symbol(struct assemble_t *a, token_pos_t pos)
{
        return ainstr_load_or_assign(a, INSTR_LOAD_LOCAL, pos);
}

/*
 * Which to use:
 * Use ainstr_assign_symbol for
 *      x = y;
 * Use ainstr_assign_initializer for
 *      let x = y;
 */
static int
ainstr_assign_symbol(struct assemble_t *a, token_pos_t pos)
{
        return ainstr_load_or_assign(a, INSTR_ASSIGN_LOCAL, pos);
}

static int
ainstr_assign_initializer(struct assemble_t *a, unsigned int flags,
                          bool global, int namei)
{
        int instr, arg1;
        arg1 = 0;
        if (global) {
                instr = INSTR_ASSIGN_GLOBAL;
        } else if (!!(flags & FE_TOP)) {
                instr = INSTR_ASSIGN_NAME;
        } else {
                instr = INSTR_ASSIGN_LOCAL;
                arg1 = IARG_PTR_FP;
        }
        add_instr(a, instr, arg1, namei);
        return 0;
}

static int
assemble_call_func(struct assemble_t *a)
{
        int n_items = 0;
        int kwind = -1;
        bool have_star = false;

        if (as_errlex(a, OC_LPAR) < 0)
                return -1;

        do {
                bool star_here = false;
                if (as_lex(a) < 0)
                        return -1;
                if (a->oc->t == OC_RPAR)
                        break;
                if (a->oc->t == OC_MUL) {
                        add_instr(a, INSTR_DEFLIST, 0, n_items);
                        have_star = true;
                        star_here = true;
                        if (as_lex(a) < 0)
                                return -1;
                }

                if (a->oc->t == OC_IDENTIFIER) {
                        if (as_lex(a) < 0)
                                return -1;
                        if (a->oc->t == OC_EQ) {
                                if (star_here) {
                                        err_setstr(SyntaxError,
                                            "cannot use starred expression here");
                                        return -1;
                                }
                                kwind = n_items;
                                as_unlex(a);
                                as_unlex(a);
                                break;
                        }
                        as_unlex(a);
                }
                as_unlex(a);
                if (assemble_expr(a, 0) < 0)
                        return -1;
                /*
                 * FIXME: This is naive.  Consider something where a
                 * generator would be preferred:
                 *         print(*range(0, 20*BAJILLION));
                 * Do we really want to try to allocate a list that big?
                 */
                if (have_star) {
                        int instr;
                        if (star_here)
                                instr = INSTR_LIST_EXTEND;
                        else
                                instr = INSTR_LIST_APPEND;
                        add_instr(a, instr, 0, 0);
                }
                if (as_lex(a) < 0)
                        return -1;
                n_items++;
        } while (a->oc->t == OC_COMMA);

        if (!have_star)
                add_instr(a, INSTR_DEFLIST, 0, n_items);

        if (kwind >= 0) {
                Object *tmp, *kw = arrayvar_new(0);
                int count = 0;
                do {
                        if (as_lex(a) < 0)
                                return -1;
                        if (a->oc->t == OC_RPAR)
                                break;
                        if (a->oc->t != OC_IDENTIFIER) {
                                err_setstr(SyntaxError,
                                           "Malformed keyword argument");
                                return -1;
                        }
                        array_append(kw, a->oc->v);
                        if (as_lex(a) < 0)
                                return -1;
                        if (a->oc->t != OC_EQ) {
                                err_setstr(SyntaxError,
                                           "Normal arguments may not follow keyword arguments");
                                return -1;
                        }
                        if (assemble_expr(a, 0) < 0)
                                return -1;
                        count++;
                        if (as_lex(a) < 0)
                                return -1;
                } while (a->oc->t == OC_COMMA);

                /* transform kw from a list into a blossoming tuple */
                tmp = kw;
                kw = tuplevar_from_stack(array_get_data(tmp),
                                         seqvar_size(tmp), false);
                VAR_DECR_REF(tmp);

                if (ainstr_load_const_obj(a, kw) == RES_ERROR)
                        return -1;
                add_instr(a, INSTR_DEFDICT_K, 0, count);
        } else {
                if (ainstr_load_null(a) == RES_ERROR)
                        return -1;
        }

        if (a->oc->t != OC_RPAR) {
                err_ae_par();
                return -1;
        }
        add_instr(a, INSTR_CALL_FUNC, 0, 0);
        return 0;
}

/*
 * Return: 1 if we processed "super().IDENTIFIER", 0 if not, -1 if error.
 * If returning zero, the token position will be at the same position
 * as before the call.
 *
 * TODO: Get rid of this low-level hack!  Make a UAPI function super(),
 * which returns an object which, when var_getattr() is called on it,
 * gets the attribute from a base class of "this".
 */
static int
assemble_super_expr(struct assemble_t *a)
{
        token_pos_t pos = as_savetok(a, NULL);

        if (!as_curtok_is_softkey(a, "super"))
                return 0;
        if (as_lex(a) < 0)
                return -1;
        if (a->oc->t != OC_LPAR)
                goto notsuper;
        if (as_lex(a) < 0)
                return -1;
        if (a->oc->t != OC_RPAR)
                goto notsuper;
        if (as_lex(a) < 0)
                return -1;
        if (a->oc->t != OC_PER)
                goto notsuper;
        if (as_lex(a) < 0)
                return -1;
        if (a->oc->t != OC_IDENTIFIER)
                goto notsuper;
        /*
         * At this point, we are most likely the soft-keyword super.
         * Overrule any user-defined symbols named "super".
         */
        if (ainstr_load_const(a, a->oc) == RES_ERROR)
                return -1;
        add_instr(a, INSTR_GETATTR_SUPER, 0, 0);
        return 1;

notsuper:
        (void)as_swap_pos(a, pos);
        return 0;
}

static int
assemble_expr5_atomic(struct assemble_t *a)
{
        switch (a->oc->t) {
        case OC_IDENTIFIER: {
                token_pos_t pos;
                int ret;

                /* special case: treat "super" like a soft keyword */
                ret = assemble_super_expr(a);
                if (ret)
                        return ret;
                pos = as_savetok(a, NULL);
                if (ainstr_load_symbol(a, pos) < 0)
                        return -1;
                break;
        }

        case OC_CLASS:
                if (assemble_classdef(a, NULL) < 0)
                        return -1;
                break;

        case OC_NAMESPACE:
                if (assemble_namespace(a, NULL) < 0)
                        return -1;
                break;
        case OC_INTEGER:
        case OC_BYTES:
        case OC_FLOAT:
        case OC_COMPLEX:
        case OC_STRING:
        case OC_TRUE:
        case OC_FALSE:
                if (ainstr_load_const(a, a->oc) == RES_ERROR)
                        return -1;
                break;
        case OC_FSTRING_START:
                if (assemble_fstring(a) < 0)
                        return -1;
                break;
        case OC_LPAR:
                if (assemble_leftpar_expr(a, true) < 0)
                        return -1;
                break;

        case OC_NULL:
                /*
                 * FIXME: This expands .rodata to include a reference
                 * to NullVar.  Should I care about the effect on memory?
                 */
                if (ainstr_load_null(a) == RES_ERROR)
                        return -1;
                break;

        case OC_FUNC:
                if (assemble_funcdef(a, NULL) < 0)
                        return -1;
                break;
        case OC_LBRACK:
                if (assemble_arraydef(a) < 0)
                        return -1;
                break;
        case OC_LBRACE:
                if (assemble_setdef(a) < 0)
                        return -1;
                break;
        default:
                err_setstr(SyntaxError, "Unexpected token %s",
                           token_name(a->oc->t));
                return -1;
        }

        if (as_lex(a) < 0)
                return -1;
        return 0;
}

/* Check for indirection: things like a.b, a['b'], a[b], a(b)... */
static int
assemble_expr4_elems(struct assemble_t *a)
{
        if (assemble_expr5_atomic(a) < 0)
                return -1;
        if (assemble_primary_elements(a, FEE_EVAL) < 0)
                return -1;
        return 0;
}

static int
assemble_expr3_unarypre(struct assemble_t *a)
{
        if (istok_unarypre(a->oc->t)) {
                int op, t = a->oc->t;

                if (t == OC_TILDE)
                        op = INSTR_BITWISE_NOT;
                else if (t == OC_MINUS)
                        op = INSTR_NEGATE;
                else if (t == OC_EXCLAIM || t == OC_NOTSTR)
                        op = INSTR_LOGICAL_NOT;
                else /* +, do nothing*/
                        op = -1;

                if (as_lex(a) < 0)
                        return -1;
                /* recurse, we could have something like !! */
                if (assemble_expr3_unarypre(a) < 0)
                        return -1;

                if (op >= 0)
                        add_instr(a, op, 0, 0);
                return 0;
        } else {
                return assemble_expr4_elems(a);
        }
}

/* terminate array of these with .tok = -1 */
struct binary_operator_t {
        int tok;
        int precedence;
        int opcode;
        int arg1;
};

static const struct binary_operator_t *
find_binary_operator(int tok)
{
        static const struct binary_operator_t operators[] = {
                { OC_ORSTR,       1, INSTR_B_IF, IARG_COND_SAVEF | IARG_COND_COND },
                { OC_ANDSTR,      2, INSTR_B_IF, IARG_COND_SAVEF },
                { OC_OR,          3, INSTR_BINARY_OR, 0 },
                { OC_XOR,         4, INSTR_BINARY_XOR, 0 },
                { OC_AND,         5, INSTR_BINARY_AND, 0 },
                { OC_EQEQ,        6, INSTR_CMP, IARG_EQ },
                { OC_NEQ,         6, INSTR_CMP, IARG_NEQ },
                { OC_EQ3,         6, INSTR_CMP, IARG_EQ3 },
                { OC_NEQ3,        6, INSTR_CMP, IARG_NEQ3 },
                { OC_HAS,         7, INSTR_CMP, IARG_HAS },
                { OC_IN,          7, INSTR_CMP, IARG_IN },
                { OC_LEQ,         7, INSTR_CMP, IARG_LEQ },
                { OC_GEQ,         7, INSTR_CMP, IARG_GEQ },
                { OC_LT,          7, INSTR_CMP, IARG_LT },
                { OC_GT,          7, INSTR_CMP, IARG_GT },
                { OC_INSTANCEOF,  7, INSTR_CMP, IARG_INSTANCEOF },
                { OC_LSHIFT,      8, INSTR_LSHIFT, 0 },
                { OC_RSHIFT,      8, INSTR_RSHIFT, 0 },
                { OC_PLUS,        9, INSTR_ADD, 0 },
                { OC_MINUS,       9, INSTR_SUB, 0 },
                { OC_MUL,        10, INSTR_MUL, 0 },
                { OC_DIV,        10, INSTR_DIV, 0 },
                { OC_MOD,        10, INSTR_MOD, 0 },
                { OC_POW,        11, INSTR_POW, 0 },
                { .tok = -1 }
        };
        const struct binary_operator_t *op;

        for (op = operators; op->tok >= 0; op++) {
                if (op->tok == tok)
                        return op;
        }
        return NULL;
}

struct binary_operator_stack_t {
        int min_precedence;
        int label;
        int label_precedence;
        bool logical;
        const struct binary_operator_t *op;
};

/* Use NULL for first @old */
static void
binary_operator_stack_init(struct binary_operator_stack_t *sp,
                           const struct binary_operator_stack_t *old)
{
        sp->min_precedence = old ? old->op->precedence + 1 : 1;
        sp->label = -1;
        sp->label_precedence = 0;
        sp->logical = false;
        sp->op = NULL;
}

static int
assemble_expr2_binary(struct assemble_t *a)
{
        /*
         * TODO: Put this stack in @a so we don't have to free it every call.
         * Requires dereferencing from stack_index every time, rather than sp,
         * due to reentrance into this function from atomic parsing.
         */
        struct binary_operator_stack_t *stack, *sp;
        size_t stack_index;
        size_t stack_size; /* in structs, not bytes */

        /*
         * Technically we need stack_size=12 to never regrow, but that assumes
         * I will never change the table of binary operators above.
         */
        stack_size = 16;
        stack = emalloc(stack_size * sizeof(*stack));
        stack_index = 0;

        sp = &stack[stack_index];
        binary_operator_stack_init(sp, NULL);

        if (assemble_expr3_unarypre(a) < 0)
                goto err;

        for (;;) {
                sp->op = find_binary_operator(a->oc->t);
                if (sp->op == NULL || sp->op->precedence < sp->min_precedence) {
                        if (sp->label >= 0 && as_set_label(a, sp->label) < 0)
                                goto err;

                        if (stack_index > 0) {
                                /* Continue with previous iteration */
                                stack_index--;
                                sp = &stack[stack_index];
                                if (!sp->logical)
                                        add_instr(a, sp->op->opcode, sp->op->arg1, 0);
                                continue;
                        }
                        efree(stack);
                        return 0;
                }

                /* Finish a logical chain before handling a weaker operator. */
                if (sp->label >= 0 && sp->op->precedence != sp->label_precedence) {
                        if (as_set_label(a, sp->label) < 0)
                                goto err;
                        sp->label = -1;
                }

                sp->logical = sp->op->opcode == INSTR_B_IF;
                if (sp->logical) {
                        /* All branches in the same logical chain share a label. */
                        if (sp->label < 0) {
                                sp->label = as_next_label(a);
                                sp->label_precedence = sp->op->precedence;
                        }
                        bug_on(sp->label < 0);
                        add_instr(a, INSTR_B_IF, sp->op->arg1, sp->label);
                }

                if (as_lex(a) < 0)
                        goto err;

                /* Start next iteration. First ensure stack availability */
                if (stack_index + 1 >= stack_size) {
                        stack_size += stack_size / 2;
                        stack = erealloc(stack, stack_size * sizeof(*stack));
                }
                stack_index++;
                sp = &stack[stack_index];
                binary_operator_stack_init(sp, sp - 1);
                if (assemble_expr3_unarypre(a) < 0)
                        goto err;
        }

err:
        efree(stack);
        return -1;
}

static int
assemble_expr1_ternary(struct assemble_t *a)
{
        if (assemble_expr2_binary(a) < 0)
                return -1;
        if (a->oc->t == OC_QUEST) {
                int b_end = as_next_label(a);
                int b_if_false = as_next_label(a);
                add_instr(a, INSTR_B_IF, 0, b_if_false);
                if (as_lex(a) < 0)
                        return -1;
                if (assemble_expr2_binary(a) < 0)
                        return -1;
                add_instr(a, INSTR_B, 0, b_end);
                if (as_set_label(a, b_if_false) < 0)
                        return -1;
                if (a->oc->t != OC_COLON) {
                        err_setstr(SyntaxError,
                                   "Expected: ':' in ternary expression");
                        return -1;
                }
                if (as_lex(a) < 0)
                        return -1;
                if (assemble_expr2_binary(a) < 0)
                        return -1;
                if (as_set_label(a, b_end) < 0)
                        return -1;
        }
        return 0;
}

/**
 * assemble_expr - sister function to assemble_stmt.
 * @flags: If FE_CHECKTUPLE is set and the expression is followed by a
 *         comma, continue parsing expressions and put into a tuple.
 *         If FE_CHECKTUPLE is cleared, a comma at this level is not
 *         part of the expression.
 *
 * This and its assemble_exprN_XXX descendants form a recursive-descent
 * parser that builds up the instructions for evaluating the EXPR part of
 * a statement (see big comment in assemble_stmt).
 *
 * This has five levels of recursive descent:
 *
 *      ..... atom                 assemble_expr5_atomic()
 *       .... primary elements     assemble_expr4_elems()
 *        ... unary operators      assemble_expr3_unarypre()
 *         .. binary operators     assemble_expr2_binary()
 *          . ternary operators    assemble_expr1_ternary()
 */
static int
assemble_expr(struct assemble_t *a, unsigned int flags)
{
        if (!!(flags & FE_CHECKTUPLE)) {
                if (assemble_tuple_or_expression(a, false) < 0)
                        return -1;
        } else {
                if (as_lex(a) < 0)
                        return -1;

                if (assemble_expr1_ternary(a) < 0)
                        return -1;
                as_unlex(a);
        }

        return 0;
}

/* t is '+=', '/=', etc. */
static int
asgntok2instr(int t)
{
        switch (t) {
        case OC_PLUSEQ:
                return INSTR_ADD;
        case OC_MINUSEQ:
                return INSTR_SUB;
        case OC_MULEQ:
                return INSTR_MUL;
        case OC_DIVEQ:
                return INSTR_DIV;
        case OC_MODEQ:
                return INSTR_MOD;
        case OC_XOREQ:
                return INSTR_BINARY_XOR;
        case OC_LSEQ:
                return INSTR_LSHIFT;
        case OC_RSEQ:
                return INSTR_RSHIFT;
        case OC_OREQ:
                return INSTR_BINARY_OR;
        case OC_ANDEQ:
                return INSTR_BINARY_AND;
        default:
                bug();
                return 0;
        }
}

/*
 * If an assignment involves an additional operation, eg.  '+=' instead
 * of just '=', perform the operation.  Calling code will then perform
 * the assignment (SETATTR, ASSIGN, etc.)
 */
static int
assemble_preassign(struct assemble_t *a, int t)
{
        /* first check the ones that don't call assemble_expr */
        switch (t) {
        case OC_PLUSPLUS:
                if (ainstr_load_const_int(a, 1) == RES_ERROR)
                        return -1;
                add_instr(a, INSTR_ADD, 0, 0);
                break;

        case OC_MINUSMINUS:
                if (ainstr_load_const_int(a, 1) == RES_ERROR)
                        return -1;
                add_instr(a, INSTR_SUB, 0, 0);
                break;

        default:
                bug_on(t == OC_EQ || !istok_assign(t));
                if (assemble_expr(a, FE_CHECKTUPLE) < 0)
                        return -1;
                add_instr(a, asgntok2instr(t), 0, 0);
        }
        return 0;
}

/*
 * return -1 if error, 1 if attribute modified, 0 if not
 * @attr: if true, instruction is xxxATTR, not xxxITEM
 */
static int
maybe_modattr(struct assemble_t *a, unsigned int flags, bool attr)
{
        int instr;
        if (flags == FEE_DEL) {
                int t = as_lex(a);
                if (t < 0)
                        return -1;
                if (istok_indirection(t)) {
                        as_unlex(a);
                        return 0;
                }
                instr = attr ? INSTR_DELATTR : INSTR_DELITEM;
                add_instr(a, instr, 0, 0);
                return 1;
        } else if (flags == FEE_ASGN) {
                int t = as_lex(a);
                if (t < 0)
                        return -1;

                if (!istok_assign(t)) {
                        as_unlex(a);
                        return 0;
                }

                if (t == OC_EQ) {
                        if (assemble_expr(a, FE_CHECKTUPLE) < 0)
                                return -1;
                } else {
                        instr = attr ? INSTR_GETATTR : INSTR_GETITEM;
                        add_instr(a, INSTR_COPY, 0, 2);
                        add_instr(a, INSTR_COPY, 0, 2);
                        add_instr(a, instr, 0, 0);
                        if (assemble_preassign(a, t) < 0)
                                return -1;
                }
                instr = attr ? INSTR_SETATTR : INSTR_SETITEM;
                add_instr(a, instr, 0, 0);
                return 1;
        } else {
                bug_on(flags != FEE_EVAL);
                return 0;
        }
}

/*
 * Descend the rabbit hole of 'a.b[c].d().e' monsters.
 * @flags: contains one of the three bitfield values when ANDed
 *         with FEE_MASK:
 *         - FEE_DEL: delete element
 *         - FEE_ASGN: assign to element if followed by '=', '+=', etc.
 *         - FEE_EVAL: do not assign, evaluate only
 *
 * Return: 1 if an evaluated item is dangling on the stack
 *         0 if not, e.g. because an assignment occurred
 *         -1 if error
 */
static int
assemble_primary_elements(struct assemble_t *a, unsigned int flags)
{
        flags &= FEE_MASK;
        while (istok_indirection(a->oc->t)) {
                int mres;
                switch (a->oc->t) {
                case OC_PER:
                        if (as_errlex(a, OC_IDENTIFIER) < 0)
                                return -1;
                        if (ainstr_load_const(a, a->oc) == RES_ERROR)
                                return -1;
                        mres = maybe_modattr(a, flags, true);
                        if (mres < 0)
                                return -1;
                        else if (mres)
                                return 0;
                        add_instr(a, INSTR_GETATTR, 0, 0);
                        break;

                case OC_LBRACK:
                        if (assemble_slice(a) < 0)
                                return -1;
                        if (as_lex(a) < 0)
                                return -1;
                        if (a->oc->t == OC_RBRACK) {
                                mres = maybe_modattr(a, flags, false);
                                if (mres < 0)
                                        return -1;
                                else if (mres)
                                        return 0;
                                as_unlex(a);
                        }
                        add_instr(a, INSTR_GETITEM, 0, 0);
                        if (as_errlex(a, OC_RBRACK) < 0)
                                return -1;
                        break;

                case OC_LPAR:
                        as_unlex(a);
                        if (assemble_call_func(a) < 0)
                                return -1;
                        if (flags == FEE_DEL) {
                                int t;
                                if (as_lex(a) < 0)
                                        return -1;
                                t = a->oc->t;
                                as_unlex(a);
                                if (!istok_indirection(t)) {
                                        err_setstr(SyntaxError,
                                            "Trying to delete anonymous result of function call");
                                        return -1;
                                }
                        }
                        break;

                default:
                        err_setstr(SyntaxError, "Invalid token");
                        return -1;
                }

                if (as_lex(a) < 0)
                        return -1;
        }

        if (!!flags && a->oc->t == OC_SEMI)
                as_unlex(a);

        return 1;
}

static int
assemble_primary_elements__(struct assemble_t *a)
{
        if (as_lex(a) < 0)
                return -1;
        if (a->oc->t == OC_SEMI) {
                as_unlex(a);
                return 1;
        }
        return assemble_primary_elements(a, FEE_ASGN);
}

/* return 1 if item left on the stack, 0 if not, -1 if error */
static int
assemble_identifier(struct assemble_t *a, unsigned int flags)
{
        struct list_t names;
        int needsize, star;
        struct names_t *n;
        int ret;

        if (a->oc->t == OC_IDENTIFIER) {
                ret = assemble_super_expr(a);
                if (ret) {
                        if (ret < 0)
                                return -1;
                        return assemble_primary_elements__(a);
                }
        }

        needsize = gather_names(a, &names, &star, ERRH_EXCEPTION);
        if (needsize < 0)
                return -1;
        if (needsize > 1) {
                /* eg. "a, b" or "a, b = (some, iterable)" */
                struct list_t *p;

                if (a->oc->t == OC_SEMI) {
                        /* expression statement, e.g. "a, b" */
                        token_pos_t pos = AS_LIST2NAMES(names.prev)->pos;
                        (void)as_swap_pos(a, pos);
                        as_unlex(a);
                        if (assemble_expr(a, FE_CHECKTUPLE) < 0)
                                goto err_cleanup;
                        goto one;
                }

                if (a->oc->t != OC_EQ) {
                        err_ae_expect(a, OC_EQ);
                        goto err_cleanup;
                }
                if (assemble_expr(a, FE_CHECKTUPLE) < 0)
                        goto err_cleanup;
                if (star < 0) {
                        add_instr(a, INSTR_UNPACK, 0, needsize);
                } else {
                        add_instr(a, INSTR_UNPACK_SPECIAL,
                                  0, star << 8 | needsize);
                }
                list_foreach(p, &names) {
                        n = AS_LIST2NAMES(p);
                        if (ainstr_assign_symbol(a, n->pos) < 0)
                                goto err_cleanup;
                }
                goto zero;
        }

        n = AS_LIST2NAMES(names.next);
        if (a->oc->t == OC_EQ) {
                /*
                 * x = value;
                 * Don't load, INSTR_ASSIGN_LOCAL knows where from frame
                 * pointer to store 'value'
                 */
                if (assemble_expr(a, FE_CHECKTUPLE) < 0)
                        goto err_cleanup;
                if (ainstr_assign_symbol(a, n->pos) < 0)
                        goto err_cleanup;
                goto zero;
        } else if (istok_assign(a->oc->t)) {
                /*
                 * x++;
                 * x += value;
                 * ...
                 */
                if (ainstr_load_symbol(a, n->pos) < 0)
                        goto err_cleanup;
                if (assemble_preassign(a, a->oc->t) < 0)
                        goto err_cleanup;
                if (ainstr_assign_symbol(a, n->pos) < 0)
                        goto err_cleanup;
                goto zero;
        } else if (istok_indirection(a->oc->t)) {
                /*
                 * x(args);
                 * x[i] [= value];
                 * x.big(damn)[mess].of.stuff...
                 * ...
                 * Here we are not modifying x directly.  We are either
                 * calling a function or modifying one of x's descendants.
                 */
                as_unlex(a);
                if (ainstr_load_symbol(a, n->pos) < 0)
                        goto err_cleanup;
                cleanup_names(&names);
                return assemble_primary_elements__(a);
        } else {
                /*
                 * either an expression statement (allowed in EvilCandy)
                 * beginning with an identifier (eg. "a == b") or a bad
                 * statement.  Try evaluation instead.
                 */
                as_unlex(a);
                as_unlex(a);
                if (assemble_expr(a, FE_CHECKTUPLE) < 0)
                        goto err_cleanup;
                goto one;
        }

err_cleanup:
        ret = -1;
        goto out;
one:
        ret = 1;
        goto out;
zero:
        ret = 0;
        goto out;
out:
        cleanup_names(&names);
        return ret;
}

static int
assemble_delete(struct assemble_t *a, unsigned int flags)
{
        token_pos_t pos;
        struct token_t *name;

        if (as_lex(a) < 0)
                return -1;
        pos = as_savetok(a, &name);

        if (as_lex(a) < 0)
                return -1;
        if (istok_indirection(a->oc->t)) {
                if (name->t != OC_IDENTIFIER)
                        goto baddelete;
                if (ainstr_load_symbol(a, pos) < 0)
                        return -1;
                if (assemble_primary_elements(a, FEE_DEL) < 0)
                        return -1;
        } else {
                /*
                 * Cannot delete variables, but we can reduce their
                 * memory footprint by reassigning them to NULL.
                 *
                 * XXX REVISIT: Deletion is not impossible, nor am I
                 * following EMCAScript, so maybe allow true deletion
                 * from the namespace after all; it would allow
                 * redeclaration, which could come in handy.
                 */
                if (name->t != OC_IDENTIFIER)
                        goto baddelete;

                as_unlex(a);
                if (ainstr_load_null(a) == RES_ERROR)
                        return -1;
                if (ainstr_assign_symbol(a, pos) < 0)
                        return -1;
        }
        return 0;

baddelete:
        /* back up for more accurate error reporting */
        as_unlex(a);
        err_setstr(SyntaxError, "Invalid expression for delete");
        return -1;
}

/*
 * helper to assemble_declarator_stmt
 *
 * return index >= 0, or -1 if error
 *
 * FE_SKIPNULLASSIGN is because we could be parsing a repetitive loop, in
 * which case the variable needs to be reset each iteration (since it's
 * technically being re-declared).
 *
 * DO use FE_SKIPNULLASSIGN if the line is
 *      let x = initializer;
 * DO NOT use FE_SKIPNULLASIGN if the line is
 *      let x;
 */
static int
assemble_declare(struct assemble_t *a, struct token_t *name,
                 bool global, unsigned int flags)
{
        int namei;
        bug_on(global && name == NULL);
        if (global) {
                if (as_seek_rodata_tok(a, name, &namei) == RES_ERROR)
                        return -1;
                add_instr(a, INSTR_NEW_GLOBAL, 0, namei);
        } else if (!!(flags & FE_TOP)) {
                /* Interactive, top-level scope */
                enum result_t res;
                if (as_seek_rodata_tok(a, name, &namei) == RES_ERROR)
                        return -1;
                add_instr(a, INSTR_NEW_NAME, 0, namei);
                bug_on(!a->localdict);
                /* We really just care about the key, hence NullVar */
                res = dict_setitem_exclusive(a->localdict, name->v, NullVar);
                if (res != RES_OK) {
                        bug_on(res != RES_ERROR_NORAISE);
                        err_setstr(SyntaxError,
                                   "Redefining variable (%N)", name->v);
                        return -1;
                }
        } else {
                bug_on(!name);
                namei = as_add_local(a, name->v);
                if (namei < 0)
                        return -1;
                if (!(flags & FE_SKIPNULLASSIGN)) {
                        if (ainstr_load_null(a) == RES_ERROR)
                                return -1;
                        add_instr(a, INSTR_ASSIGN_LOCAL, IARG_PTR_FP, namei);
                }
        }
        return namei;
}

static int
assemble_declarator_stmt(struct assemble_t *a, int tok, unsigned int flags)
{
        struct list_t names, *p;
        bool global;
        int needsize, star;
        unsigned int extraflags = 0;

        if (as_lex(a) < 0)
                return -1;
        if (a->oc->t != OC_MUL && a->oc->t != OC_IDENTIFIER) {
                err_ae_expect(a, OC_IDENTIFIER);
                return -1;
        }

        needsize = gather_names(a, &names, &star, ERRH_EXCEPTION);
        if (needsize < 0)
                return -1;
        (void)star;

        global = tok == OC_GBL;

        if (a->oc->t == OC_EQ)
                extraflags = FE_SKIPNULLASSIGN;

        list_foreach(p, &names) {
                struct names_t *n = AS_LIST2NAMES(p);
                struct token_t *tok = AS_NAME2TOK(a, n);
                n->namei = assemble_declare(a, tok,
                                            global, flags | extraflags);
                if (n->namei < 0)
                        goto err_clean;
        }

        if (a->oc->t == OC_SEMI) {
                /*
                 * XXX: star >= 0 means someone typed eg. 'let a, *b, c;'
                 * We are allowing it and ignoring the star. Should we?
                 */
                as_unlex(a);
                goto done;
        }

        if (a->oc->t != OC_EQ) {
                /* for initializers, only '=', not '+=' or such */
                err_ae_expect(a, OC_EQ);
                goto err_clean;
        }

        if (assemble_expr(a, FE_CHECKTUPLE) < 0)
                goto err_clean;

        if (needsize != 1) {
                if (star < 0) {
                        add_instr(a, INSTR_UNPACK, 0, needsize);
                } else {
                        add_instr(a, INSTR_UNPACK_SPECIAL,
                                0, star << 8 | needsize);
                }

        }

        list_foreach(p, &names) {
                struct names_t *n = AS_LIST2NAMES(p);
                if (ainstr_assign_initializer(a, flags,
                                              global, n->namei) < 0) {
                        goto err_clean;
                }

        }
done:
        cleanup_names(&names);
        return 0;
err_clean:
        cleanup_names(&names);
        return -1;
}

static int
assemble_return_or_yield(struct assemble_t *a, int tok)
{
        int opcode = (tok == OC_RETURN)
                     ? INSTR_RETURN_VALUE : INSTR_YIELD_VALUE;
        if (as_lex(a) < 0)
                return -1;
        if (a->oc->t == OC_SEMI) {
                as_unlex(a);
                ainstr_return_null(a);
        } else {
                as_unlex(a);
                if (assemble_expr(a, FE_CHECKTUPLE) < 0)
                        return -1;
                add_instr(a, opcode, 0, 0);
        }

        if (tok == OC_YIELD) {
                instruction_t *ii = (instruction_t *)a->fr->af_instr.s;
                if (ii[0].code != INSTR_RETURN_GENERATOR)
                        insert_instr_at_bottom(a, INSTR_RETURN_GENERATOR, 0, 0);
        }
        return 0;
}

static int
assemble_try(struct assemble_t *a)
{
        struct token_t *exctok;
        int finally = as_next_label(a);
        int catch = as_next_label(a);
        token_pos_t excpos;

        if (ainstr_push_block(a, IARG_TRY, catch) < 0)
                return -1;

        /* block of the try { ... } statement */
        if (assemble_stmt(a, 0, 0) < 0)
                return -1;
        ainstr_pop_block(a, IARG_TRY);
        add_instr(a, INSTR_B, 0, finally);

        if (as_errlex(a, OC_CATCH) < 0)
                return -1;
        if (as_set_label(a, catch) < 0)
                return -1;

        /* block of the catch(x) { ... } statement */
        if (as_errlex(a, OC_LPAR) < 0)
                return -1;
        if (as_errlex(a, OC_IDENTIFIER) < 0)
                return -1;
        excpos = as_savetok(a, &exctok);
        if (as_errlex(a, OC_RPAR) < 0)
                return -1;
        /* See issue #66: Put exception name in a child scope */
        if (ainstr_push_block(a, IARG_BLOCK, 0) < 0)
                return -1;
        if (as_add_local(a, exctok->v) < 0)
                return -1;
        if (ainstr_assign_symbol(a, excpos) < 0)
                return -1;
        if (assemble_stmt(a, 0, 0) < 0)
                return -1;
        ainstr_pop_block(a, IARG_BLOCK);

        if (as_lex(a) < 0)
                return -1;

        if (as_set_label(a, finally) < 0)
                return -1;

        if (a->oc->t == OC_FINALLY) {
                /* block of the finally { ... } statement */
                if (assemble_stmt(a, 0, 0) < 0)
                        return -1;
        } else {
                as_unlex(a);
        }
        return 0;
}

static int
assemble_if(struct assemble_t *a)
{
        int true_jmpend = as_next_label(a);
        int jmpelse = as_next_label(a);
        /*
         * The 'if' of 'else if' is technically the start of its own
         * statement, so we could do this recursively and more simply,
         * but let's instead be friendlier to the C stack.
         */
        while (a->oc->t == OC_IF) {
                int jmpend = as_next_label(a);
                if (assemble_expr(a, FE_CHECKTUPLE) < 0)
                        return -1;
                add_instr(a, INSTR_B_IF, 0, jmpelse);
                if (assemble_stmt(a, 0, 0) < 0)
                        return -1;
                add_instr(a, INSTR_B, 0, true_jmpend);
                if (as_set_label(a, jmpelse) < 0)
                        return -1;

                if (as_lex(a) < 0)
                        return -1;
                if (a->oc->t == OC_ELSE) {
                        jmpelse = jmpend;
                        if (as_lex(a) < 0)
                                return -1;
                } else {
                        as_unlex(a);
                        if (as_set_label(a, jmpend) < 0)
                                return -1;
                        goto done;
                }
        }

        /* final else */
        as_unlex(a);
        if (as_set_label(a, jmpelse) < 0)
                return -1;
        if (assemble_stmt(a, 0, 0) < 0)
                return -1;

done:
        if (as_set_label(a, true_jmpend) < 0)
                return -1;
        return 0;
}

static int
assemble_while(struct assemble_t *a)
{
        int start = as_next_label(a);
        int breakto = as_next_label(a);

        if (ainstr_push_block(a, IARG_LOOP, breakto) < 0)
                return -1;

        if (as_set_label(a, start) < 0)
                return -1;

        if (assemble_expr(a, FE_CHECKTUPLE) < 0)
                return -1;

        add_instr(a, INSTR_B_IF, 0, breakto);
        if (assemble_stmt(a, FE_CONTINUE, start) < 0)
                return -1;
        add_instr(a, INSTR_B, 0, start);

        ainstr_pop_block(a, IARG_LOOP);

        if (as_set_label(a, breakto) < 0)
                return -1;
        return 0;
}

static int
assemble_do(struct assemble_t *a)
{
        int start = as_next_label(a);
        int breakto = as_next_label(a);

        if (ainstr_push_block(a, IARG_LOOP, breakto) < 0)
                return -1;

        if (as_set_label(a, start) < 0)
                return -1;
        if (assemble_stmt(a, FE_CONTINUE, start) < 0)
                return -1;
        if (as_errlex(a, OC_WHILE) < 0)
                return -1;
        if (assemble_expr(a, FE_CHECKTUPLE) < 0)
                return -1;
        add_instr(a, INSTR_B_IF, 1, start);

        ainstr_pop_block(a, IARG_LOOP);

        if (as_set_label(a, breakto) < 0)
                return -1;
        return 0;
}

static int
assemble_foreach2(struct assemble_t *a, struct list_t *names,
                  int star, int needsize)
{
        int iternext = as_next_label(a);
        if (needsize == 1) {
                /* needle is the 'a' of 'for (a in b)' */
                struct names_t *n = AS_LIST2NAMES(names->next);
                struct token_t *tok = AS_NAME2TOK(a, n);
                bug_on(!tok->v);
                n->namei = as_add_local(a, tok->v);
                if (n->namei < 0)
                        return -1;
                add_instr(a, INSTR_ASSIGN_LOCAL, IARG_PTR_FP, n->namei);
        } else {
                /*
                 * needle is itself a sequence, the unnamed container
                 * of 'a' and 'b' and child of 'c' in 'for (a, b in c)'.
                 */
                struct list_t *p;
                int i = 0;

                list_foreach(p, names) {
                        struct names_t *n = AS_LIST2NAMES(p);
                        struct token_t *tok = AS_NAME2TOK(a, n);
                        bug_on(!tok->v);
                        n->namei = as_add_local(a, tok->v);
                        if (n->namei < 0)
                                return -1;
                        i++;
                }
                bug_on(i != needsize);
                if (star < 0) {
                        add_instr(a, INSTR_UNPACK, 0, needsize);
                } else {
                        add_instr(a, INSTR_UNPACK_SPECIAL,
                                  0, star << 8 | needsize);
                }
                list_foreach(p, names) {
                        struct names_t *n = AS_LIST2NAMES(p);
                        add_instr(a, INSTR_ASSIGN_LOCAL, IARG_PTR_FP, n->namei);
                }
        }
        if (assemble_stmt(a, FE_CONTINUE, iternext) < 0)
                return -1;
        if (as_set_label(a, iternext) < 0)
                return -1;
        return 0;
}

static int
assemble_foreach1(struct assemble_t *a, int breakto)
{
        struct list_t names;
        int star;
        int forelse = as_next_label(a);
        int iter = as_next_label(a);
        int needsize;
        bool have_par = false;

        if (as_lex(a) < 0)
                return -1;

        if (a->oc->t == OC_LPAR) {
                have_par = true;
                if (as_lex(a) < 0)
                        return -1;
        }

        /* save names of the 'needles' in 'for needles in haystack' */
        if (a->oc->t != OC_MUL && a->oc->t != OC_IDENTIFIER) {
                err_ae_expect(a, OC_IDENTIFIER);
                return -1;
        }
        needsize = gather_names(a, &names, &star, ERRH_EXCEPTION);
        if (needsize < 0)
                return -1;

        if (a->oc->t != OC_IN) {
                err_ae_expect(a, OC_IN);
                goto err_cleanup;
        }

        /* push 'haystack onto the stack */
        if (assemble_expr(a, FE_CHECKTUPLE) < 0)
                goto err_cleanup;

        if (have_par) {
                if (as_errlex(a, OC_RPAR) < 0)
                        goto err_cleanup;
        }

        /* maybe replace 'haystack' with iterator */
        add_instr(a, INSTR_FOREACH_SETUP, 0, 0);
        if (as_set_label(a, iter) < 0)
                goto err_cleanup;
        add_instr(a, INSTR_FOREACH_ITER, 0, forelse);

        if (ainstr_push_block(a, IARG_BLOCK, 0) < 0)
                goto err_cleanup;
        if (assemble_foreach2(a, &names, star, needsize) < 0)
                goto err_cleanup;
        ainstr_pop_block(a, IARG_BLOCK);

        add_instr(a, INSTR_B, 0, iter);

        if (as_set_label(a, forelse) < 0)
                goto err_cleanup;
        if (as_lex(a) < 0)
                goto err_cleanup;
        if (a->oc->t == OC_NOBREAK) {
                if (assemble_stmt(a, 0, 0) < 0)
                        goto err_cleanup;
        } else {
                as_unlex(a);
        }
        cleanup_names(&names);
        return 0;

err_cleanup:
        cleanup_names(&names);
        return -1;
}

static int
assemble_foreach(struct assemble_t *a)
{
        int breakto = as_next_label(a);
        if (ainstr_push_block(a, IARG_LOOP, breakto) < 0)
                return -1;

        if (assemble_foreach1(a, breakto) < 0)
                return -1;

        ainstr_pop_block(a, IARG_LOOP);
        if (as_set_label(a, breakto) < 0)
                return -1;
        return 0;
}

static int
assemble_throw(struct assemble_t *a)
{
        if (assemble_expr(a, FE_CHECKTUPLE) < 0)
                return -1;
        add_instr(a, INSTR_THROW, 0, 0);
        return 0;
}

/*
 * "function name(){...}" as opposed to "let name = function(){...};"
 * "class name(){...}"    as opposed to "let name = class(){...};"
 *
 * assemble_expr() deals with the latter case, this deals with the
 * former, making it functionally equivalent to the latter.
 * These are only permitted as statements; they cannot exist as
 * expressions, e.g. "let x = function y() {...};"
 */
static int
assemble_named_callable(struct assemble_t *a, int parsed_token,
                        struct token_t *name_token, unsigned int flags)
{
        int result;
        int namei = assemble_declare(a, name_token, false,
                                     flags | FE_SKIPNULLASSIGN);
        if (namei < 0)
                return -1;

        /* assemble */
        switch (parsed_token) {
        case OC_FUNC:
                result = assemble_funcdef(a, name_token);
                break;
        case OC_CLASS:
                result = assemble_classdef(a, name_token);
                break;
        default:
                result = -1;
                bug();
        }
        if (result < 0)
                return -1;

        if (ainstr_assign_initializer(a, flags, false, namei) < 0)
                return -1;
        return 0;
}

static int
assemble_namespace_stmt(struct assemble_t *a, unsigned int flags)
{
        int namei;
        struct token_t *name_token;

        if (as_errlex(a, OC_IDENTIFIER) < 0)
                return -1;
        name_token = a->oc;
        namei = assemble_declare(a, name_token, false,
                                 flags | FE_SKIPNULLASSIGN);
        if (namei < 0)
                return -1;
        if (assemble_namespace(a, name_token) < 0)
                return -1;
        if (ainstr_assign_initializer(a, flags, false, namei) < 0)
                return -1;
        return 0;
}

/*
 * Note: 'import' as a keyword is statement-only.
 * Expression form should use the importfile() built-in function.
 */
static int
assemble_import_stmt(struct assemble_t *a, unsigned int flags)
{
        int namei;
        struct token_t *from_token, *to_token;

        if (as_errlex(a, OC_IDENTIFIER) < 0)
                return -1;
        from_token = a->oc;
        if (as_lex(a) < 0)
                return -1;

        if (as_curtok_is_softkey(a, "as")) {
                /* import FROM_NAME as TO_NAME */
                if (as_errlex(a, OC_IDENTIFIER) < 0)
                        return -1;
                to_token = a->oc;
        } else {
                /* "import NAME", treat like "import NAME as NAME" */
                as_unlex(a);
                to_token = from_token;
        }
        namei = assemble_declare(a, to_token, false,
                                 flags | FE_SKIPNULLASSIGN);
        if (namei < 0)
                return -1;
        if (ainstr_load_const(a, from_token) == RES_ERROR)
                return -1;
        add_instr(a, INSTR_IMPORT, 0, 0);
        ainstr_assign_initializer(a, flags, false, namei);
        return 0;
}

/*
 * parse '{' stmt; stmt;... '}'
 * The first '{' has already been read.
 */
static int
assemble_block_stmt(struct assemble_t *a, unsigned int flags,
                    int continueto)
{
        int arg1, arg2;
        if (!!(flags & FE_CONTINUE)) {
                arg1 = IARG_CONTINUE;
                arg2 = continueto;
        } else {
                arg1 = IARG_BLOCK;
                arg2 = 0;
        }

        if (ainstr_push_block(a, arg1, arg2) < 0)
                return -1;

        /* don't pass this down */
        flags &= ~FE_CONTINUE;

        for (;;) {
                int t;

                /* peek for end of compound statement */
                if ((t = as_lex(a)) < 0 || t == OC_EOF) {
                        if (t == OC_EOF)
                                err_ae_brace();
                        return -1;
                } else if (t == OC_RBRACE) {
                        break;
                }
                as_unlex(a);

                if (assemble_stmt(a, flags, -1) < 0)
                        return -1;
        }
        ainstr_pop_block(a, arg1);
        return 0;
}

/* parse the stmt of 'stmt' + ';' */
static int
assemble_stmt_simple(struct assemble_t *a, unsigned int flags,
                     int continueto)
{
        int pop_arg, need_pop, need_semi;

        need_pop = 0;
        need_semi = 1;
        pop_arg = IARG_POP_NORMAL;
        if (!!(flags & FE_TOP)) {
                if (a->inp_type == AS_STRING &&
                    !!(flags & FE_EVALONLY)) {
                        /*
                         * Special case:  don't require things like
                         * "eval('2.5;')" when "eval('2.5')" will do.
                         */
                        need_semi = 0;
                        if (as_lex(a) < 0)
                                return -1;
                        if (a->oc->t == OC_EOF)
                                return 0;
                        goto eval_only;
                } else {
                        bug_on(a->inp_type != AS_TTY);
                        pop_arg = IARG_POP_PRINT;
                }
        }

        if (as_lex(a) < 0)
                return -1;

        /* just needed for locations */
        assemble_label_here(a);

        /* cases return early if semicolon not expected at the end */
        switch (a->oc->t) {
        case OC_DELETE:
                return assemble_delete(a, flags);
        case OC_IMPORT:
                if (assemble_import_stmt(a, flags) < 0)
                        return -1;
                need_pop = 0;
                break;
        case OC_EOF:
                return 0;
        case OC_MUL:
        case OC_IDENTIFIER:
                need_pop = assemble_identifier(a, flags);
                if (need_pop < 0)
                        return -1;
                /*
                 * See gh issue #55.
                 *
                 * We need semicolon, but a->oc->t will already be there,
                 * so rather than fall through to check below (which
                 * advances token), check it manually here.
                 */
                if (a->oc->t == OC_SEMI) {
                        need_semi = 0;
                        if (as_lex(a) < 0)
                                return -1;
                } else if (a->oc->t == OC_PLUSPLUS
                           || a->oc->t == OC_MINUSMINUS) {
                        need_semi = 1;
                } else {
                        err_ae_expect(a, OC_SEMI);
                        return -1;
                }
                break;
        case OC_SEMI:
                /* empty statement */
                as_unlex(a);
                break;
        case OC_RPAR:
                err_setstr(SyntaxError, "Unbalanced parenthesis");
                return -1;
        case OC_LET:
        case OC_GBL:
                if (assemble_declarator_stmt(a, a->oc->t, flags) < 0)
                        return -1;
                break;
        case OC_FUNC:
        case OC_CLASS: {
                int tk = a->oc->t;
                if (as_lex(a) < 0)
                        return -1;
                if (a->oc->t != OC_IDENTIFIER) {
                        as_unlex(a);
                        goto eval_only;
                }
                return assemble_named_callable(a, tk, a->oc, flags);
        }
        case OC_NAMESPACE:
                return assemble_namespace_stmt(a, flags);
        case OC_RETURN:
        case OC_YIELD:
                if (!!(flags & FE_TOP)) {
                        err_setstr(SyntaxError,
                                "Cannot return in interactive mode while outside of a function");
                        return -1;
                }
                if (assemble_return_or_yield(a, a->oc->t) < 0)
                        return -1;
                break;
        case OC_BREAK:
                add_instr(a, INSTR_BREAK, 0, 0);
                break;
        case OC_CONTINUE:
                add_instr(a, INSTR_CONTINUE, 0, 0);
                break;
        case OC_THROW:
                if (assemble_throw(a) < 0)
                        return -1;
                break;
        case OC_TRY:
                return assemble_try(a);
        case OC_IF:
                return assemble_if(a);
        case OC_WHILE:
                return assemble_while(a);
        case OC_FOR:
                return assemble_foreach(a);
        case OC_LBRACE:
                return assemble_block_stmt(a, flags & ~FE_TOP, continueto);
        case OC_DO:
                if (assemble_do(a) < 0)
                        return -1;
                need_pop = 0;
                break;
        default:
eval_only:
                /* value expression */
                as_unlex(a);
                if (assemble_expr(a, FE_CHECKTUPLE) < 0)
                        return -1;
                need_pop = 1;

                break;
        }

        /* Need to balance stack */
        if (need_pop) {
                if (!a->fp && !!(flags & FE_EVALONLY)) {
                        add_instr(a, INSTR_RETURN_VALUE, 0, 0);
                } else {
                        add_instr(a, INSTR_POP, pop_arg, 0);
                }
        }

        if (need_semi) {
                if (as_lex(a) < 0)
                        return -1;
                if (a->oc->t != OC_SEMI) {
                        err_ae_expect(a, OC_SEMI);
                        return -1;
                }
        }
        return 0;
}

/*
 * assemble_stmt - Parser for the top-level statement
 * @flags: FE_xxxx flags
 *
 * This covers block statement and single-line statements
 *
 *      single-line expr:       STMT ';'
 *      block:                  '{' STMT ';' STMT ';'... '}'
 *
 * See Documentation for the details.
 */
static int
assemble_stmt(struct assemble_t *a, unsigned int flags, int continueto)
{
        static long recursion = 0;
        int ret;

        if (recursion >= RECURSION_MAX) {
                err_setstr(RecursionError, "Recursion limit reached");
                return -1;
        }
        recursion++;

        ret = assemble_stmt_simple(a, flags, continueto);

        recursion--;
        return ret;
}

static struct assemble_t *
new_assembler(const char *source_file_name, FILE *fp,
              Object *localdict, const char *src_str)
{
        struct assemble_t *a;
        struct token_state_t *prog;

        bug_on((!!fp) == (!!src_str));
        bug_on(!!localdict && !!src_str);

        if (fp) {
                prog = token_state_new(fp);
                if (!prog) /* no tokens, just eof */
                        return NULL;
        } else {
                bug_on(!src_str);
                prog = token_state_from_string(src_str);
        }

        a = ecalloc(sizeof(*a));
        a->file_name = (char *)source_file_name;
        a->fp = fp;
        a->prog = prog;
        a->oc = NULL;
        a->func = FUNC_INIT;
        if (localdict) {
                a->inp_type = AS_TTY;
                a->localdict = dictvar_new();
                dict_copyto(a->localdict, localdict);
        } else {
                a->inp_type = a->fp ? AS_SCRIPT : AS_STRING;
                a->localdict = NULL;
        }
        list_init(&a->active_frames);
        list_init(&a->finished_frames);
        assemble_frame_push(a, as_next_funcno(a), NULL);
        return a;
}

static struct assemble_t *
new_string_assembler(const char *str)
{
        return new_assembler("<string>", NULL, NULL, str);
}

static struct assemble_t *
new_file_assembler(const char *source_file_name,
                   FILE *fp, Object *localdict)
{
        return new_assembler(source_file_name, fp, localdict, NULL);
}

static void
as_delete_frame_list(struct list_t *parent_list)
{
        struct list_t *li, *tmp;
        list_foreach_safe(li, tmp, parent_list) {
                struct as_frame_t *fr = list2frame(li);
                list_remove(&fr->list);

                VAR_DECR_REF(fr->af_locals);
                VAR_DECR_REF(fr->af_closures);
                VAR_DECR_REF(fr->af_rodata);
                VAR_DECR_REF(fr->af_names);
                if (fr->af_funcname)
                        VAR_DECR_REF(fr->af_funcname);

                buffer_free(&fr->af_localmap);
                buffer_free(&fr->af_labels);
                buffer_free(&fr->af_instr);
                buffer_free(&fr->af_locations);

                /*
                 * Do not free af_locations_packed.
                 * If that was ever set, then ownership has already
                 * passed to xptr.c code.
                 */

                efree(fr);
        }
}

static void
free_assembler(struct assemble_t *a)
{
        if (a->localdict)
                VAR_DECR_REF(a->localdict);
        as_delete_frame_list(&a->active_frames);
        as_delete_frame_list(&a->finished_frames);
        token_state_free(a->prog);
        efree(a);
}

/**
 * assemble_next - Parse input and convert into an array of pseudo-
 *                 assembly instructions
 * @a:          Handle to the assembler state machine
 * @toeof:      `true' to parse an entire input stream.  `false' to parse
 *              a single top-level statement
 * @flags:      FE_xxx flags to pass down the assembler
 *
 * Return: one of...
 *       - Top-level XptrType object for this file/stream/string.
 *       - NULL if @a is already at end of input
 *       - ErrorVar if an error occurred
 */
static Object *
assemble_next(struct assemble_t *a, bool toeof, unsigned int flags)
{
        if (a->oc && a->oc->t == OC_EOF)
                return NULL;

        /* need to reserve space for top-level args */
        if (as_add_local(a, STRCONST_ID(__optarg__)) < 0)
                return ErrorVar;
        if (as_add_local(a, STRCONST_ID(__kwarg__)) < 0)
                return ErrorVar;
        do {
                if (assemble_stmt(a, flags, -1) < 0) {
                        bug_on(!err_occurred());
                        return ErrorVar;
                }
        } while (toeof && a->oc->t != OC_EOF);
        add_instr(a, INSTR_END, 0, 0);

        list_remove(&a->fr->list);
        list_add_front(&a->fr->list, &a->finished_frames);

        return assemble_post(a);
}

/* **********************************************************************
 *                      API functions
 ***********************************************************************/
/*
 * assemble() and assemble_string() are the only intentional API
 * functions.  The rest below are forward-declared in internal/assemble.h
 * and used by assemble_post.c
 */

int
assemble_frame_next_label(struct as_frame_t *fr)
{
        /* XXX initialize to < 0 to sanity check later? */
        short v = 0;
        buffer_putd(&fr->af_labels, &v, sizeof(short));
        return as_frame_nlabel(fr) - 1;
}

void
assemble_frame_set_label(struct as_frame_t *fr, int jmp, unsigned long val)
{
        unsigned short *data;
        bug_on(jmp >= as_frame_nlabel(fr));
        data = (unsigned short *)fr->af_labels.s;
        /*
         * Limit to 15 bits instead of 16, because the final jump arg
         * will be directional.  We will need an extended-arg method for
         * instructions before we can support Functions of Unusual Size.
         */
        bug_on(val > 32767);
        data[jmp] = (unsigned short)val;
}

enum result_t
assemble_seek_rodata(struct assemble_t *a, Object *v, int *result)
{
        Object *rodata = a->fr->af_rodata;
        ssize_t i;
        if (array_indexof_strict(rodata, v, &i) == RES_ERROR)
                return RES_ERROR;
        if (i < 0) {
                i = seqvar_size(rodata);
                if (array_append(rodata, v) == RES_ERROR)
                        return RES_ERROR;
        }
        *result = i;
        return RES_OK;
}

#if DBUG_PROFILE_LOAD_TIME
# define CLOCK_DECLARE() clock_t __FUNCTION__##clk
# define CLOCK_SAVE() \
  do { \
          __FUNCTION__##clk = clock(); \
  } while (0)
# define CLOCK_REPORT() \
  do { \
          DBUG("That took %lld clocks", \
               (long long)(clock() - __FUNCTION__##clk)); \
  } while (0)
#else
# define CLOCK_DECLARE()  do { (void)0; } while (0)
# define CLOCK_SAVE()     do { (void)0; } while (0)
# define CLOCK_REPORT()   do { (void)0; } while (0)
#endif

/**
 * assemble - Parse input and convert into byte code
 * @filename:   Name of file, for usage later by serializer and disassembler
 * @fp:         Handle to the open source file, at its starting position.
 * @localdict:  NULL if in script mode.  If in interactive mode, the
 *              dictionary used by the VM for top-level local variables.
 *
 * Return: One of the following...
 *            - XptrType object ready for the VM to use
 *            - ErrroVar if error
 *            - NULL if EOF encountered before there was anything to
 *              interpret.
 */
Object *
assemble_a(const char *filename, FILE *fp, Object *localdict)
{
        Object *ret;
        struct assemble_t *a;
        bool toeof;
        CLOCK_DECLARE();

        a = new_file_assembler(filename, fp, localdict);
        if (!a)
                return NULL;

        toeof = !localdict;

        CLOCK_SAVE();
        ret = assemble_next(a, toeof, localdict ? FE_TOP : 0);
        CLOCK_REPORT();

        bug_on(ret != ErrorVar && err_occurred());
        free_assembler(a);

        return ret;
}

/**
 * assemble_string - Like assemble, but using a C string for input
 * @str: string containing EvilCandy-syntax code.
 *
 * Return: Same type of result as assemble().
 */
Object *
assemble_string_a(const char *str, bool eval_only)
{
        struct assemble_t *a;
        Object *ret;
        unsigned int flags;

        a = new_string_assembler(str);
        if (!a)
                return NULL;

        if (eval_only)
                flags = FE_TOP | FE_EVALONLY;
        else
                flags = 0;
        ret = assemble_next(a, !eval_only, flags);

        /* Make sure it was one expression */
        if (eval_only && ret != NULL && ret != ErrorVar) {
                int t;
                if ((t = as_lex(a)) < 0 || t != OC_EOF) {
                        if (t >= 0) {
                                err_setstr(SyntaxError,
                                        "Excess tokens in eval() string");
                        }
                        VAR_DECR_REF(ret);
                        ret = ErrorVar;
                }
        }
        bug_on(ret != ErrorVar && err_occurred());
        free_assembler(a);
        return ret;
}

