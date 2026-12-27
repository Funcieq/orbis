#include <stddef.h>

#include "io.h"
#include "pmm.h"

static uint8_t *pmm_bitmap = NULL;
static uint64_t pmm_total_pages = 0;
static uint64_t pmm_free_pages = 0;
static uint64_t pmm_usable_bytes = 0;
static uint64_t pmm_hhdm = 0;
static uint64_t pmm_last_hint = 0;

static inline void bitmap_set(uint64_t page) {
    pmm_bitmap[page / 8] |= (uint8_t)(1u << (page % 8));
}

static inline void bitmap_clear(uint64_t page) {
    pmm_bitmap[page / 8] &= (uint8_t)~(1u << (page % 8));
}

static inline int bitmap_test(uint64_t page) {
    return (pmm_bitmap[page / 8] & (uint8_t)(1u << (page % 8))) != 0;
}

static inline uint64_t align_up_page(uint64_t addr) {
    return (addr + ORBIS_PAGE_SIZE - 1) & ~(ORBIS_PAGE_SIZE - 1);
}

static inline uint64_t align_down_page(uint64_t addr) {
    return addr & ~(ORBIS_PAGE_SIZE - 1);
}

void orbis_pmm_init(const struct limine_memmap_response *memmap, uint64_t hhdm_offset) {
    if (!memmap || memmap->entry_count == 0) {
        orbis_panic("Limine memory map missing");
    }

    pmm_hhdm = hhdm_offset;
    uint64_t highest_addr = 0;
    pmm_usable_bytes = 0;

    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        const struct limine_memmap_entry *e = memmap->entries[i];
        if (e->type == LIMINE_MEMMAP_USABLE) {
            uint64_t end = e->base + e->length;
            if (end > highest_addr) {
                highest_addr = end;
            }
            pmm_usable_bytes += e->length;
        }
    }

    pmm_total_pages = highest_addr / ORBIS_PAGE_SIZE;
    uint64_t bitmap_bytes = (pmm_total_pages + 7) / 8;
    uint64_t bitmap_pages = align_up_page(bitmap_bytes) / ORBIS_PAGE_SIZE;
    uint64_t bitmap_phys = 0;

    /* Find a usable region large enough to hold the frame bitmap. */
    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        const struct limine_memmap_entry *e = memmap->entries[i];
        if (e->type == LIMINE_MEMMAP_USABLE && e->length >= bitmap_pages * ORBIS_PAGE_SIZE) {
            bitmap_phys = align_up_page(e->base);
            if (bitmap_phys + bitmap_pages * ORBIS_PAGE_SIZE <= e->base + e->length) {
                break;
            }
            bitmap_phys = 0;
        }
    }

    if (bitmap_phys == 0) {
        orbis_panic("no usable region for PMM bitmap");
    }

    pmm_bitmap = (uint8_t *)(bitmap_phys + pmm_hhdm);

    /* Mark every page as used initially. */
    for (uint64_t i = 0; i < bitmap_bytes; i++) {
        pmm_bitmap[i] = 0xFF;
    }
    pmm_free_pages = 0;

    /* Free all usable regions. */
    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        const struct limine_memmap_entry *e = memmap->entries[i];
        if (e->type != LIMINE_MEMMAP_USABLE) {
            continue;
        }
        uint64_t start = align_up_page(e->base) / ORBIS_PAGE_SIZE;
        uint64_t end = align_down_page(e->base + e->length) / ORBIS_PAGE_SIZE;
        for (uint64_t p = start; p < end && p < pmm_total_pages; p++) {
            if (bitmap_test(p)) {
                bitmap_clear(p);
                pmm_free_pages++;
            }
        }
    }

    /* Keep frame 0 reserved (null pointer guard). */
    if (pmm_total_pages > 0 && !bitmap_test(0)) {
        bitmap_set(0);
        pmm_free_pages--;
    }

    /* Reserve the pages occupied by the bitmap itself. */
    uint64_t bm_start = bitmap_phys / ORBIS_PAGE_SIZE;
    for (uint64_t p = bm_start; p < bm_start + bitmap_pages && p < pmm_total_pages; p++) {
        if (!bitmap_test(p)) {
            bitmap_set(p);
            pmm_free_pages--;
        }
    }
}

uint64_t orbis_pmm_alloc_page(void) {
    return orbis_pmm_alloc_pages(1);
}

uint64_t orbis_pmm_alloc_pages(uint64_t count) {
    if (!pmm_bitmap || count == 0 || pmm_free_pages < count) {
        return 0;
    }
    uint64_t run = 0;
    uint64_t start = 0;
    for (uint64_t p = 1; p < pmm_total_pages; p++) {
        if (!bitmap_test(p)) {
            if (run == 0) {
                start = p;
            }
            run++;
            if (run == count) {
                for (uint64_t k = 0; k < count; k++) {
                    bitmap_set(start + k);
                }
                pmm_free_pages -= count;
                pmm_last_hint = (start + count) % pmm_total_pages;
                return start * ORBIS_PAGE_SIZE;
            }
        } else {
            run = 0;
        }
    }
    return 0;
}

void orbis_pmm_free_page(uint64_t phys) {
    if (!pmm_bitmap || phys == 0 || (phys % ORBIS_PAGE_SIZE) != 0) {
        return;
    }
    uint64_t p = phys / ORBIS_PAGE_SIZE;
    if (p >= pmm_total_pages) {
        return;
    }
    if (bitmap_test(p)) {
        bitmap_clear(p);
        pmm_free_pages++;
        if (p < pmm_last_hint) {
            pmm_last_hint = p;
        }
    }
}

uint64_t orbis_pmm_total_bytes(void) {
    return pmm_usable_bytes;
}

uint64_t orbis_pmm_free_bytes(void) {
    return pmm_free_pages * ORBIS_PAGE_SIZE;
}

uint64_t orbis_pmm_used_bytes(void) {
    uint64_t free_b = orbis_pmm_free_bytes();
    return (pmm_usable_bytes > free_b) ? (pmm_usable_bytes - free_b) : 0;
}

uint64_t orbis_pmm_hhdm_offset(void) {
    return pmm_hhdm;
}
