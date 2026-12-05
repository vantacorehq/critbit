#include "critbit.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;

static void expect(int cond, const char *msg) {
    if (!cond) {
        fprintf(stderr, "fail: %s\n", msg);
        exit(1);
    }
    checks++;
}

static uint32_t count(const cb *tree) {
    uint32_t result = 0;
    expect(cb_count(tree, &result) == 0, "count succeeds");
    return result;
}

static void put(cb *t, const char *s, int id) {
    int rc = cb_insert(t, (const uint8_t *)s, (uint32_t)strlen(s), (void *)(uintptr_t)id);
    if (rc != 0) {
        fprintf(stderr, "fail: insert %s\n", s);
        exit(1);
    }
    checks++;
}

static int get(const cb *t, const char *s) {
    return (int)(uintptr_t)cb_find(t, (const uint8_t *)s, (uint32_t)strlen(s));
}

typedef struct {
    int n;
    int bad;
    uint8_t keys[32][16];
    uint32_t lens[32];
} bag;

static void collect(const uint8_t *key, uint32_t len, void *value, void *ctx) {
    bag *b = ctx;
    (void)value;
    if (b->n >= 32 || len > 16) {
        b->bad = 1;
        return;
    }
    memcpy(b->keys[b->n], key, len);
    b->lens[b->n] = len;
    b->n++;
}

static int bag_has(const bag *b, const char *s) {
    uint32_t n = (uint32_t)strlen(s);
    int i;
    for (i = 0; i < b->n; i++) {
        if (b->lens[i] == n && memcmp(b->keys[i], s, n) == 0) return 1;
    }
    return 0;
}

static uint32_t chain_visits;
static int chain_bad;

static void count_chain(const uint8_t *key, uint32_t len, void *value, void *ctx) {
    uint32_t i;
    (void)value;
    (void)ctx;
    chain_visits++;
    if (len < 4) chain_bad = 1;
    for (i = 0; i < len; i++) {
        if (key[i] != 'a') chain_bad = 1;
    }
}

static uint8_t mark_pref;
static int mark_bad;
static uint8_t marked[1200];

static void mark_slot(const uint8_t *key, uint32_t len, void *value, void *ctx) {
    uintptr_t id = (uintptr_t)value;
    (void)ctx;
    if (len < 1 || key[0] != mark_pref || id == 0 || id > 1200) mark_bad = 1;
    else marked[id - 1] = 1;
}

