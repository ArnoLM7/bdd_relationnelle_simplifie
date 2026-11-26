#define _POSIX_C_SOURCE 200809L

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "index.h"
#include "query.h"
#include "table.h"

#define REPS 5
#define BST_SORTED_MAX 30000
#define NB_NAMES 1000

static const size_t sizes[] = { 1000, 3000, 10000, 30000, 100000, 300000, 1000000 };
#define NB_SIZES (sizeof(sizes) / sizeof(sizes[0]))

static ColumnDef cols[] = {
    { "id",   COL_INT,  0 },
    { "key",  COL_INT,  0 },
    { "age",  COL_INT,  0 },
    { "name", COL_TEXT, 15 },
};

static char names[NB_NAMES][16];
static uint64_t rng_state = 0x9E3779B97F4A7C15ULL;
static volatile long sink;

static uint64_t rng(void)
{
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return rng_state * 0x2545F4914F6CDD1DULL;
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec / 1e6;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

static double median(double *v, int n)
{
    qsort(v, (size_t)n, sizeof(double), cmp_double);
    return v[n / 2];
}

static size_t clamp(size_t x, size_t lo, size_t hi)
{
    return x < lo ? lo : (x > hi ? hi : x);
}

static void *xmalloc(size_t size)
{
    void *p = malloc(size);
    if (p == NULL) {
        fprintf(stderr, "memoire insuffisante\n");
        exit(1);
    }
    return p;
}

static int *permutation(size_t n)
{
    int *p = xmalloc(n * sizeof(int));
    for (size_t i = 0; i < n; i++)
        p[i] = (int)i;
    for (size_t i = n - 1; i > 0; i--) {
        size_t j = (size_t)(rng() % (i + 1));
        int tmp = p[i];
        p[i] = p[j];
        p[j] = tmp;
    }
    return p;
}

static int *random_values(size_t count, size_t n)
{
    int *v = xmalloc(count * sizeof(int));
    for (size_t i = 0; i < count; i++)
        v[i] = (int)(rng() % n);
    return v;
}

static void fill(Table *t, size_t n, const int *keys)
{
    for (size_t i = 0; i < n; i++) {
        Value v[] = {
            val_int((int32_t)i),
            val_int(keys[i]),
            val_int(keys[i] % 100),
            val_text(names[i % NB_NAMES]),
        };
        if (insert_row(t, v) < 0) {
            fprintf(stderr, "insertion impossible\n");
            exit(1);
        }
    }
}

static Table *new_table(StorageKind kind)
{
    Table *t = create_table_ext("bench", cols, 4, kind);
    if (t == NULL) {
        fprintf(stderr, "creation de table impossible\n");
        exit(1);
    }
    return t;
}

static Table *build(size_t n, StorageKind kind, const int *keys)
{
    Table *t = new_table(kind);
    fill(t, n, keys);
    return t;
}

static void add_index(Table *t, const char *col, IndexKind kind)
{
    if (create_index(t, col, kind) != 0) {
        fprintf(stderr, "create_index impossible\n");
        exit(1);
    }
}

static FILE *open_csv(const char *dir, const char *name, const char *header)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *f = fopen(path, "w");
    if (f == NULL) {
        fprintf(stderr, "impossible d'ouvrir %s\n", path);
        exit(1);
    }
    fprintf(f, "%s\n", header);
    return f;
}

static void exec_select(const Table *t, const Predicate *p)
{
    ResultSet *rs = select_values(t, p, 1, 0);
    if (rs == NULL) {
        fprintf(stderr, "requete invalide\n");
        exit(1);
    }
    sink += (long)rs->count;
    free_result(rs);
}

static double run_select(const Table *t, const Predicate *p)
{
    double t0 = now_ms();
    exec_select(t, p);
    return now_ms() - t0;
}

static double eq_ns(const Table *t, const char *col, const int *qv, size_t q)
{
    double times[REPS];
    for (int r = 0; r < REPS; r++) {
        double t0 = now_ms();
        for (size_t j = 0; j < q; j++) {
            Predicate p = pred(col, OP_EQ, val_int(qv[j]));
            exec_select(t, &p);
        }
        times[r] = (now_ms() - t0) * 1e6 / (double)q;
    }
    return median(times, REPS);
}

static double range_us(const Table *t, const char *col, const int *qv, size_t q, int width)
{
    double times[REPS];
    for (int r = 0; r < REPS; r++) {
        double t0 = now_ms();
        for (size_t j = 0; j < q; j++) {
            Predicate p = pred_between(col, val_int(qv[j]), val_int(qv[j] + width - 1));
            exec_select(t, &p);
        }
        times[r] = (now_ms() - t0) * 1e3 / (double)q;
    }
    return median(times, REPS);
}

