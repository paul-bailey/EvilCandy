#ifndef EVILCANDY_ASSEMBLE_H
#define EVILCANDY_ASSEMBLE_H

#include <evilcandy/typedefs.h>
#include <stdio.h>
#include <stdbool.h>

/* assemble_branch.c */
extern Object *assemble(const char *filename,
                        FILE *fp, Object *localdict);
extern Object *assemble_string(const char *str, bool eval_only);
extern void install_assembler(Object *(*assy)(const char *, FILE *, Object *),
                              Object *(*assy_str)(const char *, bool));

/* assembler.c - these are the defaults until new version is fully integrated */
extern Object *assemble_a(const char *filename,
                          FILE *fp, Object *localdict);
extern Object *assemble_string_a(const char *str, bool eval_only);

/* parser/assemble.c - these must be installed with install_assembler() */
extern Object *assemble_b(const char *filename,
                          FILE *fp, Object *localdict);
extern Object *assemble_string_b(const char *str, bool eval_only);


#endif /* EVILCANDY_ASSEMBLE_H */
