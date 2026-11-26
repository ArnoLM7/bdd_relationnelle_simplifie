import csv
import os
import sys
from collections import defaultdict

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt


COLORS = {
    "array": "#2563eb",
    "list": "#dc2626",
    "scan": "#6b7280",
    "hash": "#16a34a",
    "avl": "#2563eb",
    "bst": "#9333ea",
    "avl_sorted": "#0891b2",
    "bst_sorted": "#dc2626",
    "hash_list": "#ea580c",
    "aucun": "#6b7280",
    "hash+avl": "#ea580c",
}

LABELS = {
    "array": "tableau dynamique",
    "list": "liste chainee",
    "scan": "full scan (sans index)",
    "hash": "index hash",
    "avl": "index AVL (cles aleatoires)",
    "bst": "index BST (cles aleatoires)",
    "avl_sorted": "index AVL (cles triees)",
    "bst_sorted": "index BST (cles triees)",
    "hash_list": "index hash + stockage en liste",
    "aucun": "sans index",
    "hash+avl": "hash + AVL",
}


def load(path, column):
    series = defaultdict(list)
    with open(path) as f:
        for row in csv.DictReader(f):
            series[row["variant"]].append((int(row["n"]), float(row[column])))
    return series


def plot(series, title, ylabel, out, order=None):
    fig, ax = plt.subplots(figsize=(8, 5))
    for variant in order or series:
        if variant not in series:
            continue
        pts = sorted(series[variant])
        ax.plot([p[0] for p in pts], [p[1] for p in pts], marker="o", markersize=4,
                linewidth=2, color=COLORS.get(variant), label=LABELS.get(variant, variant))
    ax.set_xscale("log")
    ax.set_yscale("log")
    ax.set_xlabel("nombre de lignes n")
    ax.set_ylabel(ylabel)
    ax.set_title(title)
    ax.grid(True, which="both", alpha=0.3)
    ax.legend(fontsize=9)
    fig.tight_layout()
    fig.savefig(out, dpi=150)
    plt.close(fig)
    print("graphique :", out)


def main():
    d = sys.argv[1] if len(sys.argv) > 1 else "results"

    storage = os.path.join(d, "storage.csv")
    if os.path.exists(storage):
        plot(load(storage, "get_ns"), "Acces a une ligne par son row_id", "temps par acces (ns)",
             os.path.join(d, "storage_get.png"))
        plot(load(storage, "insert_ms"), "Insertion de n lignes", "temps total (ms)",
             os.path.join(d, "storage_insert.png"))
        plot(load(storage, "scan_ms"), "Full scan de la table", "temps (ms)",
             os.path.join(d, "storage_scan.png"))

    lookup = os.path.join(d, "lookup.csv")
    if os.path.exists(lookup):
        plot(load(lookup, "ns_per_query"), "Requete d'egalite : col = x", "temps par requete (ns)",
             os.path.join(d, "lookup.png"),
             ["scan", "hash_list", "bst_sorted", "bst", "avl", "avl_sorted", "hash"])

    rng = os.path.join(d, "range.csv")
    if os.path.exists(rng):
        plot(load(rng, "us_per_query"), "Requete de plage : BETWEEN (1 % des lignes)",
             "temps par requete (us)", os.path.join(d, "range.png"),
             ["scan", "bst_sorted", "bst", "avl", "avl_sorted"])

    build = os.path.join(d, "build.csv")
    if os.path.exists(build):
        plot(load(build, "ms"), "Construction d'un index (create_index)", "temps (ms)",
             os.path.join(d, "build.png"), ["bst_sorted", "bst", "avl", "avl_sorted", "hash"])

    insert = os.path.join(d, "insert.csv")
    if os.path.exists(insert):
        plot(load(insert, "ns_per_insert"), "Cout d'une insertion selon les index",
             "temps par insertion (ns)", os.path.join(d, "insert.png"),
             ["aucun", "hash", "avl", "hash+avl"])


if __name__ == "__main__":
    main()
