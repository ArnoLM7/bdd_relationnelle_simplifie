# bdd_relationnelle_simplifie

## Groupe :
- Adam SIDHOUM
- Omar BENFDILA
- Arno Lumiron

## Sujet du projet :

Coder dans un langage compilé à typage fort un système de gestion de base de données simplifié qui permet de **définir des tables**, de **requêter des données** et de **gérer des index**, en choisissant des structures de données efficaces. Pour au moins un choix, comparer une implémentation jugée optimale à une implémentation volontairement sous-optimale, proposer des optimisations par rapport à une version naïve et donner la complexité des opérations.

Le projet est écrit en **C11**, sans dépendance externe.

---

## 1. Compiler et lancer

```bash
make            # compile bin/minidb
make run        # lance le terminal interactif (help pour les commandes)
make demo       # rejoue le scenario demo/scenario.txt dans le terminal
make test       # lance les 4 suites de tests
make bench      # lance le benchmark, ecrit les CSV dans results/
make plot       # trace les courbes PNG dans results/ (python3 + matplotlib)
make clean
```

`./bin/minidb --demo` lance l'ancienne démonstration écrite en C (sans saisie).

### Le terminal interactif

```
minidb> create users id:int age:int score:float name:text(31)
minidb> insert users 1 21 14.5 Alice
minidb> index users age avl
minidb> select name, age from users where age between 19 and 21 and score >= 12 limit 5
minidb> gen big 1000000
minidb> select * from big where key = 424242
minidb> schema users
minidb> tables
```

Chaque `select` affiche le résultat, le **plan choisi**, le **nombre de lignes examinées** et le **temps d'exécution**. Les commandes : `create`, `insert`, `gen`, `index`, `select`, `show`, `schema`, `tables`, `drop`, `help`, `quit`. On peut aussi passer un fichier de commandes : `./bin/minidb demo/scenario.txt`.

Le benchmark complet dure environ 1 min 30. On peut lancer une seule expérience avec `./bin/bench results lookup` (au choix : `storage`, `lookup`, `range`, `build`, `insert`).

---

## 2. Organisation du code

```
include/ src/
  schema      colonnes, types, calcul des offsets et de row_size
  storage     stockage des lignes : tableau dynamique OU liste chainee
  value       valeur typee : comparaison, hachage, copie
  table       create_table_struct, insert_row, get_row, accesseurs
  idlist      liste dynamique de row_ids
  index_hash  index table de hachage (chainage + rehash)
  index_avl   index arbre AVL (equilibre)
  index_bst   index arbre binaire NON equilibre (version sous-optimale)
  index       create_index, interface commune aux 3 index
  query       select_values : predicats, choix du plan, filtrage, LIMIT
  display     affichage d'une table / d'un resultat, projection
  shell       terminal interactif : lecture et execution des commandes
  main.c      point d'entree (terminal, fichier de commandes ou --demo)
demo/         scenario.txt, scenario de demonstration
tests/        test_table, test_query, test_index, test_variants
bench/        bench.c (mesures) et plot.py (courbes)
results/      CSV et graphiques produits par le benchmark
```

---

## 3. L'API

```c
ColumnDef cols[] = {
    { "id",    COL_INT,   0 },
    { "age",   COL_INT,   0 },
    { "score", COL_FLOAT, 0 },
    { "name",  COL_TEXT,  31 },
};
Table *users = create_table_struct("users", cols, 4);

Value row[] = { val_int(1), val_int(21), val_float(14.5), val_text("Alice") };
insert_row(users, row);

create_index(users, "name", INDEX_HASH);
create_index(users, "age",  INDEX_AVL);

Predicate where[] = {
    pred_between("age", val_int(19), val_int(21)),
    pred("score", OP_GE, val_float(12.0)),
};
ResultSet *rs = select_values(users, where, 2, 0);

const char *proj[] = { "name", "age" };
print_result(users, rs, proj, 2, stdout);
free_result(rs);
free_table(users);
```

