#define _POSIX_C_SOURCE 200809L

#include "shell.h"

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include "display.h"
#include "index.h"
#include "query.h"
#include "table.h"

#define MAX_TABLES 16
#define MAX_TOKENS 128
#define MAX_LINE 2048
#define MAX_PREDS 16
#define SHOW_MAX 20

typedef struct {
    Table *t;
} Entry;

static Entry tables[MAX_TABLES];
static int echo_input;
static uint64_t rng_state = 0x9E3779B97F4A7C15ULL;

static char *tok[MAX_TOKENS];
static int ntok;
static char tokbuf[MAX_LINE * 2];

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec / 1e6;
}

static void print_duration(double ms)
{
    if (ms < 1.0)
        printf("%.1f us", ms * 1000.0);
    else if (ms < 1000.0)
        printf("%.2f ms", ms);
    else
        printf("%.2f s", ms / 1000.0);
}

static uint64_t rng(void)
{
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return rng_state * 0x2545F4914F6CDD1DULL;
}

static int is_op_char(char c)
{
    return c == '<' || c == '>' || c == '=' || c == '!';
}

static int is_sep(char c)
{
    return c == ',' || c == '(' || c == ')' || c == ';';
}

static int tokenize(const char *line)
{
    char *out = tokbuf;
    const char *p = line;
    ntok = 0;

    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
            p++;
        if (*p == '\0' || *p == '#')
            break;
        if (ntok == MAX_TOKENS)
            return -1;

        tok[ntok++] = out;
        if (*p == '"' || *p == '\'') {
            char q = *p++;
            while (*p && *p != q)
                *out++ = *p++;
            if (*p != q)
                return -1;
            p++;
        } else if (is_op_char(*p)) {
            while (is_op_char(*p))
                *out++ = *p++;
        } else if (is_sep(*p)) {
            *out++ = *p++;
        } else {
            while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r' &&
                   !is_op_char(*p) && !is_sep(*p) && *p != '"' && *p != '\'')
                *out++ = *p++;
        }
        *out++ = '\0';
    }
    return 0;
}

static int is_kw(const char *s, const char *kw)
{
    return s != NULL && strcasecmp(s, kw) == 0;
}

static Table *find_table(const char *name)
{
    for (int i = 0; i < MAX_TABLES; i++) {
        if (tables[i].t != NULL && strcmp(tables[i].t->name, name) == 0)
            return tables[i].t;
    }
    return NULL;
}

static int add_table(Table *t)
{
    for (int i = 0; i < MAX_TABLES; i++) {
        if (tables[i].t == NULL) {
            tables[i].t = t;
            return 0;
        }
    }
    return -1;
}

static Table *need_table(const char *name)
{
    if (name == NULL) {
        printf("erreur : nom de table manquant\n");
        return NULL;
    }
    Table *t = find_table(name);
    if (t == NULL)
        printf("erreur : la table '%s' n'existe pas (commande tables pour la liste)\n", name);
    return t;
}

static int parse_value(const char *s, ColType type, Value *out)
{
    char *end;
    switch (type) {
    case COL_INT: {
        errno = 0;
        long x = strtol(s, &end, 10);
        if (*s == '\0' || *end != '\0' || errno != 0 || x < INT32_MIN || x > INT32_MAX)
            return -1;
        *out = val_int((int32_t)x);
        return 0;
    }
    case COL_FLOAT: {
        double x = strtod(s, &end);
        if (*s == '\0' || *end != '\0')
            return -1;
        *out = val_float(x);
        return 0;
    }
    case COL_TEXT:
        *out = val_text(s);
        return 0;
    }
    return -1;
}

static void cmd_help(void)
{
    printf("Commandes (mots-cles insensibles a la casse, texte entre guillemets si espaces) :\n"
           "  create <table> <col>:<type> ...   types : int, float, text(N)   option : list\n"
           "        ex : create users id:int age:int score:float name:text(31)\n"
           "  insert <table> <v1> <v2> ...       ex : insert users 1 21 14.5 Alice\n"
           "  gen <table> <n> [list]             table (id, key, age, name) de n lignes,\n"
           "                                     id trie, key aleatoire\n"
           "  index <table> <col> hash|avl|bst   cree un index\n"
           "  select <cols|*> from <table> [where <cond> [and <cond>]...] [limit <n>]\n"
           "        conditions : =  !=  <  <=  >  >=  between <a> and <b>\n"
           "        ex : select name, age from users where age between 19 and 21 and score >= 12\n"
           "  show <table>                       affiche la table (%d lignes max)\n"
           "  schema <table>                     colonnes, offsets, row_size, index\n"
           "  tables                             liste des tables\n"
           "  drop <table>                       supprime une table\n"
           "  help | quit\n", SHOW_MAX);
}

