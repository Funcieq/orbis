#include <stddef.h>

#include "elf.h"
#include "pmm.h"
#include "vmm.h"

#define ELF_MAGIC      0x464C457Fu /* "\x7FELF" little-endian */
#define ELFCLASS64     2
#define ELFDATA2LSB    1
#define ET_EXEC        2
#define ET_DYN         3
#define EM_X86_64      62
#define PT_LOAD        1
#define USER_ADDR_MAX  0x0000800000000000ULL

typedef struct Elf64Ehdr {
    uint8_t e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} __attribute__((packed)) Elf64Ehdr;

typedef struct Elf64Phdr {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} __attribute__((packed)) Elf64Phdr;

int orbis_elf_validate(const void *data, uint64_t size) {
    if (!data || size < sizeof(Elf64Ehdr)) {
        return 0;
    }
    const Elf64Ehdr *eh = (const Elf64Ehdr *)data;
    uint32_t magic = *(const uint32_t *)&eh->e_ident[0];
    if (magic != ELF_MAGIC) {
        return 0;
    }
    if (eh->e_ident[4] != ELFCLASS64 || eh->e_ident[5] != ELFDATA2LSB) {
        return 0;
    }
    if ((eh->e_type != ET_EXEC && eh->e_type != ET_DYN) || eh->e_machine != EM_X86_64) {
        return 0;
    }
    if (eh->e_phoff + (uint64_t)eh->e_phnum * eh->e_phentsize > size) {
        return 0;
    }
    return 1;
}

uint64_t orbis_elf_entry(const void *data, uint64_t size) {
    if (!orbis_elf_validate(data, size)) {
        return 0;
    }
    const Elf64Ehdr *eh = (const Elf64Ehdr *)data;
    return eh->e_entry;
}

static void zero_mem(uint8_t *dst, uint64_t n) {
    for (uint64_t i = 0; i < n; i++) {
        dst[i] = 0;
    }
}

int orbis_elf_load_in(uint64_t cr3_phys, const void *data, uint64_t size, uint64_t *out_entry) {
    if (!orbis_elf_validate(data, size) || !out_entry || cr3_phys == 0) {
        return 0;
    }
    const uint8_t *bytes = (const uint8_t *)data;
    const Elf64Ehdr *eh = (const Elf64Ehdr *)bytes;

    for (uint16_t i = 0; i < eh->e_phnum; i++) {
        const Elf64Phdr *ph = (const Elf64Phdr *)(bytes + eh->e_phoff + (uint64_t)i * eh->e_phentsize);
        if (ph->p_type != PT_LOAD || ph->p_memsz == 0) {
            continue;
        }
        if (ph->p_offset + ph->p_filesz > size) {
            return 0;
        }
        if (ph->p_vaddr >= USER_ADDR_MAX || ph->p_vaddr + ph->p_memsz > USER_ADDR_MAX) {
            return 0;
        }

        uint64_t page_start = ph->p_vaddr & ~(ORBIS_PAGE_SIZE - 1);
        uint64_t page_end = (ph->p_vaddr + ph->p_memsz + ORBIS_PAGE_SIZE - 1) & ~(ORBIS_PAGE_SIZE - 1);

        for (uint64_t va = page_start; va < page_end; va += ORBIS_PAGE_SIZE) {
            uint64_t phys = orbis_vmm_virt_to_phys_in(cr3_phys, va);
            if (phys == 0) {
                phys = orbis_pmm_alloc_page();
                if (phys == 0) {
                    return 0;
                }
                if (!orbis_vmm_map_in(cr3_phys, va, phys, ORBIS_VMM_USER | ORBIS_VMM_WRITE)) {
                    orbis_pmm_free_page(phys);
                    return 0;
                }
                zero_mem((uint8_t *)(phys + orbis_pmm_hhdm_offset()), ORBIS_PAGE_SIZE);
            }
        }

        /* Copy segment file bytes into the mapped user pages via HHDM. */
        for (uint64_t off = 0; off < ph->p_filesz; off++) {
            uint64_t va = ph->p_vaddr + off;
            uint64_t phys = orbis_vmm_virt_to_phys_in(cr3_phys, va);
            if (phys == 0) {
                return 0;
            }
            uint8_t *dst = (uint8_t *)(phys + orbis_pmm_hhdm_offset());
            *dst = bytes[ph->p_offset + off];
        }
    }

    *out_entry = eh->e_entry;
    return 1;
}

int orbis_elf_load(const void *data, uint64_t size, uint64_t *out_entry) {
    return orbis_elf_load_in(orbis_vmm_cr3(), data, size, out_entry);
}

void orbis_elf_unload(const void *data, uint64_t size) {
    if (!orbis_elf_validate(data, size)) {
        return;
    }
    const uint8_t *bytes = (const uint8_t *)data;
    const Elf64Ehdr *eh = (const Elf64Ehdr *)bytes;

    for (uint16_t i = 0; i < eh->e_phnum; i++) {
        const Elf64Phdr *ph = (const Elf64Phdr *)(bytes + eh->e_phoff + (uint64_t)i * eh->e_phentsize);
        if (ph->p_type != PT_LOAD || ph->p_memsz == 0) {
            continue;
        }
        if (ph->p_vaddr >= USER_ADDR_MAX || ph->p_vaddr + ph->p_memsz > USER_ADDR_MAX) {
            continue;
        }

        uint64_t page_start = ph->p_vaddr & ~(ORBIS_PAGE_SIZE - 1);
        uint64_t page_end = (ph->p_vaddr + ph->p_memsz + ORBIS_PAGE_SIZE - 1) & ~(ORBIS_PAGE_SIZE - 1);

        for (uint64_t va = page_start; va < page_end; va += ORBIS_PAGE_SIZE) {
            uint64_t phys = orbis_vmm_virt_to_phys(va);
            if (phys != 0) {
                orbis_vmm_unmap(va);
                orbis_pmm_free_page(phys);
            }
        }
    }
}
