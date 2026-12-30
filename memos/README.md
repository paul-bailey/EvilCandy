# EvilCandy Memos

The `drafts` directory contain ADR-like memos.
These are editable and removable.

The `published` directory contains frozen memos.  DO NOT edit these,
even for typos.  Instead they may only be superceded by later memos.

## Owner of `published` Directory:

Paul Bailey
- email (which hasn't been checked in years): <roscidcup@falstaffandme.com>
- website: <https://falstaffandme.com>

## How to Write Memos

`template.md` is a template example of a "proposal"-type memo.  The header
material up to and including **Abstract** are mandatory.  The remaining sections
are optional, depending on the type of memo.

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