static void cmd_create(void)
{
    if (ntok < 3) {
        printf("usage : create <table> <col>:<type> ...\n");
        return;
    }
    if (find_table(tok[1]) != NULL) {
        printf("erreur : la table '%s' existe deja\n", tok[1]);
        return;
    }

    ColumnDef defs[MAX_TOKENS];
    char names[MAX_TOKENS][MAX_NAME_LEN];
    size_t n = 0;
    StorageKind storage = STORAGE_ARRAY;

    for (int i = 2; i < ntok; i++) {
        if (is_sep(tok[i][0]))
            continue;
        if (is_kw(tok[i], "list")) {
            storage = STORAGE_LIST;
            continue;
        }
        char *colon = strchr(tok[i], ':');
        if (colon == NULL || (size_t)(colon - tok[i]) >= MAX_NAME_LEN) {
            printf("erreur : '%s' doit etre de la forme nom:type\n", tok[i]);
            return;
        }
        memcpy(names[n], tok[i], (size_t)(colon - tok[i]));
        names[n][colon - tok[i]] = '\0';
        const char *type = colon + 1;

        defs[n].name = names[n];
        defs[n].text_len = 0;
        if (is_kw(type, "int")) {
            defs[n].type = COL_INT;
        } else if (is_kw(type, "float")) {
            defs[n].type = COL_FLOAT;
        } else if (is_kw(type, "text")) {
            int len = 32;
            defs[n].type = COL_TEXT;
            if (i + 3 < ntok && tok[i + 1][0] == '(' && tok[i + 3][0] == ')') {
                len = atoi(tok[i + 2]);
                i += 3;
            }
            if (len <= 0) {
                printf("erreur : longueur de texte invalide pour %s\n", names[n]);
                return;
            }
            defs[n].text_len = (size_t)len;
        } else {
            printf("erreur : type inconnu '%s' (int, float, text(N))\n", type);
            return;
        }
        n++;
    }

    Table *t = create_table_ext(tok[1], defs, n, storage);
    if (t == NULL) {
        printf("erreur : schema invalide (nom en double, nom trop long ou aucune colonne)\n");
        return;
    }
    if (add_table(t) != 0) {
        printf("erreur : trop de tables\n");
        free_table(t);
        return;
    }
    printf("table creee (stockage %s) : ", storage == STORAGE_LIST ? "liste chainee" : "tableau");
    print_schema(t, stdout);
}

static void cmd_insert(void)
{
    int start = 1;
    if (is_kw(tok[start], "into"))
        start++;
    Table *t = need_table(start < ntok ? tok[start] : NULL);
    if (t == NULL)
        return;

    const Schema *s = t->schema;
    Value values[MAX_TOKENS];
    size_t n = 0;

    for (int i = start + 1; i < ntok; i++) {
        if (is_sep(tok[i][0]) || is_kw(tok[i], "values"))
            continue;
        if (n == s->ncols) {
            printf("erreur : trop de valeurs (%zu colonnes attendues)\n", s->ncols);
            return;
        }
        if (parse_value(tok[i], s->cols[n].type, &values[n]) != 0) {
            printf("erreur : '%s' n'est pas un %s valide pour la colonne %s\n",
                   tok[i], coltype_name(s->cols[n].type), s->cols[n].name);
            return;
        }
        n++;
    }
    if (n != s->ncols) {
        printf("erreur : %zu valeur(s) donnee(s), %zu attendue(s)\n", n, s->ncols);
        return;
    }

    double t0 = now_ms();
    long id = insert_row(t, values);
    double dt = now_ms() - t0;
    if (id < 0) {
        printf("erreur : insertion refusee (texte trop long ?)\n");
        return;
    }
    printf("ligne inseree, row_id = %ld, %zu index mis a jour (", id, t->nindexes);
    print_duration(dt);
    printf(")\n");
}

