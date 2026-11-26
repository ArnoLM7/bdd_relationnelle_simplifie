#ifndef STORAGE_H
#define STORAGE_H

#include <stddef.h>

typedef enum {
    STORAGE_ARRAY,
    STORAGE_LIST
} StorageKind;

typedef struct RowNode {
    struct RowNode *next;
    unsigned char data[];
} RowNode;

typedef struct {
    StorageKind kind;
    size_t row_size;
    size_t count;
    unsigned char *data;
    size_t capacity;
    RowNode *head;
    RowNode *tail;
} RowStore;

typedef struct {
    const RowStore *rs;
    size_t id;
    const RowNode *node;
} RowCursor;

int rowstore_init(RowStore *rs, size_t row_size, StorageKind kind);
void rowstore_free(RowStore *rs);
unsigned char *rowstore_append(RowStore *rs);
unsigned char *rowstore_get(const RowStore *rs, size_t id);

void rowstore_cursor(const RowStore *rs, RowCursor *c);
const unsigned char *rowstore_next(RowCursor *c);

#endif
