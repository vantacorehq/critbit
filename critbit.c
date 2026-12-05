#include "critbit.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

/* Internal nodes are tagged with the low pointer bit.
   An external node holds the key. A key is compared as its bytes followed
   by a synthetic end byte 0x100, so a proper prefix is distinct from a key
   that continues, including a key that continues with a zero byte.

   Internal nodes along a path test strictly later bits: a larger byte index,
   or the same byte and a lower bit. */

typedef struct {
    void *child[2];
    uint32_t byte;
    uint16_t mask;
} node;

typedef struct {
    void *value;
    uint32_t len;
    uint8_t key[];
} ext;

static _Atomic uint32_t live;

uint32_t cb_live(void) { return atomic_load_explicit(&live, memory_order_relaxed); }

void cb_init(cb *t) {
    if (t) t->root = NULL;
}

static int is_int(const void *p) { return ((uintptr_t)p & 1u) != 0; }

static node *as_int(void *p) { return (node *)((uintptr_t)p & ~(uintptr_t)1); }

static void *tag_int(node *n) { return (void *)((uintptr_t)n | 1u); }

static uint16_t aug(const uint8_t *key, uint32_t len, uint32_t i) {
    if (i < len) return key[i];
    if (i == len) return 0x100;
    return 0;
}

static int dir_of(const node *n, const uint8_t *key, uint32_t len) {
    return (aug(key, len, n->byte) & n->mask) ? 1 : 0;
}

static int keys_equal(const ext *e, const uint8_t *key, uint32_t len) {
    return e->len == len && (len == 0 || memcmp(e->key, key, len) == 0);
}

static void *alloc_node(size_t n) {
    void *p = malloc(n);
    if (p) atomic_fetch_add_explicit(&live, 1, memory_order_relaxed);
    return p;
}

static void release(void *p) {
    if (!p) return;
    free(p);
    atomic_fetch_sub_explicit(&live, 1, memory_order_relaxed);
}

/* 1 if the node tests a bit strictly after (byte, mask).
   Masks go 0x100, 0x80, ... 0x01: a smaller mask is a later bit. */
static int bit_later(const node *n, uint32_t byte, uint16_t mask) {
    if (n->byte != byte) return n->byte > byte;
    return n->mask < mask;
}

static int differing(const uint8_t *a, uint32_t alen, const uint8_t *b, uint32_t blen,
                     uint32_t *byte, uint16_t *mask) {
    uint32_t last = alen > blen ? alen : blen;
    uint32_t i;
    for (i = 0; i <= last; i++) {
        uint16_t ca = aug(a, alen, i);
        uint16_t cb_ = aug(b, blen, i);
        uint16_t x;
        uint16_t m;
        if (ca == cb_) continue;
        x = (uint16_t)(ca ^ cb_);
        m = 0x100;
        while ((m & x) == 0) m >>= 1;
        *byte = i;
        *mask = m;
        return 1;
    }
    return 0;
}

int cb_insert(cb *t, const uint8_t *key, uint32_t len, void *value) {
    ext *e;
    void *p;
    void **place;
    node *n;
    ext *old;
    uint32_t byte;
    uint16_t mask;
    int ndir;

    if (!t || len > (1u << 20)) return -1;
    if (len && !key) return -1;

    e = alloc_node(sizeof(ext) + len);
    if (!e) return -1;
    e->value = value;
    e->len = len;
    if (len) memcpy(e->key, key, len);

    if (!t->root) {
        t->root = e;
        return 0;
    }

    p = t->root;
    while (is_int(p)) {
        node *cur = as_int(p);
        p = cur->child[dir_of(cur, key, len)];
    }
    old = p;
    if (keys_equal(old, key, len)) {
        release(e);
        return -1;
    }
    if (!differing(old->key, old->len, key, len, &byte, &mask)) {
        release(e);
        return -1;
    }

    n = alloc_node(sizeof(node));
    if (!n) {
        release(e);
        return -1;
    }
    n->byte = byte;
    n->mask = mask;
    ndir = (aug(key, len, byte) & mask) ? 1 : 0;

    place = &t->root;
    while (is_int(*place) && !bit_later(as_int(*place), byte, mask)) {
        node *cur = as_int(*place);
        place = &cur->child[dir_of(cur, key, len)];
    }
    n->child[ndir] = e;
    n->child[ndir ^ 1] = *place;
    *place = tag_int(n);
    return 0;
}

void *cb_find(const cb *t, const uint8_t *key, uint32_t len) {
    void *p;
    if (!t || (len && !key)) return NULL;
    p = t->root;
    if (!p) return NULL;
    while (is_int(p)) {
        node *n = as_int(p);
        p = n->child[dir_of(n, key, len)];
    }
    if (!keys_equal(p, key, len)) return NULL;
    return ((ext *)p)->value;
}