int main(void) {
    cb t;
    bag b;
    void *out;
    uint8_t nul[3];
    uint8_t chain[64];
    int i;

    cb_init(NULL);
    cb_free(NULL);
    expect(cb_insert(NULL, (const uint8_t *)"x", 1, NULL) == -1, "null tree insert");
    expect(cb_find(NULL, (const uint8_t *)"x", 1) == NULL, "null tree find");
    expect(cb_delete(NULL, (const uint8_t *)"x", 1, NULL) == -1, "null tree delete");
    expect(cb_count(NULL, &(uint32_t){0}) == -1, "null tree count");
    expect(cb_prefix(NULL, NULL, 0, NULL, NULL) == -1, "null prefix arguments");

    cb_init(&t);
    expect(count(&t) == 0, "empty count");
    expect(cb_count(&t, NULL) == -1, "null count output");
    expect(cb_find(&t, (const uint8_t *)"a", 1) == NULL, "empty find");
    expect(cb_delete(&t, (const uint8_t *)"a", 1, NULL) == -1, "empty delete");
    expect(cb_insert(&t, NULL, 1, (void *)1) == -1, "null key");
    expect(cb_live() == 0, "live after reject");

    expect(cb_insert(&t, NULL, 0, (void *)(uintptr_t)7) == 0, "empty key");
    expect((int)(uintptr_t)cb_find(&t, NULL, 0) == 7, "find empty");
    expect(cb_insert(&t, (const uint8_t *)"", 0, (void *)(uintptr_t)8) == -1, "dup empty");

    put(&t, "a", 1);
    put(&t, "ab", 2);
    put(&t, "abc", 3);
    put(&t, "b", 4);
    put(&t, "ac", 5);
    expect(cb_insert(&t, (const uint8_t *)"ab", 2, (void *)(uintptr_t)9) == -1, "dup ab");
    expect(get(&t, "ab") == 2, "ab stays");
    expect(get(&t, "abc") == 3, "abc");
    expect(get(&t, "abcd") == 0, "miss longer");
    expect((int)(uintptr_t)cb_find(&t, NULL, 0) == 7, "empty still");
    expect(cb_count(&t) == 6, "count 6");

    memset(&b, 0, sizeof b);
    cb_prefix(&t, (const uint8_t *)"a", 1, collect, &b);
    expect(!b.bad && b.n == 4, "prefix a count");
    expect(bag_has(&b, "a") && bag_has(&b, "ab") && bag_has(&b, "abc") && bag_has(&b, "ac"),
           "prefix a members");
    expect(!bag_has(&b, "b"), "prefix a excludes b");

    memset(&b, 0, sizeof b);
    cb_prefix(&t, (const uint8_t *)"ab", 2, collect, &b);
    expect(b.n == 2 && bag_has(&b, "ab") && bag_has(&b, "abc"), "prefix ab");

    memset(&b, 0, sizeof b);
    cb_prefix(&t, NULL, 0, collect, &b);
    expect(b.n == 6, "full walk");

    memset(&b, 0, sizeof b);
    cb_prefix(&t, (const uint8_t *)"z", 1, collect, &b);
    expect(b.n == 0, "prefix miss");

    expect(cb_delete(&t, (const uint8_t *)"ab", 2, &out) == 0, "delete ab");
    expect(out == (void *)(uintptr_t)2, "deleted value");
    expect(cb_find(&t, (const uint8_t *)"ab", 2) == NULL, "ab gone");
    expect(get(&t, "abc") == 3 && get(&t, "a") == 1 && get(&t, "ac") == 5 && get(&t, "b") == 4,
           "neighbors remain");
    expect(cb_delete(&t, (const uint8_t *)"ab", 2, NULL) == -1, "delete missing");

    nul[0] = 'a';
    nul[1] = 0;
    nul[2] = 'b';
    expect(cb_insert(&t, nul, 3, (void *)(uintptr_t)11) == 0, "interior nul");
    expect(cb_insert(&t, nul, 2, (void *)(uintptr_t)12) == 0, "trailing nul");
    expect(get(&t, "a") == 1, "a is not the nul key");
    expect(cb_find(&t, nul, 3) == (void *)(uintptr_t)11, "find interior nul");
    expect(cb_find(&t, nul, 2) == (void *)(uintptr_t)12, "find trailing nul");
    memset(&b, 0, sizeof b);
    cb_prefix(&t, nul, 1, collect, &b);
    /* "a", "ab", "abc", "ac", "a\\0", "a\\0b". "ab" was deleted. bag keys are 16 bytes, all short. */
    expect(!b.bad && b.n == 5, "prefix a after nul");

    cb_free(&t);
    expect(cb_live() == 0 && cb_count(&t) == 0, "free after first");

    put(&t, "cat", 1);
    put(&t, "car", 2);
    put(&t, "dog", 3);
    put(&t, "dogma", 4);
    put(&t, "card", 5);
    expect(get(&t, "cat") == 1 && get(&t, "car") == 2 && get(&t, "dog") == 3, "animals");
    expect(get(&t, "do") == 0 && get(&t, "ca") == 0, "animal misses");
    memset(&b, 0, sizeof b);
    cb_prefix(&t, (const uint8_t *)"ca", 2, collect, &b);
    expect(b.n == 3 && bag_has(&b, "cat") && bag_has(&b, "car") && bag_has(&b, "card"), "prefix ca");
    expect(!bag_has(&b, "dog") && !bag_has(&b, "dogma"), "prefix ca excludes dog");
    memset(&b, 0, sizeof b);
    cb_prefix(&t, (const uint8_t *)"dog", 3, collect, &b);
    expect(b.n == 2 && bag_has(&b, "dog") && bag_has(&b, "dogma"), "prefix dog");
    expect(cb_delete(&t, (const uint8_t *)"car", 3, NULL) == 0, "delete car");
    expect(get(&t, "card") == 5 && get(&t, "cat") == 1 && get(&t, "dog") == 3, "after car");
    expect(cb_delete(&t, (const uint8_t *)"dog", 3, NULL) == 0, "delete dog");
    expect(get(&t, "dogma") == 4 && get(&t, "dog") == 0, "dogma remains");

    cb_free(&t);
    memset(chain, 'a', sizeof chain);
    for (i = 1; i <= 40; i++) {
        expect(cb_insert(&t, chain, (uint32_t)i, (void *)(uintptr_t)i) == 0, "chain insert");
    }
    for (i = 1; i <= 40; i += 2) {
        expect(cb_delete(&t, chain, (uint32_t)i, &out) == 0, "chain delete");
        expect(out == (void *)(uintptr_t)i, "chain value");
    }
    for (i = 1; i <= 40; i++) {
        void *v = cb_find(&t, chain, (uint32_t)i);
        if (i % 2) expect(v == NULL, "odd gone");
        else expect(v == (void *)(uintptr_t)i, "even stays");
    }
    chain_visits = 0;
    chain_bad = 0;
    cb_prefix(&t, chain, 4, count_chain, NULL);
    expect(!chain_bad && chain_visits == 19, "chain prefix");
    cb_free(&t);
    expect(cb_count(&t) == 0 && cb_live() == 0, "chain freed");

    {
        uint8_t keys[1200][6];
        uint8_t lens[1200];
        uint8_t alive[1200];
        uint32_t n = 0;
        uint32_t rng = 42;
        int step;
        memset(alive, 0, sizeof alive);
        for (step = 0; step < 5000; step++) {
            uint32_t j;
            int found = -1;
            rng = rng * 1664525u + 1013904223u;
            if (n == 0 || (rng & 3u) != 0) {
                uint8_t k[6];
                uint32_t len;
                rng = rng * 1664525u + 1013904223u;
                len = 1 + (rng % 6);
                for (j = 0; j < len; j++) {
                    rng = rng * 1664525u + 1013904223u;
                    k[j] = (uint8_t)(rng >> 24);
                }
                for (j = 0; j < n; j++) {
                    if (lens[j] == len && memcmp(keys[j], k, len) == 0) {
                        found = (int)j;
                        break;
                    }
                }
                if (found >= 0 && alive[found]) {
                    expect(cb_insert(&t, k, len, (void *)1) == -1, "rand dup");
                } else if (found >= 0) {
                    expect(cb_insert(&t, k, len, (void *)(uintptr_t)(found + 1)) == 0, "rand revive");
                    alive[found] = 1;
                } else if (n < 1200) {
                    expect(cb_insert(&t, k, len, (void *)(uintptr_t)(n + 1)) == 0, "rand ins");
                    memcpy(keys[n], k, len);
                    lens[n] = (uint8_t)len;
                    alive[n] = 1;
                    n++;
                }
            } else {
                rng = rng * 1664525u + 1013904223u;
                j = rng % n;
                if (alive[j]) {
                    void *v = NULL;
                    expect(cb_delete(&t, keys[j], lens[j], &v) == 0, "rand del");
                    expect(v == (void *)(uintptr_t)(j + 1), "rand val");
                    alive[j] = 0;
                }
            }
        }
        {
            uint32_t expect_n = 0;
            uint32_t hits = 0;
            uint32_t j;
            int have_pref = 0;
            mark_pref = 0;
            for (j = 0; j < n; j++) {
                void *v = cb_find(&t, keys[j], lens[j]);
                if (alive[j]) {
                    expect(v == (void *)(uintptr_t)(j + 1), "rand present");
                    expect_n++;
                    if (!have_pref) {
                        mark_pref = keys[j][0];
                        have_pref = 1;
                    }
                } else {
                    expect(v == NULL, "rand absent");
                }
            }
            expect(cb_count(&t) == expect_n, "rand count");
            if (have_pref) {
                uint32_t seen = 0;
                memset(marked, 0, sizeof marked);
                mark_bad = 0;
                for (j = 0; j < n; j++) {
                    if (alive[j] && keys[j][0] == mark_pref) hits++;
                }
                cb_prefix(&t, &mark_pref, 1, mark_slot, NULL);
                expect(!mark_bad, "rand prefix shape");
                for (j = 0; j < n; j++) {
                    int want = alive[j] && keys[j][0] == mark_pref;
                    expect(marked[j] == (want ? 1 : 0), "rand prefix slot");
                    if (want) seen++;
                }
                expect(seen == hits, "rand prefix hits");
            }
        }
        cb_free(&t);
        expect(cb_live() == 0, "rand freed");
    }

    printf("critbit: %d checks passed\n", checks);
    return 0;
}