static void bench_storage(const char *dir)
{
    FILE *f = open_csv(dir, "storage.csv", "n,variant,insert_ms,scan_ms,get_ns");
    const char *label[] = { "array", "list" };

    for (size_t s = 0; s < NB_SIZES; s++) {
        size_t n = sizes[s];
        int *keys = permutation(n);

        for (int k = 0; k < 2; k++) {
            StorageKind kind = k == 0 ? STORAGE_ARRAY : STORAGE_LIST;
            double times[REPS];
            Table *t = NULL;

            for (int r = 0; r < 3; r++) {
                free_table(t);
                double t0 = now_ms();
                t = build(n, kind, keys);
                times[r] = now_ms() - t0;
            }
            double insert_ms = median(times, 3);

            Predicate p = pred("age", OP_EQ, val_int(42));
            for (int r = 0; r < REPS; r++)
                times[r] = run_select(t, &p);
            double scan_ms = median(times, REPS);

            size_t m = kind == STORAGE_ARRAY ? 100000 : clamp(50000000 / n, 20, 100000);
            int *ids = random_values(m, n);
            for (int r = 0; r < REPS; r++) {
                long acc = 0;
                double t0 = now_ms();
                for (size_t j = 0; j < m; j++)
                    acc += row_get_int(t, get_row(t, (size_t)ids[j]), 0);
                times[r] = (now_ms() - t0) * 1e6 / (double)m;
                sink += acc;
            }
            double get_ns = median(times, REPS);
            free(ids);
            free_table(t);

            fprintf(f, "%zu,%s,%.3f,%.3f,%.1f\n", n, label[k], insert_ms, scan_ms, get_ns);
            printf("storage  n=%-8zu %-6s insert=%9.2f ms  scan=%8.3f ms  get=%10.1f ns\n",
                   n, label[k], insert_ms, scan_ms, get_ns);
        }
        free(keys);
    }
    fclose(f);
}

static void bench_lookup(const char *dir)
{
    FILE *f = open_csv(dir, "lookup.csv", "n,variant,ns_per_query");

    for (size_t s = 0; s < NB_SIZES; s++) {
        size_t n = sizes[s];
        int *keys = permutation(n);
        size_t q_idx = 10000;
        size_t q_scan = clamp(20000000 / n, 5, 1000);
        int *qv = random_values(q_idx, n);

        struct { const char *label; const char *col; int kind; StorageKind storage; } variants[] = {
            { "scan",       "key", -1,         STORAGE_ARRAY },
            { "hash",       "key", INDEX_HASH, STORAGE_ARRAY },
            { "avl",        "key", INDEX_AVL,  STORAGE_ARRAY },
            { "bst",        "key", INDEX_BST,  STORAGE_ARRAY },
            { "avl_sorted", "id",  INDEX_AVL,  STORAGE_ARRAY },
            { "bst_sorted", "id",  INDEX_BST,  STORAGE_ARRAY },
            { "hash_list",  "key", INDEX_HASH, STORAGE_LIST },
        };

        for (size_t v = 0; v < sizeof(variants) / sizeof(variants[0]); v++) {
            if (variants[v].kind == INDEX_BST && strcmp(variants[v].col, "id") == 0 && n > BST_SORTED_MAX)
                continue;
            Table *t = build(n, variants[v].storage, keys);
            size_t q = q_idx;
            if (variants[v].kind < 0)
                q = q_scan;
            else
                add_index(t, variants[v].col, (IndexKind)variants[v].kind);
            if (variants[v].storage == STORAGE_LIST)
                q = clamp(50000000 / n, 20, q_idx);

            double ns = eq_ns(t, variants[v].col, qv, q);
            fprintf(f, "%zu,%s,%.1f\n", n, variants[v].label, ns);
            printf("lookup   n=%-8zu %-11s %12.1f ns/requete\n", n, variants[v].label, ns);
            free_table(t);
        }
        free(qv);
        free(keys);
    }
    fclose(f);
}

