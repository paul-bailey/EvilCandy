/* All the enumerations which should be visible to the whole project */
#ifndef EVILCANDY_EVCENUMS_H
#define EVILCANDY_EVCENUMS_H

/* Tunable parameters */
enum {
        /*
         * XXX: Arbitrary choice for value, do some research and find out
         * if there's a known reason for a specific pick/method for stack
         * overrun protection.
         */
        RECURSION_MAX   = 256,

        /* for vm.c */
        /* TODO: Make VM_STACK_SIZE configurable by the command-line. */
        VM_STACK_SIZE   = 1024 * 16,

        /*
         * These are static definitions of array sizes in struct
         * asframe_t, a temporary struct used by the parser.  I could
         * replace these limits with something more dynamic, though I'm
         * getting sick of calling malloc everywhere.  The heap doesn't
         * grow on trees.
         */
        FRAME_ARG_MAX   = 24,
        FRAME_STACK_MAX = 128,
        FRAME_NEST_MAX  = 32,
        FRAME_CLOSURE_MAX = 24,
};

/**
 * DOC: Result values
 *
 * Fatal errors--mostly bug traps or running out of memory--cause the
 * program to exit immediately after printing an error message, so they
 * don't have any return values enumerated.  The following are for
 * runtime (ie. post-parsing) errors caused by user, system errors that
 * are not considered fatal, or exceptions intentionally raised by the
 * user.  They will eventually trickle their way back into the VM's
 * main loop, which will decide what to do next.
 *
 * For functions that must return a Object (which is like half of
 * them), return ErrorVar if there is an error.  (I'm trying to reduce
 * the number of points where NULL could be returned as an error, since
 * there are so many instances where a NULL result should not cause an
 * exception.)
 *
 * If an API function returns an enum result_t without documenting the return
 * value, assume the only two possible returns are RES_OK or RES_ERROR.
 * Functions which return an error without raising an exception MUST return
 * RES_ERROR_NORAISE or one of its rarer counterparts as documented below,
 * and it must document that in the description.
 *
 * @RES_OK:             Success
 * @RES_EXCEPTION:      User raised an exception
 * @RES_RETURN:         Return from function or script.  Used only by VM
 * @RES_YIELD:          Return from a generator.  Used only by VM
 * @RES_ERROR:          Marklar error. Sometimes I plan ahead and think things
 *                      through.  Other times I type away YOLO-like and say "I
 *                      should return an error code here but I haven't defined
 *                      any yet, so I'll just return my trusty old -1 for now
 *                      and change it later." Don't judge, you KNOW you do it
 *                      too.  Anyway, it's "later" now, and I can't be bothered
 *                      to track down all those -1s.
 * @RES_ERROR_NORAISE:  Function encountered specifically an error which has not
 *                      resulted in a raised exception; caller must decide
 *                      whether to raise the exception or not.  This error is
 *                      intended so that callers know exactly what kind of error
 *                      has occurred one level down in function scope (due to
 *                      that function's documentation); do not use it for other
 *                      unknown errors downfield, where you would have to check
 *                      err_occurred() to find out the error.
 *
 * Some rarely used ones... alternatives to RES_ERROR_NORAISE, where a more
 * detailed description of the error may be needed.  Functions which return
 * these MUST document so clearly.
 *
 * @RES_EPERMIT:        Permission denied. Used only for a small set of
 *                      functions.
 */
enum result_t {
        RES_OK = 0,
        RES_EXCEPTION = 1,
        RES_RETURN = 2,
        RES_YIELD = 3,
        RES_ERROR = -1,
        RES_ERROR_NORAISE = -2,
        RES_EPERMIT = -3,
};

/**
 * enum errhandler_t - What to do if there's an error?
 * @ERRH_RETURN:    Return an error value but do not throw an exception
 * @ERRH_EXCEPTION: Return an error value AND throw an exception
 * @ERRH_STRICT:    Function-specific use
 *
 * This is an argument to some functions.  Use it sparingly.  It so
 * happens that in some small instances, it's just easier to let the
 * caller tell us whether we should suppress errors or not.  But more
 * commonly, the called function should just raise an exception and not
 * use this enum.
 */
enum errhandler_t {
        ERRH_RETURN = 1,
        ERRH_EXCEPTION,
        ERRH_STRICT,
};

/*
 * Enumeration of indices into gbl.strconsts.
 *
 * Most of these are one-word names of function arguments, so we can
 * embed them in the enum, for easy macro wrapping.
 *
 * Warning!! Any update here needs a corresponding update to
 * initialize_string_consts().
 *
 * FIXME: Re: above warning: This needs to be auto-generated from a
 * single source to remove an oops-I-forgot-to-update-this hazard.
 */
