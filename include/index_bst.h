#ifndef INDEX_BST_H
#define INDEX_BST_H

#include <stddef.h>

#include "idlist.h"
#include "value.h"

typedef struct BstNode {
    Value key;
    IdList ids;
    struct BstNode *left;
    struct BstNode *right;
} BstNode;

typedef struct {
    BstNode *root;
    size_t nkeys;
} BstIndex;

BstIndex *bst_create(void);
void bst_free(BstIndex *b);
int bst_insert(BstIndex *b, const Value *key, size_t row_id);
const IdList *bst_find(const BstIndex *b, const Value *key);
int bst_range(const BstIndex *b, const Value *low, int low_incl,
              const Value *high, int high_incl, IdList *out);
size_t bst_height(const BstIndex *b);

#endif