static void cmd_gen(void)
{
    if (ntok < 3) {
        printf("usage : gen <table> <n> [list]\n");
        return;
    }
    if (find_table(tok[1]) != NULL) {
        printf("erreur : la table '%s' existe deja\n", tok[1]);
        return;
    }
    long n = atol(tok[2]);
    if (n <= 0 || n > 10000000) {
        printf("erreur : n doit etre entre 1 et 10000000\n");
        return;
    }
    StorageKind storage = ntok > 3 && is_kw(tok[3], "list") ? STORAGE_LIST : STORAGE_ARRAY;

    ColumnDef defs[] = {
        { "id",   COL_INT,  0 },
        { "key",  COL_INT,  0 },
        { "age",  COL_INT,  0 },
        { "name", COL_TEXT, 15 },
    };
    Table *t = create_table_ext(tok[1], defs, 4, storage);
    if (t == NULL || add_table(t) != 0) {
        printf("erreur : creation impossible\n");
        free_table(t);
        return;
    }

    int32_t *keys = malloc((size_t)n * sizeof(int32_t));
    if (keys == NULL) {
        printf("erreur : memoire insuffisante\n");
        return;
    }
    for (long i = 0; i < n; i++)
        keys[i] = (int32_t)i;
    for (long i = n - 1; i > 0; i--) {
        long j = (long)(rng() % (uint64_t)(i + 1));
        int32_t tmp = keys[i];
        keys[i] = keys[j];
        keys[j] = tmp;
    }

    char name[16];
    double t0 = now_ms();
    for (long i = 0; i < n; i++) {
        snprintf(name, sizeof(name), "user%ld", i % 1000);
        Value v[] = { val_int((int32_t)i), val_int(keys[i]), val_int(18 + keys[i] % 60), val_text(name) };
        insert_row(t, v);
    }
    double dt = now_ms() - t0;
    free(keys);

    printf("%ld lignes generees dans '%s' (stockage %s) en ", n, tok[1],
           storage == STORAGE_LIST ? "liste chainee" : "tableau");
    print_duration(dt);
    printf("\ncolonnes : id = 0..%ld (trie), key = permutation aleatoire, age = 18..77, name\n", n - 1);
}

static void cmd_index(void)
{
    if (ntok < 4) {
        printf("usage : index <table> <col> hash|avl|bst\n");
        return;
    }
    Table *t = need_table(tok[1]);
    if (t == NULL)
        return;

    IndexKind kind;
    if (is_kw(tok[3], "hash"))
        kind = INDEX_HASH;
    else if (is_kw(tok[3], "avl"))
        kind = INDEX_AVL;
    else if (is_kw(tok[3], "bst"))
        kind = INDEX_BST;
    else {
        printf("erreur : type d'index inconnu '%s' (hash, avl, bst)\n", tok[3]);
        return;
    }

    int c = schema_find_column(t->schema, tok[2]);
    if (c < 0) {
        printf("erreur : colonne '%s' inconnue\n", tok[2]);
        return;
    }
    if (table_find_index(t, (size_t)c, kind) != NULL) {
        printf("erreur : un index %s existe deja sur %s\n", index_kind_name(kind), tok[2]);
        return;
    }

    double t0 = now_ms();
    int ret = create_index(t, tok[2], kind);
    double dt = now_ms() - t0;
    if (ret != 0) {
        printf("erreur : creation de l'index impossible\n");
        return;
    }

    const Index *idx = table_find_index(t, (size_t)c, kind);
    printf("index %s cree sur %s.%s en ", index_kind_name(kind), t->name, tok[2]);
    print_duration(dt);
    if (kind == INDEX_HASH)
        printf(" (%zu cles distinctes, %zu compartiments)\n", idx->impl.hash->nkeys, idx->impl.hash->nbuckets);
    else if (kind == INDEX_AVL)
        printf(" (%zu cles distinctes, hauteur %d)\n", idx->impl.avl->nkeys, avl_height(idx->impl.avl));
    else
        printf(" (%zu cles distinctes, hauteur %zu)\n", idx->impl.bst->nkeys, bst_height(idx->impl.bst));
}

static int parse_op(const char *s, Op *op)
{
    if (strcmp(s, "=") == 0 || strcmp(s, "==") == 0)
        *op = OP_EQ;
    else if (strcmp(s, "!=") == 0 || strcmp(s, "<>") == 0)
        *op = OP_NE;
    else if (strcmp(s, "<") == 0)
        *op = OP_LT;
    else if (strcmp(s, "<=") == 0)
        *op = OP_LE;
    else if (strcmp(s, ">") == 0)
        *op = OP_GT;
    else if (strcmp(s, ">=") == 0)
        *op = OP_GE;
    else if (is_kw(s, "between"))
        *op = OP_BETWEEN;
    else
        return -1;
    return 0;
}