| Fonction | Rôle |
|---|---|
| `create_table_struct(name, cols, n)` | crée une table (stockage tableau) |
| `create_table_ext(name, cols, n, STORAGE_LIST)` | idem avec le stockage sous-optimal |
| `insert_row(t, values)` | insère une ligne, met à jour les index, renvoie son `row_id` |
| `get_row(t, id)` + `row_get_int/float/text` | lit une ligne / une cellule |
| `create_index(t, col, INDEX_HASH / INDEX_AVL / INDEX_BST)` | construit un index sur une colonne |
| `select_values(t, preds, n, limit)` | ET de prédicats (`=`, `!=`, `<`, `<=`, `>`, `>=`, `BETWEEN`), `limit = 0` sans limite |
| `print_result(t, rs, cols, n, out)` | affichage avec projection des colonnes |

Le `ResultSet` contient les `row_id` trouvés, le **plan utilisé** (full scan, index HASH, AVL ou BST) et le **nombre de lignes examinées**.

---

## 4. Structures de données choisies

### 4.1 Les lignes : tableau dynamique contigu

Chaque colonne a une taille fixe (INT 4 octets, FLOAT 8, TEXT(k) k+1), donc chaque ligne fait exactement `row_size` octets. Les lignes sont rangées bout à bout dans un seul bloc mémoire :

- la ligne `i` est à `data + i * row_size` : **accès en O(1)** par simple calcul ;
- la cellule `j` est à `ligne + offset[j]`, offset calculé une fois à la création : **O(1)** ;
- les offsets sont **alignés** (un `double` commence sur un multiple de 8) pour des lectures mémoire efficaces ;
- quand le bloc est plein, sa capacité **double** (`realloc`) : insertion en **O(1) amorti** ;
- le parcours est séquentiel en mémoire, ce qui est idéal pour le cache du processeur.

Contrepartie : un TEXT(31) occupe toujours 32 octets, même pour « Bob ».

### 4.2 Index hash

Table de hachage **par chaînage** : chaque compartiment est une liste d'entrées `(clé, hash, liste de row_ids)`.

- hachage : FNV-1a pour le texte, mélangeur de bits *splitmix64* pour les entiers et les flottants ;
- nombre de compartiments en **puissance de 2**, donc `hash & (taille - 1)` au lieu d'un modulo ;
- **rehash** (doublement) quand le facteur de charge dépasse 0,75, sans recalculer les hash qui sont stockés ;
- on compare d'abord les hash stockés, puis la clé seulement s'ils sont égaux, ce qui évite presque tous les `strcmp`.

Recherche par égalité en **O(1) en moyenne**, mais l'ordre est perdu : inutilisable pour les plages.

### 4.3 Index arbre AVL

Arbre binaire de recherche **équilibré** : à chaque nœud, les hauteurs des deux sous-arbres diffèrent d'au plus 1, rétabli par des rotations simples ou doubles après chaque insertion. La hauteur reste ≤ 1,44 log₂ n.

