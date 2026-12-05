#ifndef CRITBIT_H
#define CRITBIT_H

#include <stdint.h>

/* Binary-key crit-bit tree.
   Values are not owned: cb_free and cb_delete do not free them.
   A key may contain any byte, including 0, and may be empty.
   The empty key is a prefix of every key.

   root is an implementation pointer. Leave it alone. */

typedef struct cb {
    void *root;
} cb;

typedef void (*cb_visit)(const uint8_t *key, uint32_t len, void *value, void *ctx);

void cb_init(cb *t);
/* Frees every node without allocating; safe to call on an empty tree. */
void cb_free(cb *t);

/* 0 inserted, -1 already present, bad argument, or out of memory.
   On -1 the tree is unchanged. */
int cb_insert(cb *t, const uint8_t *key, uint32_t len, void *value);

/* NULL if missing. A stored NULL value cannot be told from a miss. */
void *cb_find(const cb *t, const uint8_t *key, uint32_t len);

/* 0 removed, -1 missing. *value_out receives the stored pointer when non-NULL. */
int cb_delete(cb *t, const uint8_t *key, uint32_t len, void **value_out);

/* Every stored key that starts with prefix. Order is not defined. */
/* 0 on complete traversal, -1 on invalid arguments or allocation failure.
   A failure may occur after some callbacks have already run. */
int cb_prefix(const cb *t, const uint8_t *prefix, uint32_t len, cb_visit visit, void *ctx);

/* 0 on success, -1 on invalid arguments or allocation failure. */
int cb_count(const cb *t, uint32_t *count_out);

/* Process-wide live node count; atomic across independent trees. */
uint32_t cb_live(void);

#endif
