#include "gc.h"

#ifdef ORBIS_HOST_TEST
#include <stdio.h>
#include <stdlib.h>
static void gc_abort(const char *msg) {
    fprintf(stderr, "GC PANIC: %s\n", msg);
    abort();
}
#else
#include "io.h"
static void gc_abort(const char *msg) {
    orbis_panic(msg);
}
#endif

#define GC_FLAG_MARKED        1ULL
#define GC_HEAP_SIZE          (1024 * 1024) /* 1 MiB static kernel heap for v0.1 */
#define GC_INITIAL_THRESHOLD  (64 * 1024)   /* Trigger automatic GC at 64 KiB */

GcFrame *orbis_gc_top = NULL;

static uint8_t gc_heap[GC_HEAP_SIZE] __attribute__((aligned(16)));
static size_t gc_bump = 0;
static GcHeader *gc_objects = NULL;
static GcHeader *gc_free_list = NULL;
static uint64_t gc_live = 0;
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

void orbis_gc_init(void) {
    orbis_gc_top = NULL;
    gc_bump = 0;
    gc_objects = NULL;
    gc_free_list = NULL;
    gc_live = 0;
    gc_threshold = GC_INITIAL_THRESHOLD;
    gc_collections = 0;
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

void *orbis_gc_alloc(uint64_t size, const GcTypeInfo *type) {
    uint64_t payload_size = align_up16(size == 0 ? 16 : size);

    /* Automatically trigger collection when live bytes reach the threshold. */
    if (gc_live + payload_size > gc_threshold) {
        orbis_gc_collect();
    }

    GcHeader *hdr = try_reuse_free(payload_size);

    if (!hdr) {
        uint64_t total = sizeof(GcHeader) + payload_size;
        if (gc_bump + total > GC_HEAP_SIZE) {
            orbis_gc_collect();
            hdr = try_reuse_free(payload_size);
        }
        if (!hdr) {
            if (gc_bump + total > GC_HEAP_SIZE) {
                gc_abort("out of GC heap memory");
            }
            hdr = (GcHeader *)(gc_heap + gc_bump);
            gc_bump += (size_t)total;
            hdr->size = payload_size;
        }
    }

    hdr->type = type;
    hdr->flags = 0;
    hdr->next = gc_objects;
    gc_objects = hdr;
    gc_live += hdr->size;

    void *payload = (void *)(hdr + 1);
    zero_bytes(payload, (size_t)hdr->size);
    return payload;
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

void orbis_gc_collect(void) {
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

uint64_t orbis_gc_live_bytes(void) {
    return gc_live;
}

uint64_t orbis_gc_collections(void) {
    return gc_collections;
}

uint64_t orbis_gc_live_objects(void) {
    uint64_t count = 0;
    for (GcHeader *cur = gc_objects; cur != NULL; cur = cur->next) {
        count++;
    }
    return count;
}