- égalité en **O(log n) garanti** ;
- plage en **O(log n + k)** par un parcours infixe élagué (on ne descend que dans les sous-arbres qui peuvent contenir des clés dans l'intervalle) ;
- les doublons sont regroupés dans la liste de row_ids du nœud.

### 4.4 Le choix du plan (`select_values`)

Pour chaque prédicat, on regarde quel index est utilisable et on lui donne une note :

| Prédicat | Index | Note |
|---|---|---|
| `=` | HASH | 4 |
| `=` | AVL / BST | 3 |
| `BETWEEN` | AVL / BST | 2 |
| `<`, `<=`, `>`, `>=` | AVL / BST | 1 |
| `!=`, ou aucun index | — | full scan |

Le meilleur index fournit les lignes candidates, puis on vérifie les **autres** prédicats seulement sur ces candidats.

### 4.5 Les versions volontairement sous-optimales

| Choix | Version optimale | Version sous-optimale | Où |
|---|---|---|---|
| stockage des lignes | tableau dynamique contigu | **liste chaînée** (un `malloc` par ligne) | `storage.c`, `create_table_ext(..., STORAGE_LIST)` |
| index ordonné | **AVL** équilibré | **BST non équilibré** | `index_bst.c`, `INDEX_BST` |

Les deux versions coexistent dans le même programme (choix à l'exécution), ce qui permet de les comparer dans le même benchmark.

---

## 5. Complexité des opérations

n = nombre de lignes, k = nombre de résultats, p = nombre de prédicats, c = nombre de colonnes, i = nombre d'index sur la table.

| Opération | Sans index | Index HASH | Index AVL | Index BST (pire cas) |
|---|---|---|---|---|
| `insert_row` | O(1) amorti | + O(1) moyen | + O(log n) | + O(n) |
| `select` `col = x` | O(n·p) | **O(1 + k)** moyen | **O(log n + k)** | O(n + k) |
| `select` plage | O(n·p) | non utilisable | **O(log n + k)** | O(n + k) |
| `create_index` | — | O(n) moyen | O(n log n) | **O(n²)** |
| mémoire de l'index | — | O(n) | O(n) | O(n) |

| Opération sur le stockage | Tableau dynamique | Liste chaînée |
|---|---|---|
| ajout d'une ligne | O(1) amorti | O(1) |
| `get_row(id)` | **O(1)** | **O(n)** |
| parcours complet | O(n) | O(n) |
| mémoire par ligne | `row_size` | `row_size` + pointeur + en-tête de `malloc` |

Autres opérations : `create_table_struct` en O(c²) (vérification des doublons de noms), `schema_find_column` en O(c), affichage d'un résultat en O(k·c).

Un BST non équilibré a une hauteur moyenne en O(log n) si les clés arrivent dans un ordre aléatoire, mais **O(n) si elles arrivent triées**, ce qui est très fréquent (identifiants croissants, dates…). Il dégénère alors en liste chaînée.

---

## 6. Optimisations par rapport à une implémentation naïve

| Implémentation naïve | Notre implémentation | Gain |
|---|---|---|
| un `malloc` par ligne / liste chaînée | tableau contigu de lignes de taille fixe | accès par id O(n) → **O(1)**, meilleur cache |
| `realloc` de +1 ligne à chaque insertion | capacité doublée | n insertions O(n²) → **O(n)** au total |
| chercher la colonne par son nom à chaque ligne | offsets précalculés, colonne résolue une fois par requête | `strcmp` supprimés de la boucle |
| full scan pour une égalité | index hash | O(n) → **O(1)** moyen |
| full scan pour une plage | index AVL | O(n) → **O(log n + k)** |
| BST simple | AVL équilibré | pire cas O(n) → **O(log n)** |
| évaluer tous les prédicats | ET court-circuité, prédicats sur nombres testés avant ceux sur texte | moins de comparaisons |
| tous les prédicats sur toutes les lignes | le meilleur index donne les candidats, on filtre seulement ceux-là | lignes examinées : n → k |
| parcourir toute la table avec `LIMIT` | arrêt dès que la limite est atteinte | souvent bien moins que n |
| renvoyer une copie des lignes | renvoyer des `row_id` | 8 octets par résultat, pas de copie |
| hash modulo un nombre quelconque | taille puissance de 2, masque binaire, hash stocké | pas de division, rehash sans recalcul |

---

## 7. Analyse de performance

### Méthode

- `bench/bench.c`, compilé en `-O2`, temps mesurés avec `clock_gettime(CLOCK_MONOTONIC)`.
- Table `bench(id INT, key INT, age INT, name TEXT(15))` de n = 1 000 à 1 000 000 lignes.
  - `id` vaut 0, 1, 2… : clés **triées** ;
  - `key` est une permutation aléatoire de 0..n-1 : clés **aléatoires**.
- Chaque mesure est répétée (3 ou 5 fois) et on garde la **médiane**.
- Les temps des requêtes passent par `select_values`, donc ils incluent le choix du plan et l'allocation du résultat (quelques dizaines de ns).
- Le BST sur clés triées est limité à n ≤ 30 000, car sa construction en O(n²) devient trop longue au-delà.
- Machine de mesure : Linux, Intel Xeon 2,1 GHz. Les valeurs absolues changent d'une machine à l'autre, mais pas les tendances. Pour reproduire : `make bench && make plot`.

Les graphiques sont en échelle **log-log** : une droite de pente 1 correspond à O(n), une pente 2 à O(n²), une courbe presque plate à O(1) ou O(log n).

### 7.1 Requête d'égalité : full scan, hash, AVL, BST

![egalite](results/lookup.png)

| n | full scan | hash | AVL (aléatoire) | AVL (trié) | BST (aléatoire) | BST (trié) |
|---|---|---|---|---|---|---|
| 1 000 | 3,8 µs | 71 ns | 98 ns | 99 ns | 133 ns | 2,6 µs |
| 30 000 | 122 µs | 88 ns | 310 ns | 288 ns | 267 ns | **68 µs** |
| 1 000 000 | **3,9 ms** | **189 ns** | 621 ns | 798 ns | 1,2 µs | — |

- Le full scan est linéaire : ×1000 sur n donne environ ×1000 sur le temps.
- L'index hash reste presque constant, autour de 100 à 200 ns. À un million de lignes, il est **20 000 fois plus rapide** que le scan. La légère hausse vient des défauts de cache quand la table de hachage ne tient plus dans le cache du processeur.
- L'AVL est logarithmique, environ 3 fois plus lent que le hash, et donne le même résultat que les clés soient triées ou non.
- **BST non équilibré** : avec des clés aléatoires il se comporte comme l'AVL, mais avec des clés triées il devient **linéaire**. À 30 000 lignes, il met 68 µs contre 0,3 µs pour l'AVL, soit **230 fois plus lent**, et il n'est qu'à peine plus rapide qu'un full scan.

### 7.2 Requête de plage (BETWEEN couvrant 1 % des lignes)

![plage](results/range.png)

| n | full scan | AVL (aléatoire) | AVL (trié) | BST (trié) |
|---|---|---|---|---|
| 30 000 | 264 µs | 15 µs | 7,5 µs | 49 µs |
| 1 000 000 | 9,0 ms | 0,99 ms | **0,23 ms** | — |

Le coût est en O(log n + k), et ici k = n/100 grandit avec n : c'est donc le terme k qui domine. L'index reste 9 à 40 fois plus rapide que le scan. L'AVL sur clés triées est 4 fois plus rapide que sur clés aléatoires pour la même plage, pour une raison de **localité mémoire** : quand les clés sont triées, les lignes candidates sont consécutives dans le tableau, alors qu'avec des clés aléatoires elles sont dispersées, ce qui provoque des défauts de cache.

### 7.3 Construction d'un index

![construction](results/build.png)

| n | hash | AVL (aléatoire) | AVL (trié) | BST (aléatoire) | BST (trié) |
|---|---|---|---|---|---|
| 1 000 | 0,06 ms | 0,16 ms | 0,07 ms | 0,13 ms | 3,0 ms |
| 10 000 | 0,6 ms | 2,2 ms | 1,2 ms | 1,9 ms | 309 ms |
| 30 000 | 2,1 ms | 8,7 ms | 4,2 ms | 6,5 ms | **2 926 ms** |
| 1 000 000 | 255 ms | 1 223 ms | 309 ms | 1 516 ms | — |

C'est la démonstration la plus nette du choix optimal contre sous-optimal. Entre n = 1 000 et 10 000, le BST sur clés triées passe de 3 ms à 309 ms (**×100 pour ×10**), ce qui correspond bien à O(n²). L'AVL, sur exactement les mêmes clés, construit l'index en 4,2 ms au lieu de 2,9 s à 30 000 lignes, soit **700 fois plus vite**. Le surcoût des rotations de l'AVL est négligeable : sur clés aléatoires, l'AVL et le BST ont des temps de construction comparables.

### 7.4 Stockage : tableau dynamique contre liste chaînée

![acces](results/storage_get.png)

| n = 1 000 000 | tableau | liste chaînée |
|---|---|---|
| insertion de n lignes | 29 ms | 36 ms (+25 %) |
| parcours complet | 5,8 ms | 6,7 ms |
| `get_row(id)` aléatoire | **5,9 ns** | **1,44 ms** (×240 000) |
| requête `key = x` avec index hash | 189 ns | **1,36 ms** |

- L'accès par numéro de ligne est constant pour le tableau et linéaire pour la liste, qui doit suivre i pointeurs.
- Le parcours complet est presque aussi rapide avec la liste. Comme les lignes sont insérées d'un seul coup, `malloc` place les nœuds presque côte à côte en mémoire. Sur un tas fragmenté (suppressions, autres allocations entre deux insertions), la liste perdrait cet avantage.
- **Conséquence la plus importante :** un index ne renvoie que des `row_id`. Avec la liste chaînée, chaque `get_row` coûte O(n), et l'index hash devient **7 000 fois plus lent** (1,36 ms au lieu de 189 ns), à peine 3 fois mieux qu'un full scan. Un bon index ne sert à rien si le stockage ne permet pas l'accès direct. C'est la justification principale du tableau dynamique.
- Côté mémoire, la liste coûte au moins 8 octets de pointeur et environ 16 octets d'en-tête `malloc` par ligne, soit pour cette table de 28 octets par ligne près de **deux fois plus** de mémoire.

### 7.5 Le prix des index à l'insertion

![insertion](results/insert.png)

| n = 1 000 000 | sans index | + hash | + AVL | + hash + AVL |
|---|---|---|---|---|
| temps par insertion | 30 ns | 246 ns | 1 307 ns | 1 738 ns |

Chaque index **ralentit les écritures** et consomme de la mémoire. Une insertion avec un AVL coûte environ 40 fois plus qu'une insertion simple, ce qui reste très faible en valeur absolue, mais il ne faut indexer que les colonnes réellement utilisées dans les requêtes.

### Bilan

| Choix | Optimal | Sous-optimal | Écart mesuré |
|---|---|---|---|
| index ordonné, clés triées | AVL : 4,2 ms (construction, n = 30 000) | BST : 2 926 ms | ×700 |
| index ordonné, clés triées | AVL : 288 ns (égalité, n = 30 000) | BST : 68 µs | ×230 |
| stockage | tableau : 5,9 ns par accès | liste : 1,44 ms par accès | ×240 000 |
| égalité, n = 1 000 000 | hash : 189 ns | full scan : 3,9 ms | ×20 000 |

---

## 8. Limites et améliorations possibles

- Pas de suppression ni de mise à jour. On pourrait ajouter une suppression en O(1) avec un marqueur de ligne supprimée (*tombstone*) et une compaction occasionnelle.
- Pas de persistance sur disque. Il suffirait d'écrire le schéma puis le bloc de lignes en un seul `fwrite`, et de reconstruire les index au chargement.
- Le choix du plan repose sur des notes fixes. Un vrai SGBD estime la sélectivité de chaque prédicat (nombre de valeurs distinctes, histogrammes) pour choisir l'index qui renverra le moins de lignes.
- Les colonnes pourraient être triées par taille décroissante pour supprimer le padding d'alignement.
- Un **B+ tree** (nœuds de plusieurs dizaines de clés, feuilles chaînées) ferait moins de défauts de cache que l'AVL, surtout pour les plages.
- Si une allocation échoue pendant la mise à jour d'un index, `insert_row` renvoie -1 mais la ligne reste insérée. Gérer ce cas proprement demanderait un retour arrière (*rollback*).
