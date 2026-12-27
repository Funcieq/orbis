#ifndef ORBIS_ELF_H
#define ORBIS_ELF_H

#include <stdint.h>

int orbis_elf_validate(const void *data, uint64_t size);
uint64_t orbis_elf_entry(const void *data, uint64_t size);
int orbis_elf_load(const void *data, uint64_t size, uint64_t *out_entry);

#endif /* ORBIS_ELF_H */