enum evc_strconst_t {
        /* enum after STRCONST_IDX_ is same as string */
        STRCONST_IDX_byteorder = 0,
        STRCONST_IDX_encoding,
        STRCONST_IDX_end,
        STRCONST_IDX_file,
        STRCONST_IDX_imag,
        STRCONST_IDX_keepends,
        STRCONST_IDX_maxsplit,
        STRCONST_IDX_real,
        STRCONST_IDX_sep,
        STRCONST_IDX_sorted,
        STRCONST_IDX_tabsize,
        STRCONST_IDX__sys,
        STRCONST_IDX_import_path,
        STRCONST_IDX_breadcrumbs,
        STRCONST_IDX_addr,
        STRCONST_IDX_flags,
        STRCONST_IDX__priv,
        STRCONST_IDX_closefd,
        STRCONST_IDX_buffering,
        STRCONST_IDX_null,
        STRCONST_IDX__,
        STRCONST_IDX_get,
        STRCONST_IDX_set,
        STRCONST_IDX___str__,
        STRCONST_IDX___init__,
        STRCONST_IDX_read,
        STRCONST_IDX_write,
        STRCONST_IDX_socket,
        STRCONST_IDX_close,
        STRCONST_IDX___optarg__,
        STRCONST_IDX___kwarg__,
        STRCONST_IDX_tell,
        STRCONST_IDX_seek,
        STRCONST_IDX_call_trace,

        /* enum after STRCONST_IDX_ is not same as string */
        STRCONST_IDX_spc,
        STRCONST_IDX_mpty,
        STRCONST_IDX_wtspc,
        STRCONST_IDX_locked_array_str,
        STRCONST_IDX_locked_dict_str,
        STRCONST_IDX_nomsg,
        STRCONST_IDX_emptyset,
        STRCONST_IDX_dot_evc,
        N_STRCONST,
};

/*
 * M(odule )N(ame )S(pace) - dictionaries which may or may not get
 * initialized depending whether or not the program ever uses it.  The
 * keys could just be in gbl.strconsts[], but I don't even want to use
 * these if user code will not use them.
 */
enum gbl_mns_t {
        MNS_SOCKET = 0,
        MNS_INSNAME,
        MNS_CODEC,
        N_MNS,
};

/* indices into gbl.classes */
enum gbl_class_idx_t {
        GBL_CLASS_IOBASE,
        GBL_CLASS_RAWFILE,
        GBL_CLASS_BINFILE,
        GBL_CLASS_TXTFILE,
        N_GBL_CLASSES,
};

/* @mode arg to filevar_new */
enum {
        FMODE_BINARY    = 0x01,
        FMODE_READ      = 0x02,
        FMODE_WRITE     = 0x04,
        FMODE_PROTECT   = 0x08, /* "don't truly close on 'close'" */
};

/*
 * Text and file codecs, enumerations for
 * the "encoding" arg to a number of builtin functions
 * where "ascii" or "ascii_us", etc, would become
 * CODEC_ASCII
 */
enum {
        CODEC_UTF8 = 0,
        CODEC_ASCII,
        CODEC_LATIN1,
        /*
         * TODO: binary file codecs, like aiff, wav, bmp...
         *       Will be useful for floats data type.
         */
        N_CODEC,

        CODEC_OPEN_DEFAULT = CODEC_UTF8,
        CODEC_STRING_DEFAULT = CODEC_UTF8,
};

/* Floats encoding, @enc arg to floatsvar_from_bytes */
enum floats_enc_t {
        FLOATS_BINARY64, FLOATS_BINARY32,
        FLOATS_UINT64, FLOATS_UINT32, FLOATS_UINT16, FLOATS_UINT8,
        FLOATS_INT64, FLOATS_INT32, FLOATS_INT16, FLOATS_INT8
};


/*
 * Magic numbers for built-in modules to sanity-check the results
 * of dict_get_priv()
 */
enum {
        DICT_MAGIC_FILE = 'F' << 24 | 'I' << 16 | 'L' << 8 | 'E',
        DICT_MAGIC_FILE_WRAPPER
                        = 'F' << 24 | 'W' << 16 | 'R' << 8 | 'P',
        DICT_MAGIC_SOCK = 'S' << 24 | 'O' << 16 | 'C' << 8 | 'K',
};

#endif /* EVILCANDY_EVCENUMS_H */