static void show_result(const Table *t, const ResultSet *rs, const char **cols, size_t ncols)
{
    ResultSet view = *rs;
    if (view.count > SHOW_MAX)
        view.count = SHOW_MAX;
    print_result(t, &view, cols, ncols, stdout);
    if (rs->count > SHOW_MAX)
        printf("(affichage limite aux %d premieres lignes sur %zu)\n", SHOW_MAX, rs->count);
}

static void run_select(const Table *t, const Predicate *preds, size_t npreds,
                       const char **cols, size_t ncols, size_t limit)
{
    double t0 = now_ms();
    ResultSet *rs = select_values(t, preds, npreds, limit);
    double dt = now_ms() - t0;

    if (rs == NULL) {
        printf("erreur : requete invalide (colonne inconnue ou type incompatible)\n");
        return;
    }

    show_result(t, rs, cols, ncols);
    printf("plan : %s", plan_name(rs->plan));
    if (rs->plan != PLAN_SCAN)
        printf(" sur %s", t->schema->cols[rs->plan_col].name);
    printf(" | lignes examinees : %zu sur %zu | temps : ", rs->examined, table_row_count(t));
    print_duration(dt);
    printf("\n");
    free_result(rs);
}

static void cmd_select(void)
{
    const char *cols[MAX_TOKENS];
    size_t ncols = 0;
    int i = 1;

    while (i < ntok && !is_kw(tok[i], "from")) {
        if (strcmp(tok[i], "*") != 0 && !is_sep(tok[i][0]))
            cols[ncols++] = tok[i];
        i++;
    }
    if (i >= ntok - 1) {
        printf("usage : select <cols|*> from <table> [where ...] [limit n]\n");
        return;
    }
    Table *t = need_table(tok[++i]);
    if (t == NULL)
        return;
    i++;

    for (size_t k = 0; k < ncols; k++) {
        if (schema_find_column(t->schema, cols[k]) < 0) {
            printf("erreur : colonne '%s' inconnue\n", cols[k]);
            return;
        }
    }

    Predicate preds[MAX_PREDS];
    size_t npreds = 0;
    size_t limit = 0;

    if (i < ntok && is_kw(tok[i], "where")) {
        i++;
        for (;;) {
            if (i + 2 >= ntok) {
                printf("erreur : condition incomplete apres where\n");
                return;
            }
            if (npreds == MAX_PREDS) {
                printf("erreur : trop de conditions\n");
                return;
            }
            const char *col = tok[i];
            int c = schema_find_column(t->schema, col);
            if (c < 0) {
                printf("erreur : colonne '%s' inconnue\n", col);
                return;
            }
            ColType type = t->schema->cols[c].type;
            Op op;
            if (parse_op(tok[i + 1], &op) != 0) {
                printf("erreur : operateur inconnu '%s'\n", tok[i + 1]);
                return;
            }

            Value v1, v2;
            if (parse_value(tok[i + 2], type, &v1) != 0) {
                printf("erreur : '%s' n'est pas un %s valide pour %s\n", tok[i + 2], coltype_name(type), col);
                return;
            }
            i += 3;

            if (op == OP_BETWEEN) {
                if (i + 1 >= ntok || !is_kw(tok[i], "and")) {
                    printf("erreur : between attend <a> and <b>\n");
                    return;
                }
                if (parse_value(tok[i + 1], type, &v2) != 0) {
                    printf("erreur : '%s' n'est pas un %s valide pour %s\n", tok[i + 1], coltype_name(type), col);
                    return;
                }
                i += 2;
                preds[npreds++] = pred_between(col, v1, v2);
            } else {
                preds[npreds++] = pred(col, op, v1);
            }

            if (i < ntok && is_kw(tok[i], "and")) {
                i++;
                continue;
            }
            break;
        }
    }

    if (i < ntok && is_kw(tok[i], "limit")) {
        if (i + 1 >= ntok || atol(tok[i + 1]) <= 0) {
            printf("erreur : limit attend un entier positif\n");
            return;
        }
        limit = (size_t)atol(tok[i + 1]);
        i += 2;
    }
    if (i < ntok && tok[i][0] != ';') {
        printf("erreur : mot inattendu '%s'\n", tok[i]);
        return;
    }

    run_select(t, preds, npreds, ncols ? cols : NULL, ncols, limit);
}

