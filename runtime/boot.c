#include <stddef.h>

#include "ata.h"
#include "fb.h"
#include "gc.h"
#include "interrupts.h"
#include "io.h"
#include "limine.h"
#include "pci.h"
#include "pmm.h"
#include "ramfs.h"
#include "rtc.h"
#include "sched.h"
#include "smp.h"
#include "vmm.h"

__attribute__((used, section(".limine_requests")))
static volatile LIMINE_BASE_REVISION(3);

__attribute__((used, section(".limine_requests")))
static volatile struct limine_framebuffer_request fb_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST_ID,
    .revision = 0,
    .response = NULL,
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_hhdm_request hhdm_request = {
    .id = LIMINE_HHDM_REQUEST_ID,
    .revision = 0,
    .response = NULL,
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_memmap_request memmap_request = {
    .id = LIMINE_MEMMAP_REQUEST_ID,
    .revision = 0,
    .response = NULL,
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_module_request module_request = {
    .id = LIMINE_MODULE_REQUEST_ID,
    .revision = 0,
    .response = NULL,
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_mp_request mp_request = {
    .id = LIMINE_MP_REQUEST_ID,
    .revision = 0,
    .response = NULL,
    .flags = 0,
};

uint64_t orbis_mod_count(void) {
    if (!module_request.response) {
        return 0;
    }
    return module_request.response->module_count;
}

void *orbis_mod_addr(uint64_t idx) {
    if (!module_request.response || idx >= module_request.response->module_count) {
        return NULL;
    }
    return module_request.response->modules[idx]->address;
}

uint64_t orbis_mod_size(uint64_t idx) {
    if (!module_request.response || idx >= module_request.response->module_count) {
        return 0;
    }
    return module_request.response->modules[idx]->size;
}

__attribute__((used, section(".limine_requests_start")))
static volatile LIMINE_REQUESTS_START_MARKER;

__attribute__((used, section(".limine_requests_end")))
static volatile LIMINE_REQUESTS_END_MARKER;

extern void kmain(void);

void _start(void) {
    orbis_serial_init();
    orbis_interrupts_init();

    if (!LIMINE_BASE_REVISION_SUPPORTED) {
        orbis_panic("unsupported Limine base revision");
    }

    if (fb_request.response && fb_request.response->framebuffer_count > 0) {
        orbis_fb_init(fb_request.response->framebuffers[0]);
    }

    if (!hhdm_request.response) {
        orbis_panic("Limine HHDM response missing");
    }
    orbis_pmm_init(memmap_request.response, hhdm_request.response->offset);
    orbis_vmm_init();

    orbis_gc_init();
    orbis_sched_init();
    orbis_smp_init(mp_request.response);
    orbis_fs_init();
    orbis_pci_init();
    orbis_ata_init();
    __asm__ volatile ("sti");
    kmain();
    orbis_halt();
}
