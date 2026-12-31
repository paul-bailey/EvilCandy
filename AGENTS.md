# AGENTS.md

Disclaimer to humans: This file is for the convenience of codex in my
source tree only.  I do not know how meaningful this file will be on
someone else's computer.

## Rules

This source tree is still a hobby, not a product.  So I want to be the
primary generator of source code.  I may ask for things like unit tests
from time to time, but my **main** use for AI is for code review,
debugging, and suggestions.  The following rules apply for AI agents:

1. For source changes, leave the working tree as it was except for the
   generated patch file.  Put patch files in the repository root unless I
   specify otherwise, and use a descriptive name such as `ai-<short-topic>.patch`.

2. Ignored build artifacts may be created temporarily as needed for
   configure/build/test work, but should not be included in generated
   patch files unless I explicitly ask for that.

3. Prefer review, debugging, and suggestions unless I explicitly ask for
   an implementation.  If I do ask for an implementation, provide it as a
   patch file.

4. When asked to generate a document such as a markdown or text file and
   I did not specify a directory, the default output directory is
   `etc/ai_texts`.  If this directory does not exist you may create it.

5. Disregard the following files, unless specifically asked to review/edit
   them: any file in `nonversion/`; any file in the repository root with
   an extension `.evc` (as these are usually my own temporary scratch files).

6. If reviewing code changes against documentation, disregard the
   subdirectory `Documentation/langref`, as those files have fallen out
   of date.  You may use `Documentation/tutorial`, however.
   `Documentation/tutorial` is incomplete (your recommended outline
   is in `etc/ai_texts/completion_outline.rst`), but what *is* there
   should be accurate.  If a change to my code contradicts it, I would
   like to know, so I can either change my code back or change the
   documentation.

7. The files I keep in `etc/ai_texts` are there for guidance, not for
   strict documentation. They also serve as a reference I can cite to
   provide context for an AI chat or review.  Therefore these files are
   allowed to fall out of date.

8. During reviews, there is no need to use `c_coding_style` to check the
   style for any code that is already committed to version control.

## Temporary unit tests

This source tree is an interpreter for a programming language called
EvilCandy.  If you need to write some tests in EvilCandy, since the
documentation is still incomplete, the folder `demos` contains examples
of scripts written in EvilCandy.  They should run correctly; if they
don't, then either these scripts or my C code has a bug.

## Source Tree Layout

`source_tree_layout.txt` is a brief description of how I laid out
this source tree.

Even though this file refers to `inc/evilcandy/` as "Public API headers",
EvilCandy is in a state of too rapid development for me to actually
support a stable C API right now.  So do not flag changes to `inc/evilcandy/`
as a priority issue if the only problem is that the change could break
compatibility with existing out-of-tree source code.

## What to do if Makefile or ./configure are not present

The git repository for this source tree does not include the top-level
Makefile, Makefile.in, or ./configure.  If this is a clean checkout,
prepare the source tree with:

```
autoreconf -i
./configure --prefix=$HOME
```

## Test programs

The `make tests` target builds the following:

* `programs/unit_tests`: A suite of hard-coded tests.
* `programs/fuzzer`: Fuzzer for code that should pass tokenizer but fail syntax.
* `programs/rtfuzzer`: Fuzzer for code that should pass syntax but fail runtime.

Before running `programs/fuzzer` or `programs/rtfuzzer`, keep in mind
that these are very slow, since they fork to a child process for every
iteration of the fuzz test.  You can reduce the number of iterations
with the `-n COUNT` option.  (Both fuzzers also have a `--help` option.)
A count of only a thousand will last a few seconds.

The other tests—`programs/unit_tests` and the scripts in `tests/`—can be
run with `make check`.

## Memory management in this source tree

When looking for memory leaks and other related bugs, consider
the following:

* `src/ewrappers.c` contains functions that wrap almost all of my
  calls to functions like `malloc`, `free`, `realloc`, and `calloc`.
  (There are some exceptions, such as in `src/readline.c`).  So
  look for these as well as just direct standard-library calls.

* Objects, pointers of type `Object *`, are memory-managed through
  a reference counter, similar to Python (although I do not know
  if the ownership convention is identical to Python's).  The
  function-like macro `VAR_INCR_REF()` produces a reference to an
  object, and the function-like macro `VAR_DECR_REF()` consumes a
  reference to the object.

## Additional Information Agents May Find Useful

### C Comment Reference Conventions

To reduce comment bloat and misrepeated information, comments sometimes
abbreviate themselves by simply referring to an external source.  Two
conventions in particular are beginning to take shape:

- When refering to a **Github issue**, C comments use `#` followed by the issue
  number, e.g.

  ```c
  /* FIXME: See issue #87 */
  ```

- When refering to a **EVCMEM** (a published memo in `memos/published`), C
  comments use `EVCMEM` followed by the memo number, and optionally a section
  number, e.g.

  ```c
  /* Rationale: see EVCMEM 051 1.2 */
  ```

