#ifndef ORBIS_GC_H
#define ORBIS_GC_H

#include <stddef.h>
#include <stdint.h>

/* Descriptor emitted by orbisc for each class type. */
typedef struct GcTypeInfo {
    const char *name;
    uint64_t size;
    uint64_t ptr_count;
    const uint64_t *ptr_offsets;
} GcTypeInfo;

/* Header placed immediately before each GC-managed object payload. */
typedef struct GcHeader {
    struct GcHeader *next;      /* Linked list of all allocated objects */
    const GcTypeInfo *type;     /* Precise pointer map descriptor */
    uint64_t size;              /* Payload size in bytes */
    uint64_t flags;             /* Bit 0: marked, Bit 1: free */
} GcHeader;

/* Shadow-stack frame emitted in non-@nogc functions with class locals. */
typedef struct GcFrame {
    struct GcFrame *prev;
    uint64_t count;
    void *slots[];
} GcFrame;

extern GcFrame *orbis_gc_top;

void orbis_gc_init(void);
void *orbis_gc_alloc(uint64_t size, const GcTypeInfo *type);
void orbis_gc_collect(void);
uint64_t orbis_gc_live_bytes(void);
uint64_t orbis_gc_live_objects(void);
uint64_t orbis_gc_collections(void);
uint64_t orbis_gc_heap_bytes(void);
const char *orbis_str_concat(const char *a, const char *b);
void *orbis_array_alloc(uint64_t len, uint64_t elem_size, uint64_t elem_is_gc);
void *orbis_array_slice(const void *src, uint64_t start, uint64_t end);
void *orbis_list_new(uint64_t elem_size, uint64_t elem_is_gc);
void orbis_list_grow(void *list, uint64_t elem_size, uint64_t elem_is_gc);
uint64_t orbis_str_len(const char *s);
uint8_t orbis_str_char_at(const char *s, uint64_t idx);
const char *orbis_str_substr(const char *s, uint64_t start, uint64_t len);
int orbis_str_starts_with(const char *s, const char *prefix);
const char *orbis_str_from_u64(uint64_t val);
const char *orbis_str_from_hex(uint64_t val, uint64_t width);

#endif /* ORBIS_GC_H */