static void bench_range(const char *dir)
{
    FILE *f = open_csv(dir, "range.csv", "n,variant,us_per_query");

    for (size_t s = 0; s < NB_SIZES; s++) {
        size_t n = sizes[s];
        int width = (int)(n / 100 > 0 ? n / 100 : 1);
        int *keys = permutation(n);
        int *qv = random_values(1000, n - (size_t)width);

        struct { const char *label; const char *col; int kind; } variants[] = {
            { "scan",       "key", -1 },
            { "avl",        "key", INDEX_AVL },
            { "bst",        "key", INDEX_BST },
            { "avl_sorted", "id",  INDEX_AVL },
            { "bst_sorted", "id",  INDEX_BST },
        };

        for (size_t v = 0; v < sizeof(variants) / sizeof(variants[0]); v++) {
            if (variants[v].kind == INDEX_BST && strcmp(variants[v].col, "id") == 0 && n > BST_SORTED_MAX)
                continue;
            Table *t = build(n, STORAGE_ARRAY, keys);
            size_t q = 1000;
            if (variants[v].kind < 0)
                q = clamp(20000000 / n, 5, 1000);
            else
                add_index(t, variants[v].col, (IndexKind)variants[v].kind);

            double us = range_us(t, variants[v].col, qv, q, width);
            fprintf(f, "%zu,%s,%.3f\n", n, variants[v].label, us);
            printf("range    n=%-8zu %-11s %12.3f us/requete\n", n, variants[v].label, us);
            free_table(t);
        }
        free(qv);
        free(keys);
    }
    fclose(f);
}

static void bench_build(const char *dir)
{
    FILE *f = open_csv(dir, "build.csv", "n,variant,ms");

    struct { const char *label; const char *col; IndexKind kind; } variants[] = {
        { "hash",       "key", INDEX_HASH },
        { "avl",        "key", INDEX_AVL },
        { "bst",        "key", INDEX_BST },
        { "avl_sorted", "id",  INDEX_AVL },
        { "bst_sorted", "id",  INDEX_BST },
    };

    for (size_t s = 0; s < NB_SIZES; s++) {
        size_t n = sizes[s];
        int *keys = permutation(n);

        for (size_t v = 0; v < sizeof(variants) / sizeof(variants[0]); v++) {
            if (variants[v].kind == INDEX_BST && strcmp(variants[v].col, "id") == 0 && n > BST_SORTED_MAX)
                continue;
            double times[3];
            for (int r = 0; r < 3; r++) {
                Table *t = build(n, STORAGE_ARRAY, keys);
                double t0 = now_ms();
                add_index(t, variants[v].col, variants[v].kind);
                times[r] = now_ms() - t0;
                free_table(t);
            }
            double ms = median(times, 3);
            fprintf(f, "%zu,%s,%.3f\n", n, variants[v].label, ms);
            printf("build    n=%-8zu %-11s %12.3f ms\n", n, variants[v].label, ms);
        }
        free(keys);
    }
    fclose(f);
}

static void bench_insert(const char *dir)
{
    FILE *f = open_csv(dir, "insert.csv", "n,variant,ns_per_insert");
    const char *label[] = { "aucun", "hash", "avl", "hash+avl" };

    for (size_t s = 0; s < NB_SIZES; s++) {
        size_t n = sizes[s];
        int *keys = permutation(n);

        for (int v = 0; v < 4; v++) {
            double times[3];
            for (int r = 0; r < 3; r++) {
                Table *t = new_table(STORAGE_ARRAY);
                if (v == 1 || v == 3)
                    add_index(t, "key", INDEX_HASH);
                if (v == 2 || v == 3)
                    add_index(t, "key", INDEX_AVL);
                double t0 = now_ms();
                fill(t, n, keys);
                times[r] = (now_ms() - t0) * 1e6 / (double)n;
                free_table(t);
            }
            double ns = median(times, 3);
            fprintf(f, "%zu,%s,%.1f\n", n, label[v], ns);
            printf("insert   n=%-8zu %-9s %10.1f ns/insertion\n", n, label[v], ns);
        }
        free(keys);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "results";
    const char *only = argc > 2 ? argv[2] : NULL;

    for (int i = 0; i < NB_NAMES; i++)
        snprintf(names[i], sizeof(names[i]), "user%d", i);

    if (only == NULL || strcmp(only, "storage") == 0)
        bench_storage(dir);
    if (only == NULL || strcmp(only, "lookup") == 0)
        bench_lookup(dir);
    if (only == NULL || strcmp(only, "range") == 0)
        bench_range(dir);
    if (only == NULL || strcmp(only, "build") == 0)
        bench_build(dir);
    if (only == NULL || strcmp(only, "insert") == 0)
        bench_insert(dir);

    printf("resultats ecrits dans %s/\n", dir);
    return 0;
}
