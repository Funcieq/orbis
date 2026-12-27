#include <assert.h>
#include <stdio.h>

#include "gc.h"

typedef struct Node {
    uint64_t value;
    struct Node *next;
} Node;

static const uint64_t node_offsets[] = { 8 };
static const GcTypeInfo node_type = {
    .name = "Node",
    .size = sizeof(Node),
    .ptr_count = 1,
    .ptr_offsets = node_offsets,
};

typedef struct {
    GcFrame *prev;
    uint64_t count;
    void *slots[1];
} OneSlotFrame;

int main(void) {
    orbis_gc_init();

    OneSlotFrame frame = { .prev = orbis_gc_top, .count = 1, .slots = { NULL } };
    orbis_gc_top = (GcFrame *)&frame;

    /* Pinned root pointing to a child object */
    Node *root = (Node *)orbis_gc_alloc(sizeof(Node), &node_type);
    frame.slots[0] = root;
    root->value = 1;
    root->next = (Node *)orbis_gc_alloc(sizeof(Node), &node_type);
    root->next->value = 2;

    /* Unreachable reference cycle (A -> B -> A) */
    Node *a = (Node *)orbis_gc_alloc(sizeof(Node), &node_type);
    Node *b = (Node *)orbis_gc_alloc(sizeof(Node), &node_type);
    a->next = b;
    b->next = a;

    assert(orbis_gc_live_objects() == 4);

    orbis_gc_collect();

    /* Only root and root->next should survive; cycle A<->B must be collected */
    assert(orbis_gc_live_objects() == 2);
    assert(root->value == 1);
    assert(root->next->value == 2);

    /* Unpin root and collect again */
    frame.slots[0] = NULL;
    orbis_gc_collect();
    assert(orbis_gc_live_objects() == 0);
    assert(orbis_gc_live_bytes() == 0);

    orbis_gc_top = frame.prev;

    /* Automatic GC test: allocate way more than the 1 MiB heap without manual collect */
    uint64_t cols_before = orbis_gc_collections();
    for (int i = 0; i < 50000; i++) {
        Node *n = (Node *)orbis_gc_alloc(sizeof(Node), &node_type);
        n->value = (uint64_t)i;
    }
    assert(orbis_gc_collections() > cols_before);
    orbis_gc_collect();
    assert(orbis_gc_live_objects() == 0);

    printf("gc_test: PASS (auto collections=%lu, heap=%lu KiB)\n",
           (unsigned long)(orbis_gc_collections() - cols_before),
           (unsigned long)(orbis_gc_heap_bytes() / 1024));
    orbis_gc_init(); /* Release host test chunks cleanly for LSan */
    return 0;
}
