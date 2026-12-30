#ifndef EVC_INTERNAL_INSTRUCTION_NAME_H
#define EVC_INTERNAL_INSTRUCTION_NAME_H

#include <evilcandy/typedefs.h>
#include <evilcandy/enums.h>

/* instruction_name.c */
extern const char *instruction_name(int opcode);
extern enum result_t instruction_from_key(Object *key, int *instr);

#endif /* EVC_INTERNAL_INSTRUCTION_NAME_H */
