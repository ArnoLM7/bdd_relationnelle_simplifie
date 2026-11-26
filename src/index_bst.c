#include "index_bst.h"

#include <stdlib.h>

typedef struct {
    const BstNode **items;
    size_t count;
    size_t capacity;
} NodeStack;

static int stack_push(NodeStack *s, const BstNode *n)
{
    if (s->count == s->capacity) {
        size_t new_cap = s->capacity ? s->capacity * 2 : 64;
        const BstNode **tmp = realloc(s->items, new_cap * sizeof(*tmp));
        if (tmp == NULL)
            return -1;
        s->items = tmp;
        s->capacity = new_cap;
    }
    s->items[s->count++] = n;
    return 0;
}

BstIndex *bst_create(void)
{
    BstIndex *b = malloc(sizeof(*b));
    if (b == NULL)
        return NULL;
    b->root = NULL;
    b->nkeys = 0;
    return b;
}

void bst_free(BstIndex *b)
{
    if (b == NULL)
        return;

    BstNode *n = b->root;
    while (n != NULL) {
        if (n->left != NULL) {
            BstNode *l = n->left;
            n->left = l->right;
            l->right = n;
            n = l;
        } else {
            BstNode *next = n->right;
            value_release(&n->key);
            idlist_free(&n->ids);
            free(n);
            n = next;
        }
    }
    free(b);
}

static BstNode *new_node(const Value *key, size_t row_id)
{
    BstNode *n = calloc(1, sizeof(*n));
    if (n == NULL)
        return NULL;
    if (value_dup(&n->key, key) != 0) {
        free(n);
        return NULL;
    }
    if (idlist_push(&n->ids, row_id) != 0) {
        value_release(&n->key);
        free(n);
        return NULL;
    }
    return n;
}

int bst_insert(BstIndex *b, const Value *key, size_t row_id)
{
    BstNode **link = &b->root;
    while (*link != NULL) {
        int c = value_compare(key, &(*link)->key);
        if (c == 0)
            return idlist_push(&(*link)->ids, row_id);
        link = c < 0 ? &(*link)->left : &(*link)->right;
    }

    BstNode *n = new_node(key, row_id);
    if (n == NULL)
        return -1;
    *link = n;
    b->nkeys++;
    return 0;
}

const IdList *bst_find(const BstIndex *b, const Value *key)
{
    const BstNode *n = b->root;
    while (n != NULL) {
        int c = value_compare(key, &n->key);
        if (c == 0)
            return &n->ids;
        n = c < 0 ? n->left : n->right;
    }
    return NULL;
}

int bst_range(const BstIndex *b, const Value *low, int low_incl,
              const Value *high, int high_incl, IdList *out)
{
    NodeStack s = { NULL, 0, 0 };
    const BstNode *n = b->root;
    int ret = 0;

    while (n != NULL || s.count > 0) {
        while (n != NULL) {
            int cl = low ? value_compare(&n->key, low) : 1;
            if (cl > 0) {
                if (stack_push(&s, n) != 0) {
                    ret = -1;
                    goto done;
                }
                n = n->left;
            } else {
                if (cl == 0 && low_incl && stack_push(&s, n) != 0) {
                    ret = -1;
                    goto done;
                }
                n = cl == 0 && low_incl ? NULL : n->right;
            }
        }
        if (s.count == 0)
            break;

        n = s.items[--s.count];
        int ch = high ? value_compare(&n->key, high) : -1;
        if (ch > 0 || (ch == 0 && !high_incl))
            break;

        for (size_t i = 0; i < n->ids.count; i++) {
            if (idlist_push(out, n->ids.ids[i]) != 0) {
                ret = -1;
                goto done;
            }
        }
        n = n->right;
    }

done:
    free(s.items);
    return ret;
}

size_t bst_height(const BstIndex *b)
{
    if (b->root == NULL)
        return 0;

    const BstNode **level = malloc(b->nkeys * sizeof(*level));
    if (level == NULL)
        return 0;

    size_t head = 0, tail = 0, height = 0;
    level[tail++] = b->root;
    while (head < tail) {
        size_t end = tail;
        height++;
        while (head < end) {
            const BstNode *n = level[head++];
            if (n->left)
                level[tail++] = n->left;
            if (n->right)
                level[tail++] = n->right;
        }
    }
    free(level);
    return height;
}
