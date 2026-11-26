#include "storage.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define INITIAL_CAPACITY 16

int rowstore_init(RowStore *rs, size_t row_size, StorageKind kind)
{
    if (rs == NULL || row_size == 0)
        return -1;
    if (kind != STORAGE_ARRAY && kind != STORAGE_LIST)
        return -1;
    rs->kind = kind;
    rs->row_size = row_size;
    rs->count = 0;
    rs->data = NULL;
    rs->capacity = 0;
    rs->head = NULL;
    rs->tail = NULL;
    return 0;
}

void rowstore_free(RowStore *rs)
{
    if (rs == NULL)
        return;
    free(rs->data);
    rs->data = NULL;
    rs->capacity = 0;

    RowNode *n = rs->head;
    while (n != NULL) {
        RowNode *next = n->next;
        free(n);
        n = next;
    }
    rs->head = NULL;
    rs->tail = NULL;
    rs->count = 0;
}

static int array_grow(RowStore *rs)
{
    size_t new_cap = rs->capacity ? rs->capacity * 2 : INITIAL_CAPACITY;
    if (new_cap > SIZE_MAX / rs->row_size)
        return -1;

    unsigned char *tmp = realloc(rs->data, new_cap * rs->row_size);
    if (tmp == NULL)
        return -1;

    rs->data = tmp;
    rs->capacity = new_cap;
    return 0;
}

static unsigned char *array_append(RowStore *rs)
{
    if (rs->count == rs->capacity && array_grow(rs) != 0)
        return NULL;

    unsigned char *row = rs->data + rs->count * rs->row_size;
    memset(row, 0, rs->row_size);
    rs->count++;
    return row;
}

static unsigned char *list_append(RowStore *rs)
{
    RowNode *n = malloc(sizeof(RowNode) + rs->row_size);
    if (n == NULL)
        return NULL;
    n->next = NULL;
    memset(n->data, 0, rs->row_size);

    if (rs->tail == NULL)
        rs->head = n;
    else
        rs->tail->next = n;
    rs->tail = n;
    rs->count++;
    return n->data;
}

unsigned char *rowstore_append(RowStore *rs)
{
    if (rs->kind == STORAGE_LIST)
        return list_append(rs);
    return array_append(rs);
}

unsigned char *rowstore_get(const RowStore *rs, size_t id)
{
    if (id >= rs->count)
        return NULL;
    if (rs->kind == STORAGE_ARRAY)
        return rs->data + id * rs->row_size;

    RowNode *n = rs->head;
    for (size_t i = 0; i < id; i++)
        n = n->next;
    return n->data;
}

void rowstore_cursor(const RowStore *rs, RowCursor *c)
{
    c->rs = rs;
    c->id = 0;
    c->node = rs->head;
}

const unsigned char *rowstore_next(RowCursor *c)
{
    if (c->id >= c->rs->count)
        return NULL;

    const unsigned char *row;
    if (c->rs->kind == STORAGE_ARRAY) {
        row = c->rs->data + c->id * c->rs->row_size;
    } else {
        row = c->node->data;
        c->node = c->node->next;
    }
    c->id++;
    return row;
}
