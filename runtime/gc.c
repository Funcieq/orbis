#include "gc.h"

#ifdef ORBIS_HOST_TEST
#include <stdio.h>
#include <stdlib.h>

static void gc_abort(const char *msg) {
    fprintf(stderr, "GC PANIC: %s\n", msg);
    abort();
}

static uint64_t gc_irq_save(void) { return 0; }
static void gc_irq_restore(uint64_t flags) { (void)flags; }
#else
#include "io.h"
#include "pmm.h"

static void gc_abort(const char *msg) {
    orbis_panic(msg);
}

static uint64_t gc_irq_save(void) {
    uint64_t rflags;
    __asm__ volatile ("pushfq; popq %0; cli" : "=r"(rflags) : : "memory");
    return rflags;
}

static void gc_irq_restore(uint64_t rflags) {
    if (rflags & (1ULL << 9)) {
        __asm__ volatile ("sti" : : : "memory");
    }
}
#endif

#define GC_FLAG_MARKED        1ULL
#define GC_FLAG_ARRAY_GC      2ULL
#define GC_CHUNK_PAGES        64ULL                  /* 256 KiB per PMM chunk */
#define GC_PAGE_SIZE          4096ULL
#define GC_DEFAULT_CHUNK_SIZE (GC_CHUNK_PAGES * GC_PAGE_SIZE)
#define GC_INITIAL_THRESHOLD  (64ULL * 1024ULL)      /* Trigger automatic GC at 64 KiB */

typedef struct GcChunk {
    struct GcChunk *next;
    uint64_t capacity;
    uint64_t used;
} GcChunk;

GcFrame *orbis_gc_top = NULL;

static GcChunk *gc_chunks = NULL;
static GcHeader *gc_objects = NULL;
static GcHeader *gc_free_list = NULL;
static uint64_t gc_live = 0;
static uint64_t gc_heap_total = 0;
static uint64_t gc_threshold = GC_INITIAL_THRESHOLD;
static uint64_t gc_collections = 0;

static uint64_t align_up16(uint64_t n) {
    return (n + 15ULL) & ~15ULL;
}

static void zero_bytes(void *ptr, size_t n) {
    uint8_t *p = (uint8_t *)ptr;
    for (size_t i = 0; i < n; i++) {
        p[i] = 0;
    }
}

static GcChunk *alloc_chunk(uint64_t min_bytes) {
    uint64_t needed = sizeof(GcChunk) + min_bytes;
    uint64_t pages = (needed + GC_PAGE_SIZE - 1) / GC_PAGE_SIZE;
    if (pages < GC_CHUNK_PAGES) {
        pages = GC_CHUNK_PAGES;
    }
    uint64_t total_bytes = pages * GC_PAGE_SIZE;

#ifdef ORBIS_HOST_TEST
    GcChunk *chunk = (GcChunk *)malloc((size_t)total_bytes);
    if (!chunk) {
        return NULL;
    }
#else
    uint64_t phys = orbis_pmm_alloc_pages(pages);
    if (phys == 0) {
        return NULL;
    }
    GcChunk *chunk = (GcChunk *)(phys + orbis_pmm_hhdm_offset());
#endif
    chunk->next = gc_chunks;
    chunk->capacity = total_bytes - sizeof(GcChunk);
    chunk->used = 0;
    gc_chunks = chunk;
    gc_heap_total += chunk->capacity;
    return chunk;
}

void orbis_gc_init(void) {
    uint64_t flags = gc_irq_save();
#ifdef ORBIS_HOST_TEST
    GcChunk *c = gc_chunks;
    while (c) {
        GcChunk *next = c->next;
        free(c);
        c = next;
    }
#endif
    orbis_gc_top = NULL;
    gc_chunks = NULL;
    gc_objects = NULL;
    gc_free_list = NULL;
    gc_live = 0;
    gc_heap_total = 0;
    gc_threshold = GC_INITIAL_THRESHOLD;
    gc_collections = 0;
    gc_irq_restore(flags);
}

static GcHeader *try_reuse_free(uint64_t needed_payload) {
    GcHeader **pp = &gc_free_list;
    while (*pp) {
        GcHeader *cur = *pp;
        if (cur->size >= needed_payload) {
            *pp = cur->next;
            return cur;
        }
        pp = &cur->next;
    }
    return NULL;
}

static GcHeader *try_bump_chunk(uint64_t total) {
    if (!gc_chunks) {
        return NULL;
    }
    GcChunk *c = gc_chunks;
    if (c->used + total <= c->capacity) {
        uint8_t *base = (uint8_t *)(c + 1);
        GcHeader *hdr = (GcHeader *)(base + c->used);
        c->used += total;
        return hdr;
    }
    return NULL;
}

