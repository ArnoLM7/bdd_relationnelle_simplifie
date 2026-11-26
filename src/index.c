#include "index.h"

#include <stdlib.h>

static Index *index_new(size_t col, IndexKind kind)
{
    Index *idx = malloc(sizeof(*idx));
    if (idx == NULL)
        return NULL;

    idx->col = col;
    idx->kind = kind;

    int ok = 0;
    switch (kind) {
    case INDEX_HASH:
        idx->impl.hash = hash_create();
        ok = idx->impl.hash != NULL;
        break;
    case INDEX_AVL:
        idx->impl.avl = avl_create();
        ok = idx->impl.avl != NULL;
        break;
    case INDEX_BST:
        idx->impl.bst = bst_create();
        ok = idx->impl.bst != NULL;
        break;
    }

    if (!ok) {
        free(idx);
        return NULL;
    }
    return idx;
}

void index_free(Index *idx)
{
    if (idx == NULL)
        return;
    switch (idx->kind) {
    case INDEX_HASH:
        hash_free(idx->impl.hash);
        break;
    case INDEX_AVL:
        avl_free(idx->impl.avl);
        break;
    case INDEX_BST:
        bst_free(idx->impl.bst);
        break;
    }
    free(idx);
}

int index_insert(Index *idx, const Value *key, size_t row_id)
{
    switch (idx->kind) {
    case INDEX_HASH:
        return hash_insert(idx->impl.hash, key, row_id);
    case INDEX_AVL:
        return avl_insert(idx->impl.avl, key, row_id);
    case INDEX_BST:
        return bst_insert(idx->impl.bst, key, row_id);
    }
    return -1;
}

int index_is_ordered(const Index *idx)
{
    return idx->kind == INDEX_AVL || idx->kind == INDEX_BST;
}

const IdList *index_find(const Index *idx, const Value *key)
{
    switch (idx->kind) {
    case INDEX_HASH:
        return hash_find(idx->impl.hash, key);
    case INDEX_AVL:
        return avl_find(idx->impl.avl, key);
    case INDEX_BST:
        return bst_find(idx->impl.bst, key);
    }
    return NULL;
}

int index_range(const Index *idx, const Value *low, int low_incl,
                const Value *high, int high_incl, IdList *out)
{
    switch (idx->kind) {
    case INDEX_AVL:
        return avl_range(idx->impl.avl, low, low_incl, high, high_incl, out);
    case INDEX_BST:
        return bst_range(idx->impl.bst, low, low_incl, high, high_incl, out);
    case INDEX_HASH:
        break;
    }
    return -1;
}

const Index *table_find_index(const Table *t, size_t col, IndexKind kind)
{
    for (size_t i = 0; i < t->nindexes; i++) {
        if (t->indexes[i]->col == col && t->indexes[i]->kind == kind)
            return t->indexes[i];
    }
    return NULL;
}

int create_index(Table *t, const char *col, IndexKind kind)
{
    if (t == NULL || col == NULL)
        return -1;
    if (kind != INDEX_HASH && kind != INDEX_AVL && kind != INDEX_BST)
        return -1;

    int c = schema_find_column(t->schema, col);
    if (c < 0)
        return -1;
    if (table_find_index(t, (size_t)c, kind) != NULL)
        return -1;

    Index *idx = index_new((size_t)c, kind);
    if (idx == NULL)
        return -1;

    RowCursor cur;
    rowstore_cursor(&t->rows, &cur);
    const unsigned char *row;
    size_t id = 0;
    while ((row = rowstore_next(&cur)) != NULL) {
        Value key = row_get_value(t, row, (size_t)c);
        if (index_insert(idx, &key, id) != 0) {
            index_free(idx);
            return -1;
        }
        id++;
    }

    Index **tmp = realloc(t->indexes, (t->nindexes + 1) * sizeof(Index *));
    if (tmp == NULL) {
        index_free(idx);
        return -1;
    }
    t->indexes = tmp;
    t->indexes[t->nindexes++] = idx;
    return 0;
}

const char *index_kind_name(IndexKind kind)
{
    switch (kind) {
    case INDEX_HASH:
        return "HASH";
    case INDEX_AVL:
        return "AVL";
    case INDEX_BST:
        return "BST";
    }
    return "?";
}
