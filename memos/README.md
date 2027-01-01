# EvilCandy Memos

The `drafts` directory contain ADR-like memos.
These are editable and removable.

The `published` directory contains frozen memos.

## The `published` Directory:

### Current Owner

Paul Bailey
- email (which hasn't been checked in years): <roscidcup@falstaffandme.com>
- website: <https://falstaffandme.com>

### What Is Editable in a Published Memo?

After a memo has been numbered and moved to `published`, the following edits
may occur afterward:

- The header's `Status:` entry may change.
- If another memo supersedes it, a `Superseded by:` entry may be added to the
  header.

ALL OTHER EDITS, INCLUDING TYPO FIXES, ARE NOT ALLOWED.

## How to Write Memos

`template.md` is a template example of a "proposal"-type memo.  A header
is mandatory.  If a memo is large enough to contain multiple sections, an
Abstract section at the top is mandatory.

The header must contain the following minimum fields:
- Type
- Status
- Date
- Author

The header must also contain the following fields if they are applicable:
- Supersedes
- Superseded by

The following two rules about style may seem to contradict each other, but
try to follow them anyway:

1. Be precise in your language.  Be wary of using casual language which
   happens to be overloaded by matching technical jargon.
2. Write in English, not IEEE-ese.

### Dos and Don'ts, Based on Type of Memo

Architecture:
* DO write a memo for a proposed major architectural change.
* DO NOT write a memo for a bug that needs to be fixed or any architectural
  change which is better suited for a Github issue.

Documentation:
* DO write a memo for a **proposed** feature/language/UI change.
* DO NOT write a memo for an **existing** feature/language/UI, since this
  ought to go in Documentation instead.

Internal Policy:
* DO write a memo for a proposed policy, for example how to handle certain
  return values, C programming style, etc.
* DO NOT write a memo for such a policy if the policy is trivial or can
  sufficiently be documented in a C comment.
* DO NOT write a memo for such a policy as a substitute for a Github issue.

Internal Information:
* DO write a memo if subsystems in the program become cumbersome to identify
  without a standard jargon.  For example, how a C comment shoudl distinguish
  between a C function, an EvilCandy function, and a C function which implements
  a built-in EvilCandy function, etc.
* DO NOT write a memo to create a jargon dictionary if there are only a few
  terms.  It would be better to write separate memos for each individual terms.