static void mark_object(void *payload) {
    if (!payload) {
        return;
    }
    GcHeader *hdr = ((GcHeader *)payload) - 1;
    if (hdr->flags & GC_FLAG_MARKED) {
        return;
    }
    hdr->flags |= GC_FLAG_MARKED;

    /* Trace elements of GC-managed reference arrays: { len, elem_size, elems[] }. */
    if (hdr->flags & GC_FLAG_ARRAY_GC) {
        uint64_t *meta = (uint64_t *)payload;
        uint64_t len = meta[0];
        void **elems = (void **)(meta + 2);
        for (uint64_t i = 0; i < len; i++) {
            if (elems[i]) {
                mark_object(elems[i]);
            }
        }
        return;
    }

    const GcTypeInfo *ti = hdr->type;
    if (!ti || !ti->ptr_offsets) {
        return;
    }
    uint8_t *base = (uint8_t *)payload;
    for (uint64_t i = 0; i < ti->ptr_count; i++) {
        void **field = (void **)(base + ti->ptr_offsets[i]);
        if (*field) {
            mark_object(*field);
        }
    }
}

static void gc_collect_locked(void) {
    /* Mark phase: walk compiler-emitted shadow stack frames. */
    for (GcFrame *frame = orbis_gc_top; frame != NULL; frame = frame->prev) {
        for (uint64_t i = 0; i < frame->count; i++) {
            if (frame->slots[i]) {
                mark_object(frame->slots[i]);
            }
        }
    }

    /* Sweep phase: reclaim unmarked objects to the free list. */
    uint64_t surviving = 0;
    GcHeader **pp = &gc_objects;
    while (*pp) {
        GcHeader *cur = *pp;
        if (cur->flags & GC_FLAG_MARKED) {
            cur->flags &= ~GC_FLAG_MARKED;
            surviving += cur->size;
            pp = &cur->next;
        } else {
            *pp = cur->next;
            cur->flags = 0;
            cur->next = gc_free_list;
            gc_free_list = cur;
        }
    }

    gc_live = surviving;
    gc_collections++;
    uint64_t next = surviving * 2;
    gc_threshold = (next > GC_INITIAL_THRESHOLD) ? next : GC_INITIAL_THRESHOLD;
}

void orbis_gc_collect(void) {
    uint64_t flags = gc_irq_save();
    gc_collect_locked();
    gc_irq_restore(flags);
}

void *orbis_gc_alloc(uint64_t size, const GcTypeInfo *type) {
    uint64_t flags = gc_irq_save();
    uint64_t payload_size = align_up16(size == 0 ? 16 : size);

    /* Automatically trigger collection when live bytes reach the threshold. */
    if (gc_live + payload_size > gc_threshold) {
        gc_collect_locked();
    }

    GcHeader *hdr = try_reuse_free(payload_size);
    if (!hdr) {
        uint64_t total = sizeof(GcHeader) + payload_size;
        hdr = try_bump_chunk(total);
        if (!hdr) {
            gc_collect_locked();
            hdr = try_reuse_free(payload_size);
        }
        if (!hdr) {
            if (!alloc_chunk(total)) {
                gc_irq_restore(flags);
                gc_abort("out of physical memory for GC heap");
            }
            hdr = try_bump_chunk(total);
            if (!hdr) {
                gc_irq_restore(flags);
                gc_abort("GC chunk allocation failed");
            }
        }
        hdr->size = payload_size;
    }

    hdr->type = type;
    hdr->flags = 0;
    hdr->next = gc_objects;
    gc_objects = hdr;
    gc_live += hdr->size;

    void *payload = (void *)(hdr + 1);
    zero_bytes(payload, (size_t)hdr->size);
    gc_irq_restore(flags);
    return payload;
}

uint64_t orbis_gc_live_bytes(void) {
    return gc_live;
}

uint64_t orbis_gc_live_objects(void) {
    uint64_t flags = gc_irq_save();
    uint64_t count = 0;
    for (GcHeader *cur = gc_objects; cur != NULL; cur = cur->next) {
        count++;
    }
    gc_irq_restore(flags);
    return count;
}

uint64_t orbis_gc_collections(void) {
    return gc_collections;
}

uint64_t orbis_gc_heap_bytes(void) {
    return gc_heap_total;
}

static size_t gc_strlen(const char *s) {
    size_t n = 0;
    if (!s) {
        return 0;
    }
    while (s[n]) {
        n++;
    }
    return n;
}

const char *orbis_str_concat(const char *a, const char *b) {
    size_t la = gc_strlen(a);
    size_t lb = gc_strlen(b);
    char *out = (char *)orbis_gc_alloc((uint64_t)(la + lb + 1), NULL);
    for (size_t i = 0; i < la; i++) {
        out[i] = a[i];
    }
    for (size_t i = 0; i < lb; i++) {
        out[la + i] = b[i];
    }
    out[la + lb] = '\0';
    return out;
}

void *orbis_array_alloc(uint64_t len, uint64_t elem_size, uint64_t elem_is_gc) {
    uint64_t data_bytes = len * elem_size;
    uint64_t total_payload = 16ULL + data_bytes;
    void *payload = orbis_gc_alloc(total_payload, NULL);
    uint64_t *meta = (uint64_t *)payload;
    meta[0] = len;
    meta[1] = elem_size;
    if (elem_is_gc) {
        GcHeader *hdr = ((GcHeader *)payload) - 1;
        hdr->flags |= GC_FLAG_ARRAY_GC;
    }
    return payload;
}

