#include "gc.h"
#include "io.h"
#include "limine.h"

__attribute__((used, section(".limine_requests")))
static volatile LIMINE_BASE_REVISION(3);

__attribute__((used, section(".limine_requests_start")))
static volatile LIMINE_REQUESTS_START_MARKER;

__attribute__((used, section(".limine_requests_end")))
static volatile LIMINE_REQUESTS_END_MARKER;

extern void kmain(void);

void _start(void) {
    orbis_serial_init();

    if (!LIMINE_BASE_REVISION_SUPPORTED) {
        orbis_panic("unsupported Limine base revision");
    }

    orbis_gc_init();
    kmain();
    orbis_halt();
}
