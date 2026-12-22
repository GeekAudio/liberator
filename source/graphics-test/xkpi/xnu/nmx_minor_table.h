/*
 * The clone-minor table of the DRM device nodes (nmx_devfs.cpp).
 *
 * devfs asks for a fresh minor every time a node is looked up, including by stat(2), and later says the minor is no
 * longer needed whether or not it was ever opened. A minor that is open belongs to close(); one that was handed out and
 * never opened (or already closed) belongs to the "free" call. Without that second rule each stat() of a node used up a
 * minor for good and the table ran out after a few tens of thousands of lookups.
 *
 * Pure C with no kernel calls: the caller holds its lock around every call, and tools/test_minor_table.py runs the
 * same header on the host.
 */
#ifndef NMX_MINOR_TABLE_H
#define NMX_MINOR_TABLE_H
#include <stdint.h>

#ifndef NMX_NODE_MINORS
#define NMX_NODE_MINORS 256
#endif
#ifndef NMX_OPEN_MINOR_MAX
#define NMX_OPEN_MINOR_MAX 65536
#endif

struct nmx_minor_table {
    uint16_t node_of[NMX_OPEN_MINOR_MAX];   /* open minor -> node minor + 1 (0 = free) */
    uint8_t opened[NMX_OPEN_MINOR_MAX];     /* 1 from a successful open until its close */
    int next;                               /* where the next search starts */
};

static inline void nmx_minor_init(struct nmx_minor_table *t)
{
    t->next = NMX_NODE_MINORS;
}

/* a minor for a lookup of node 'node', or -1 when every minor is taken */
static inline int nmx_minor_alloc(struct nmx_minor_table *t, int node)
{
    for (int tries = 0; tries < NMX_OPEN_MINOR_MAX - NMX_NODE_MINORS; tries++) {
        int m = t->next;
        t->next = (t->next + 1 < NMX_OPEN_MINOR_MAX) ? t->next + 1 : NMX_NODE_MINORS;
        if (t->node_of[m] == 0) {
            t->node_of[m] = (uint16_t)(node + 1);
            t->opened[m] = 0;
            return m;
        }
    }
    return -1;
}

/* devfs is done with the minor's vnode: give it back unless an open still holds it */
static inline void nmx_minor_free(struct nmx_minor_table *t, int m)
{
    if (m >= NMX_NODE_MINORS && m < NMX_OPEN_MINOR_MAX && !t->opened[m])
        t->node_of[m] = 0;
}

static inline void nmx_minor_opened(struct nmx_minor_table *t, int m)
{
    t->opened[m] = 1;
}

/* an open that failed, or a close: the minor is free at once */
static inline void nmx_minor_released(struct nmx_minor_table *t, int m)
{
    if (m >= NMX_NODE_MINORS && m < NMX_OPEN_MINOR_MAX) {
        t->node_of[m] = 0;
        t->opened[m] = 0;
    }
}

/* the node a live minor was cloned from, or -1 */
static inline int nmx_minor_node(const struct nmx_minor_table *t, int m)
{
    return (m >= NMX_NODE_MINORS && m < NMX_OPEN_MINOR_MAX && t->node_of[m]) ? t->node_of[m] - 1 : -1;
}
#endif