void *orbis_array_slice(const void *src, uint64_t start, uint64_t end) {
    if (!src) {
        gc_abort("slice on null array");
    }
    const uint64_t *meta = (const uint64_t *)src;
    uint64_t len = meta[0];
    uint64_t elem_size = meta[1];
    if (start > end || end > len) {
        gc_abort("slice bounds out of range");
    }
    const GcHeader *src_hdr = ((const GcHeader *)src) - 1;
    uint64_t is_gc = (src_hdr->flags & GC_FLAG_ARRAY_GC) ? 1ULL : 0ULL;
    uint64_t new_len = end - start;
    void *dst = orbis_array_alloc(new_len, elem_size, is_gc);
    uint64_t copy_bytes = new_len * elem_size;
    const uint8_t *src_data = (const uint8_t *)(meta + 2) + start * elem_size;
    uint8_t *dst_data = (uint8_t *)(((uint64_t *)dst) + 2);
    for (uint64_t i = 0; i < copy_bytes; i++) {
        dst_data[i] = src_data[i];
    }
    return dst;
}

/* OrbisList layout: { len, cap, data } where data points to a GC-managed array. */
static const uint64_t orbis_list_ptr_offsets[1] = { 16 };
static const GcTypeInfo orbis_list_typeinfo = {
    .name = "List",
    .size = 24,
    .ptr_count = 1,
    .ptr_offsets = orbis_list_ptr_offsets,
};

void *orbis_list_new(uint64_t elem_size, uint64_t elem_is_gc) {
    uint64_t init_cap = 8;
    void *list = orbis_gc_alloc(24, &orbis_list_typeinfo);
    void *data = orbis_array_alloc(init_cap, elem_size, elem_is_gc);
    uint64_t *meta = (uint64_t *)list;
    meta[0] = 0;        /* len */
    meta[1] = init_cap; /* cap */
    meta[2] = (uint64_t)data;
    return list;
}

void orbis_list_grow(void *list, uint64_t elem_size, uint64_t elem_is_gc) {
    uint64_t *meta = (uint64_t *)list;
    uint64_t len = meta[0];
    uint64_t old_cap = meta[1];
    uint64_t new_cap = (old_cap == 0) ? 8 : (old_cap * 2);
    void *old_data = (void *)meta[2];
    void *new_data = orbis_array_alloc(new_cap, elem_size, elem_is_gc);

    if (old_data && len > 0) {
        const uint8_t *src = (const uint8_t *)(((uint64_t *)old_data) + 2);
        uint8_t *dst = (uint8_t *)(((uint64_t *)new_data) + 2);
        uint64_t bytes = len * elem_size;
        for (uint64_t i = 0; i < bytes; i++) {
            dst[i] = src[i];
        }
    }
    meta[1] = new_cap;
    meta[2] = (uint64_t)new_data;
}

uint64_t orbis_str_len(const char *s) {
    return (uint64_t)gc_strlen(s);
}

uint8_t orbis_str_char_at(const char *s, uint64_t idx) {
    uint64_t len = (uint64_t)gc_strlen(s);
    if (idx >= len) {
        gc_abort("string index out of bounds");
    }
    return (uint8_t)s[idx];
}

const char *orbis_str_substr(const char *s, uint64_t start, uint64_t len) {
    uint64_t total = (uint64_t)gc_strlen(s);
    if (start > total) {
        start = total;
    }
    if (start + len > total) {
        len = total - start;
    }
    char *out = (char *)orbis_gc_alloc(len + 1, NULL);
    for (uint64_t i = 0; i < len; i++) {
        out[i] = s[start + i];
    }
    out[len] = '\0';
    return out;
}

int orbis_str_starts_with(const char *s, const char *prefix) {
    if (!s || !prefix) {
        return 0;
    }
    while (*prefix) {
        if (*s != *prefix) {
            return 0;
        }
        s++;
        prefix++;
    }
    return 1;
}

const char *orbis_str_from_u64(uint64_t val) {
    char tmp[21];
    uint64_t n = 0;
    if (val == 0) {
        char *out = (char *)orbis_gc_alloc(2, NULL);
        out[0] = '0';
        out[1] = '\0';
        return out;
    }
    while (val > 0 && n < 20) {
        tmp[n++] = (char)('0' + (val % 10));
        val /= 10;
    }
    char *out = (char *)orbis_gc_alloc(n + 1, NULL);
    for (uint64_t i = 0; i < n; i++) {
        out[i] = tmp[n - 1 - i];
    }
    out[n] = '\0';
    return out;
}

const char *orbis_str_from_hex(uint64_t val, uint64_t width) {
    static const char hex[] = "0123456789abcdef";
    if (width == 0 || width > 16) {
        width = 16;
    }
    char *out = (char *)orbis_gc_alloc(width + 1, NULL);
    for (uint64_t i = 0; i < width; i++) {
        uint64_t shift = (width - 1 - i) * 4;
        out[i] = hex[(val >> shift) & 0xFULL];
    }
    out[width] = '\0';
    return out;
}
