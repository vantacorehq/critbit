![critbit](banner.svg)

# critbit

Crit-bit tree in C11. Keys are byte strings. Lookup is exact. A prefix walk returns every stored key that starts with the prefix.

The caller owns the values. `cb_free` and `cb_delete` free nodes only.

## What it is not

Not thread-safe. Not a longest-prefix routing table with masks: the prefix is a byte prefix, not a CIDR. A stored `NULL` value cannot be distinguished from a missing key.

The empty key is stored like any other key, and it is a prefix of every key.

## API

```c
void cb_init(cb *t);
void cb_free(cb *t);
int cb_insert(cb *t, const uint8_t *key, uint32_t len, void *value); /* 0 or -1 */
void *cb_find(const cb *t, const uint8_t *key, uint32_t len);
int cb_delete(cb *t, const uint8_t *key, uint32_t len, void **value_out);
int cb_prefix(const cb *t, const uint8_t *prefix, uint32_t len, cb_visit visit, void *ctx);
int cb_count(const cb *t, uint32_t *count_out);
```

`cb_insert` returns -1 if the key is already there, the key pointer is NULL with a non-zero length, the key is longer than 1 MiB, or allocation fails. On -1 the tree is unchanged.

Keys may contain interior 0 bytes. A key and a proper prefix of that key are different keys.

## Build

```sh
make test
```

`gcc -std=c11 -Wall -Wextra -Werror -O2`. The last run printed `critbit: 4672 checks passed`.

## License

MIT. Copyright 2026 vantacorehq.
