#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "index.h"
#include "query.h"
#include "table.h"

#define N 3000

static ColumnDef cols[] = {
    { "id",   COL_INT,  0 },
    { "key",  COL_INT,  0 },
    { "age",  COL_INT,  0 },
    { "name", COL_TEXT, 15 },
};

static int key_of(int i)
{
    return (int)(((long)i * 7919) % N);
}

static Table *make_table(StorageKind storage)
{
    Table *t = create_table_ext("people", cols, 4, storage);
    assert(t != NULL);
    char name[16];
    for (int i = 0; i < N; i++) {
        snprintf(name, sizeof(name), "n%d", i % 97);
        Value v[] = { val_int(i), val_int(key_of(i)), val_int(18 + i % 40), val_text(name) };
        assert(insert_row(t, v) == i);
    }
    return t;
}

static int cmp_size(const void *a, const void *b)
{
    size_t x = *(const size_t *)a;
    size_t y = *(const size_t *)b;
    return (x > y) - (x < y);
}

static void assert_same(ResultSet *a, ResultSet *b)
{
    assert(a != NULL && b != NULL);
    assert(a->count == b->count);
    if (a->count == 0)
        return;
    qsort(a->row_ids, a->count, sizeof(size_t), cmp_size);
    qsort(b->row_ids, b->count, sizeof(size_t), cmp_size);
    for (size_t i = 0; i < a->count; i++)
        assert(a->row_ids[i] == b->row_ids[i]);
}

static void test_list_storage(void)
{
    Table *arr = make_table(STORAGE_ARRAY);
    Table *lst = make_table(STORAGE_LIST);

    assert(lst->rows.kind == STORAGE_LIST);
    assert(table_row_count(lst) == N);
    for (int i = 0; i < N; i += 101) {
        const unsigned char *row = get_row(lst, (size_t)i);
        assert(row_get_int(lst, row, 0) == i);
        assert(row_get_int(lst, row, 1) == key_of(i));
    }
    assert(get_row(lst, N) == NULL);

    RowCursor cur;
    rowstore_cursor(&lst->rows, &cur);
    size_t seen = 0;
    const unsigned char *row;
    while ((row = rowstore_next(&cur)) != NULL) {
        assert(row_get_int(lst, row, 0) == (int)seen);
        seen++;
    }
    assert(seen == N);

    Predicate queries[][2] = {
        { pred("age", OP_EQ, val_int(30)), pred("name", OP_NE, val_text("n5")) },
        { pred_between("key", val_int(100), val_int(400)), pred("age", OP_LT, val_int(40)) },
        { pred("name", OP_EQ, val_text("n42")), pred("id", OP_GE, val_int(1000)) },
    };
    for (size_t q = 0; q < 3; q++) {
        ResultSet *a = select_values(arr, queries[q], 2, 0);
        ResultSet *b = select_values(lst, queries[q], 2, 0);
        assert_same(a, b);
        free_result(a);
        free_result(b);
    }

    assert(create_index(lst, "key", INDEX_AVL) == 0);
    assert(create_index(lst, "name", INDEX_HASH) == 0);
    for (size_t q = 0; q < 3; q++) {
        ResultSet *a = select_values(arr, queries[q], 2, 0);
        ResultSet *b = select_values(lst, queries[q], 2, 0);
        assert_same(a, b);
        free_result(a);
        free_result(b);
    }

    free_table(arr);
    free_table(lst);
}

static void test_bst_degenerate(void)
{
    BstIndex *b = bst_create();
    const int n = 20000;
    for (int i = 0; i < n; i++) {
        Value k = val_int(i);
        assert(bst_insert(b, &k, (size_t)i) == 0);
    }
    assert(b->nkeys == (size_t)n);
    assert(bst_height(b) == (size_t)n);

    Value k = val_int(n - 1);
    const IdList *l = bst_find(b, &k);
    assert(l != NULL && l->ids[0] == (size_t)(n - 1));

    Value lo = val_int(100), hi = val_int(199);
    IdList out = { NULL, 0, 0 };
    assert(bst_range(b, &lo, 1, &hi, 1, &out) == 0);
    assert(out.count == 100);
    for (size_t i = 0; i < out.count; i++)
        assert(out.ids[i] == 100 + i);
    idlist_free(&out);

    bst_free(b);
}

static void test_bst_matches_avl(void)
{
    BstIndex *b = bst_create();
    AvlIndex *a = avl_create();
    for (int i = 0; i < N; i++) {
        Value k = val_int(key_of(i) % 500);
        assert(bst_insert(b, &k, (size_t)i) == 0);
        assert(avl_insert(a, &k, (size_t)i) == 0);
    }
    assert(b->nkeys == 500 && a->nkeys == 500);
    assert(bst_height(b) < 100);

    struct { int lo, li, hi, hiinc, has_lo, has_hi; } cases[] = {
        { 10, 1, 20, 1, 1, 1 },
        { 10, 0, 20, 0, 1, 1 },
        { 0, 0, 50, 0, 0, 1 },
        { 450, 1, 0, 0, 1, 0 },
        { 499, 0, 0, 0, 1, 0 },
        { 300, 1, 300, 1, 1, 1 },
        { 0, 0, 0, 0, 0, 0 },
    };
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        Value lo = val_int(cases[c].lo), hi = val_int(cases[c].hi);
        IdList x = { NULL, 0, 0 }, y = { NULL, 0, 0 };
        assert(bst_range(b, cases[c].has_lo ? &lo : NULL, cases[c].li,
                         cases[c].has_hi ? &hi : NULL, cases[c].hiinc, &x) == 0);
        assert(avl_range(a, cases[c].has_lo ? &lo : NULL, cases[c].li,
                         cases[c].has_hi ? &hi : NULL, cases[c].hiinc, &y) == 0);
        assert(x.count == y.count);
        for (size_t i = 0; i < x.count; i++)
            assert(x.ids[i] == y.ids[i]);
        idlist_free(&x);
        idlist_free(&y);
    }

    Value missing = val_int(1000);
    assert(bst_find(b, &missing) == NULL);

    bst_free(b);
    avl_free(a);
}

static void test_planner_bst(void)
{
    Table *plain = make_table(STORAGE_ARRAY);
    Table *t = make_table(STORAGE_ARRAY);
    assert(create_index(t, "key", INDEX_BST) == 0);

    Predicate p[] = { pred_between("key", val_int(50), val_int(150)) };
    ResultSet *a = select_values(plain, p, 1, 0);
    ResultSet *b = select_values(t, p, 1, 0);
    assert(b->plan == PLAN_BST);
    assert(b->examined == 101);
    assert_same(a, b);
    free_result(a);
    free_result(b);

    assert(create_index(t, "key", INDEX_AVL) == 0);
    b = select_values(t, p, 1, 0);
    assert(b->plan == PLAN_AVL);
    free_result(b);

    free_table(plain);
    free_table(t);
}

int main(void)
{
    test_list_storage();
    test_bst_degenerate();
    test_bst_matches_avl();
    test_planner_bst();
    printf("test_variants : OK\n");
    return 0;
}