int cb_delete(cb *t, const uint8_t *key, uint32_t len, void **value_out) {
    void **place;
    void **parent_place;
    node *parent;
    int parent_dir;
    ext *e;
    void *sibling;

    if (!t || (len && !key)) return -1;
    if (!t->root) return -1;

    if (!is_int(t->root)) {
        e = t->root;
        if (!keys_equal(e, key, len)) return -1;
        if (value_out) *value_out = e->value;
        release(e);
        t->root = NULL;
        return 0;
    }

    place = &t->root;
    parent_place = NULL;
    parent = NULL;
    parent_dir = 0;
    while (is_int(*place)) {
        parent = as_int(*place);
        parent_place = place;
        parent_dir = dir_of(parent, key, len);
        place = &parent->child[parent_dir];
    }
    e = *place;
    if (!keys_equal(e, key, len)) return -1;
    if (value_out) *value_out = e->value;

    sibling = parent->child[parent_dir ^ 1];
    *parent_place = sibling;
    release(parent);
    release(e);
    return 0;
}

typedef struct {
    void **item;
    uint32_t n;
    uint32_t cap;
} stack;

static int stack_push(stack *s, void *p) {
    if (s->n == s->cap) {
        uint32_t cap;
        void **next;
        size_t bytes;

        if (s->cap == 0) {
            cap = 16;
        } else {
            if (s->cap > UINT32_MAX / 2) return -1;
            cap = s->cap * 2;
        }
        bytes = (size_t)cap * sizeof(void *);
        if (bytes / sizeof(void *) != (size_t)cap) return -1;

        next = realloc(s->item, bytes);
        if (!next) return -1;
        s->item = next;
        s->cap = cap;
    }
    s->item[s->n++] = p;
    return 0;
}

static int has_prefix(const ext *e, const uint8_t *prefix, uint32_t len) {
    if (e->len < len) return 0;
    return len == 0 || memcmp(e->key, prefix, len) == 0;
}

int cb_prefix(const cb *t, const uint8_t *prefix, uint32_t len, cb_visit visit, void *ctx) {
    stack s;
    int status = 0;
    if (!t || (len && !prefix) || !visit) return -1;
    if (!t->root) return 0;
    s.item = NULL;
    s.n = 0;
    s.cap = 0;
    if (stack_push(&s, t->root) != 0) return -1;
    while (s.n) {
        void *p = s.item[--s.n];
        if (!is_int(p)) {
            ext *e = p;
            if (has_prefix(e, prefix, len)) visit(e->key, e->len, e->value, ctx);
            continue;
        }
        {
            node *n = as_int(p);
            if (n->byte < len) {
                int d = (aug(prefix, len, n->byte) & n->mask) ? 1 : 0;
                if (stack_push(&s, n->child[d]) != 0) { status = -1; break; }
            } else {
                if (stack_push(&s, n->child[0]) != 0) { status = -1; break; }
                if (stack_push(&s, n->child[1]) != 0) { status = -1; break; }
            }
        }
    }
    free(s.item);
    return status;
}

int cb_count(const cb *t, uint32_t *count_out) {
    stack s;
    uint32_t n = 0;
    if (!t || !count_out) return -1;
    if (!t->root) { *count_out = 0; return 0; }
    s.item = NULL;
    s.n = 0;
    s.cap = 0;
    if (stack_push(&s, t->root) != 0) return -1;
    while (s.n) {
        void *p = s.item[--s.n];
        if (!is_int(p)) {
            n++;
            continue;
        }
        {
            node *nd = as_int(p);
            if (stack_push(&s, nd->child[0]) != 0 || stack_push(&s, nd->child[1]) != 0) {
                free(s.item);
                return -1;
            }
        }
    }
    free(s.item);
    *count_out = n;
    return 0;
}

void cb_free(cb *t) {
    void *root;
    if (!t) return;
    root = t->root;

    /* Destructively rotate the tree until each internal node has an external
       left child. This is an allocation-free postorder traversal: freeing a
       tree must still work when the allocator is exhausted. */
    while (root && is_int(root)) {
        node *current = as_int(root);
        void *left = current->child[0];

        if (is_int(left)) {
            node *left_node = as_int(left);
            current->child[0] = left_node->child[1];
            left_node->child[1] = root;
            root = tag_int(left_node);
        } else {
            root = current->child[1];
            release(left);
            release(current);
        }
    }

    release(root);
    t->root = NULL;
}
