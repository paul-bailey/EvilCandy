# AGENTS.md

## Information About This Project

This source tree is for a programming language interpreter `evilcandy`,
styled as EvilCandy.

`source_tree_layout.txt` is a brief description of how I laid out
this source tree.  The primary purpose is to build the program `evilcandy`.

An expression of the form "EVCMEM NNN", e.g. "EVCMEM 012", refers to a
memo (usually a quasi-ADR) in `memos/published/`.  These files are named
after the pattern `<memo-number>-<bried_title>.md`.  Thus EVCMEM 001
refers to `memos/published/001-c_coding_style.md`.

The interpreter's documentation in `Documentation/tutorial/` is incomplete,
but what has so far been written ought to be correct.  `Documentation/langref/`
and `Documentation/libref/` are placeholders; whatever content they contain
should be ignored.  Demo programs are in `demos/`, and they may use additional
language features not yet documented in `Documentation/`.

C comments which make an external reference with `#` followed by a number,
for example `/* see #87 */` refer to a Github issue.

## Rules

> This project is both a hobby and a tool for personal education.
> The primary purpose of AI in this project should be for review, troubleshooting,
> and suggestions; it is not for code generation.

### Code Generation

1. **Number One Rule**: Do not directly edit any files in `src/`, `inc/`,
   `programs/`, `tools/`, `memos/published/`, `Documentation/`, `tests/c/`, or
   `lib/`, or any of their subdirectories.  If an edit is requested, write a
   patch file instead and place it in this repository's root directory.  Give
   the patch file a descriptive name such as `ai-<short-topic>.patch`.

2. A chat request may overrule rule 1 for the following cases: files in `programs/`
   other than `evilcandy.c`, files in `tests/c/`, and files in `inc/tests/`.
   The chat user would have to clearly state that it is okay to edit the file in
   question directly.

3. If a file is not protected by rule 1 but it is versioned and contains
   uncommitted changes, apply rule 1 to those as well, unless the chat requests
   direct editing.

4. Generating new regression tests in `tests/regress-<name>.sh` upon request is
   permitted, but follow rule 3 regarding editing Makefile.am.

5. The unversioned directory `etc/ai_texts/` may always be edited by AI.  However,
   the practice of exporting old chats to this directory is deprecated, because
   most of the ideas discussed and put in that directory have fallen out of date.

6. If generating a patch or writing/editing a file, consider the C style
   guidelines in `memos/published/001-c_coding_style.md`.

### EVCMEM Generation and Review

As can be deduced from above, `memos/drafts/` is not proteced from AI
generation, aside from the case of editing an existing file with uncommitted
changes.  When generating or editing one of these drafts, follow the additional
rules.

1. `memos/README.md` contains some rules about writing EVCMEM.  `memos/template.md`
   is an example EVCMEM.

2. Leave the heading entries (Type, Status, Author, etc.) blank.  It is up to
   the human to decide that.

3. If there are multiple sections, number them.  Every level is a section,
   so for example the first subsection is numbered "4.1", not "4.a".

When reviewing an EVCMEM:

4. When reviewing an EVCMEM draft, do not consider the header information for
   memos that are still in `memos/drafts/`.

5. When reviewing changes made to an EVCMEM in `memos/published`, make sure the
   minimum required header fields are filled in, as per `memos/README.md`  Also
   consider the following:

   - If the uncommitted changes involve moving the file from `drafts/` to
     `published/`, then this is likely a final review before publishing it.
     Be far less lenient about clerical errors or unclear language.  Check
     that the file name has the proper `<number>-<title>.md` format, that the
     number is next in sequence in the directory, and that the number in the
     file name matches the number following EVCMEM in the file's top heading
     line.

   - If changes were made to an existing file in the `memos/published/`
     directory, only the heading information at the top of the file may be
     changed.  Among these, "Author", "Date", and "Type" may not be edited.
     "Status" may be changed, and a "Superseded by" or "Updated by" entry may
     be added.  None of the body may be changed.  Flag violations of this as
     priority issues.

### Working With GitHub

1. Do not write or edit a GitHub issue.  If requested to do so, write a markdown
   file and put it in the repo root directory, containing the body of the message
   to put in the issue.  If it is a new issue, make the title heading (single `#`
   in Markdown) be the title of the issue.  It will be up to the human user to
   create the GitHub issue and decide whether the generated document is correct.

### Other Rules

1. Ignored build artifacts may be created temporarily as needed for
   configure/build/test work, but should not be included in generated
   patch files unless I explicitly ask for that.

2. During review, disregard the following files, unless specifically requested
   to review them: any file in `nonversion/`; any file in the repository root
   with an extension `.evc`, as these are usually my own temporary scratch files;
   any file in `etc/ai_texts/`.

3. During review, do not raise an issue if a change contradicts an EVCMEM
   unless requested to check the code against the memo.  `Documentation/tutorial/`,
   not EVCMEM, specifies the *current* code behavior.

4. During review, do not use EVCMEM 001 to check the style for any code that is
   already committed to version control.

5. During a review, if `inc/evilcandy/` has changed, do not raise an issue just
   because the API has been modified.  Although `source_tree_layout.txt` refers to
   it as a public API, it is currently only used by this source tree.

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