static void cmd_show(void)
{
    Table *t = need_table(ntok > 1 ? tok[1] : NULL);
    if (t == NULL)
        return;
    run_select(t, NULL, 0, NULL, 0, SHOW_MAX);
    if (table_row_count(t) > SHOW_MAX)
        printf("(la table contient %zu lignes)\n", table_row_count(t));
}

static void cmd_schema(void)
{
    Table *t = need_table(ntok > 1 ? tok[1] : NULL);
    if (t == NULL)
        return;
    const Schema *s = t->schema;
    printf("table %s : %zu ligne(s), stockage %s, row_size = %zu octets\n", t->name,
           table_row_count(t), t->rows.kind == STORAGE_LIST ? "liste chainee" : "tableau", s->row_size);
    for (size_t i = 0; i < s->ncols; i++) {
        const Column *c = &s->cols[i];
        printf("  %-12s %-6s taille %3zu  offset %3zu", c->name, coltype_name(c->type), c->size, c->offset);
        for (size_t k = 0; k < t->nindexes; k++) {
            if (t->indexes[k]->col == i)
                printf("  [index %s]", index_kind_name(t->indexes[k]->kind));
        }
        printf("\n");
    }
}

static void cmd_tables(void)
{
    int any = 0;
    for (int i = 0; i < MAX_TABLES; i++) {
        if (tables[i].t != NULL) {
            printf("  %-12s %zu ligne(s), %zu index\n", tables[i].t->name,
                   table_row_count(tables[i].t), tables[i].t->nindexes);
            any = 1;
        }
    }
    if (!any)
        printf("aucune table (help pour commencer)\n");
}

static void cmd_drop(void)
{
    if (ntok < 2) {
        printf("usage : drop <table>\n");
        return;
    }
    for (int i = 0; i < MAX_TABLES; i++) {
        if (tables[i].t != NULL && strcmp(tables[i].t->name, tok[1]) == 0) {
            free_table(tables[i].t);
            tables[i].t = NULL;
            printf("table '%s' supprimee\n", tok[1]);
            return;
        }
    }
    printf("erreur : la table '%s' n'existe pas\n", tok[1]);
}

static int execute(void)
{
    const char *cmd = tok[0];

    if (is_kw(cmd, "quit") || is_kw(cmd, "exit"))
        return 1;
    if (is_kw(cmd, "help"))
        cmd_help();
    else if (is_kw(cmd, "create"))
        cmd_create();
    else if (is_kw(cmd, "insert"))
        cmd_insert();
    else if (is_kw(cmd, "gen"))
        cmd_gen();
    else if (is_kw(cmd, "index"))
        cmd_index();
    else if (is_kw(cmd, "select"))
        cmd_select();
    else if (is_kw(cmd, "show"))
        cmd_show();
    else if (is_kw(cmd, "schema"))
        cmd_schema();
    else if (is_kw(cmd, "tables"))
        cmd_tables();
    else if (is_kw(cmd, "drop"))
        cmd_drop();
    else
        printf("commande inconnue '%s' (help pour la liste)\n", cmd);
    return 0;
}

int run_shell(FILE *in)
{
    char line[MAX_LINE];
    int interactive = isatty(fileno(in)) && isatty(fileno(stdout));
    echo_input = !isatty(fileno(in));

    if (interactive)
        printf("minidb : mini SGBD en C. Tapez help pour la liste des commandes.\n");

    for (;;) {
        if (interactive) {
            printf("minidb> ");
            fflush(stdout);
        }
        if (fgets(line, sizeof(line), in) == NULL)
            break;
        if (echo_input) {
            char *p = line;
            while (*p == ' ' || *p == '\t')
                p++;
            if (*p != '\n' && *p != '\0')
                printf("\nminidb> %s", line);
        }
        if (tokenize(line) != 0) {
            printf("erreur : ligne trop longue ou guillemet non ferme\n");
            continue;
        }
        if (ntok == 0)
            continue;
        if (execute())
            break;
        fflush(stdout);
    }

    for (int i = 0; i < MAX_TABLES; i++) {
        free_table(tables[i].t);
        tables[i].t = NULL;
    }
    if (interactive)
        printf("au revoir\n");
    return 0;
}
