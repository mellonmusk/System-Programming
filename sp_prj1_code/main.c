/* main.c - Interactive program for CSE4100 Project #1: MyLib
 * Reads commands from stdin line by line and executes them
 * on lists, hash tables, and bitmaps using the MyLib library. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stddef.h>

#include "list.h"
#include "hash.h"
#include "bitmap.h"

/* =====================================================================
 * hash_entry macro (not provided in hash.h, defined here)
 * Converts a pointer to a hash_elem back to the enclosing struct.
 * ===================================================================== */
#define hash_entry(HASH_ELEM, STRUCT, MEMBER) \
    ((STRUCT *)((uint8_t *)(HASH_ELEM) - offsetof(STRUCT, MEMBER)))

/* =====================================================================
 * Wrapper structs for list and hash elements
 * ===================================================================== */

/* Wraps an integer value as a list element */
struct list_item {
    struct list_elem elem;
    int data;
};

/* Wraps an integer value as a hash element */
struct hash_item {
    struct hash_elem elem;
    int data;
};

/* =====================================================================
 * Data structure registry (up to 10 of each type)
 * ===================================================================== */

#define MAX_DS 10

typedef enum { DS_LIST, DS_HASH, DS_BITMAP } ds_type;

typedef struct {
    char    name[64];
    ds_type type;
    union {
        struct list   *list;
        struct hash   *hash;
        struct bitmap *bitmap;
    };
} ds_entry;

static ds_entry store[MAX_DS];
static int      store_cnt = 0;

/* =====================================================================
 * Registry lookup helpers
 * ===================================================================== */

/* Return index of the named entry, or -1 if not found */
static int find_ds(const char *name)
{
    for (int i = 0; i < store_cnt; i++)
        if (strcmp(store[i].name, name) == 0)
            return i;
    return -1;
}

static struct list   *get_list  (const char *n) { int i = find_ds(n); return (i >= 0 && store[i].type == DS_LIST)   ? store[i].list   : NULL; }
static struct hash   *get_hash  (const char *n) { int i = find_ds(n); return (i >= 0 && store[i].type == DS_HASH)   ? store[i].hash   : NULL; }
static struct bitmap *get_bitmap(const char *n) { int i = find_ds(n); return (i >= 0 && store[i].type == DS_BITMAP) ? store[i].bitmap : NULL; }

/* Remove entry at index i from the registry (shift remaining entries) */
static void remove_entry(int i)
{
    for (; i < store_cnt - 1; i++)
        store[i] = store[i + 1];
    store_cnt--;
}

/* =====================================================================
 * Comparison / hash callbacks
 * ===================================================================== */

/* List less-than: compare by data value */
static bool list_less(const struct list_elem *a,
                      const struct list_elem *b,
                      void *aux)
{
    struct list_item *ia = list_entry(a, struct list_item, elem);
    struct list_item *ib = list_entry(b, struct list_item, elem);
    return ia->data < ib->data;
}

/* Hash function: use hash_int() on the item's data */
static unsigned hash_func(const struct hash_elem *e, void *aux)
{
    struct hash_item *item = hash_entry(e, struct hash_item, elem);
    return hash_int(item->data);
}

/* Hash less-than: compare by data value */
static bool hash_less(const struct hash_elem *a,
                      const struct hash_elem *b,
                      void *aux)
{
    struct hash_item *ia = hash_entry(a, struct hash_item, elem);
    struct hash_item *ib = hash_entry(b, struct hash_item, elem);
    return ia->data < ib->data;
}

/* =====================================================================
 * Hash apply actions
 * ===================================================================== */

/* Square each element's data in place */
static void action_square(struct hash_elem *e, void *aux)
{
    struct hash_item *item = hash_entry(e, struct hash_item, elem);
    item->data = item->data * item->data;
}

/* Cube each element's data in place */
static void action_triple(struct hash_elem *e, void *aux)
{
    struct hash_item *item = hash_entry(e, struct hash_item, elem);
    int x = item->data;
    item->data = x * x * x;
}

/* Destructor used with hash_clear / hash_destroy to free hash_items */
static void hash_item_free(struct hash_elem *e, void *aux)
{
    free(hash_entry(e, struct hash_item, elem));
}

/* =====================================================================
 * Dumpdata output helpers
 * ===================================================================== */

/* Print list elements space-separated (no trailing space), then newline */
static void dump_list(struct list *lst)
{
    bool first = true;
    for (struct list_elem *e = list_begin(lst);
         e != list_end(lst);
         e = list_next(e))
    {
        struct list_item *item = list_entry(e, struct list_item, elem);
        if (!first) printf(" ");
        printf("%d", item->data);
        first = false;
    }
    printf("\n");
}

/* Print hash elements each followed by a space, then newline */
static void dump_hash(struct hash *h)
{
    struct hash_iterator it;
    hash_first(&it, h);
    while (hash_next(&it)) {
        struct hash_item *item =
            hash_entry(hash_cur(&it), struct hash_item, elem);
        printf("%d ", item->data);
    }
    printf("\n");
}

/* Print each bit as '0' or '1' (no spaces), then newline */
static void dump_bitmap(struct bitmap *bm)
{
    size_t n = bitmap_size(bm);
    for (size_t i = 0; i < n; i++)
        printf("%c", bitmap_test(bm, i) ? '1' : '0');
    printf("\n");
}

/* =====================================================================
 * List helper: get pointer to element at 0-based index idx.
 * Returns list_end(lst) if idx >= size (safe for list_insert).
 * ===================================================================== */
static struct list_elem *list_elem_at(struct list *lst, int idx)
{
    struct list_elem *e = list_begin(lst);
    for (int i = 0; i < idx && e != list_end(lst); i++)
        e = list_next(e);
    return e;
}

/* =====================================================================
 * Delete handlers: free all contained items, then the struct itself
 * ===================================================================== */

static void delete_list(int idx)
{
    struct list *lst = store[idx].list;
    while (!list_empty(lst)) {
        struct list_elem *e = list_pop_front(lst);
        free(list_entry(e, struct list_item, elem));
    }
    free(lst);
    remove_entry(idx);
}

static void delete_hash(int idx)
{
    hash_destroy(store[idx].hash, hash_item_free);
    free(store[idx].hash);
    remove_entry(idx);
}

static void delete_bitmap(int idx)
{
    bitmap_destroy(store[idx].bitmap);
    remove_entry(idx);
}

/* =====================================================================
 * main: read commands from stdin and dispatch
 * ===================================================================== */

int main(void)
{
    char line[1024];

    while (fgets(line, sizeof(line), stdin)) {
        /* Strip trailing newline / carriage return */
        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] == '\0') continue;

        /* Parse up to six whitespace-delimited tokens */
        char cmd[64]  = "";
        char arg1[64] = "";
        char arg2[64] = "";
        char arg3[64] = "";
        char arg4[64] = "";
        char arg5[64] = "";
        sscanf(line, "%63s %63s %63s %63s %63s %63s",
               cmd, arg1, arg2, arg3, arg4, arg5);

        /* ----------------------------------------------------------------
         * quit
         * -------------------------------------------------------------- */
        if (strcmp(cmd, "quit") == 0) {
            break;
        }

        /* ----------------------------------------------------------------
         * create list <name>
         * create hashtable <name>
         * create bitmap <name> <bit_cnt>
         * -------------------------------------------------------------- */
        else if (strcmp(cmd, "create") == 0) {
            if (store_cnt >= MAX_DS) continue;

            if (strcmp(arg1, "list") == 0) {
                struct list *lst = malloc(sizeof(struct list));
                list_init(lst);
                store[store_cnt].type = DS_LIST;
                strncpy(store[store_cnt].name, arg2, 63);
                store[store_cnt].list = lst;
                store_cnt++;
            }
            else if (strcmp(arg1, "hashtable") == 0) {
                struct hash *h = malloc(sizeof(struct hash));
                hash_init(h, hash_func, hash_less, NULL);
                store[store_cnt].type = DS_HASH;
                strncpy(store[store_cnt].name, arg2, 63);
                store[store_cnt].hash = h;
                store_cnt++;
            }
            else if (strcmp(arg1, "bitmap") == 0) {
                int bit_cnt = atoi(arg3);
                struct bitmap *bm = bitmap_create((size_t)bit_cnt);
                store[store_cnt].type = DS_BITMAP;
                strncpy(store[store_cnt].name, arg2, 63);
                store[store_cnt].bitmap = bm;
                store_cnt++;
            }
        }

        /* ----------------------------------------------------------------
         * delete <name>
         * -------------------------------------------------------------- */
        else if (strcmp(cmd, "delete") == 0) {
            int i = find_ds(arg1);
            if (i < 0) continue;
            if      (store[i].type == DS_LIST)   delete_list(i);
            else if (store[i].type == DS_HASH)   delete_hash(i);
            else if (store[i].type == DS_BITMAP) delete_bitmap(i);
        }

        /* ----------------------------------------------------------------
         * dumpdata <name>
         * -------------------------------------------------------------- */
        else if (strcmp(cmd, "dumpdata") == 0) {
            int i = find_ds(arg1);
            if (i < 0) continue;
            if (store[i].type == DS_LIST) {
                if (!list_empty(store[i].list))
                    dump_list(store[i].list);
            }
            else if (store[i].type == DS_HASH) {
                if (!hash_empty(store[i].hash))
                    dump_hash(store[i].hash);
            }
            else if (store[i].type == DS_BITMAP) {
                dump_bitmap(store[i].bitmap);
            }
        }

        /* ================================================================
         * LIST COMMANDS
         * ============================================================== */

        /* list_push_front <name> <val> */
        else if (strcmp(cmd, "list_push_front") == 0) {
            struct list *lst = get_list(arg1);
            if (!lst) continue;
            struct list_item *item = malloc(sizeof(struct list_item));
            item->data = atoi(arg2);
            list_push_front(lst, &item->elem);
        }

        /* list_push_back <name> <val> */
        else if (strcmp(cmd, "list_push_back") == 0) {
            struct list *lst = get_list(arg1);
            if (!lst) continue;
            struct list_item *item = malloc(sizeof(struct list_item));
            item->data = atoi(arg2);
            list_push_back(lst, &item->elem);
        }

        /* list_pop_front <name> */
        else if (strcmp(cmd, "list_pop_front") == 0) {
            struct list *lst = get_list(arg1);
            if (!lst || list_empty(lst)) continue;
            free(list_entry(list_pop_front(lst), struct list_item, elem));
        }

        /* list_pop_back <name> */
        else if (strcmp(cmd, "list_pop_back") == 0) {
            struct list *lst = get_list(arg1);
            if (!lst || list_empty(lst)) continue;
            free(list_entry(list_pop_back(lst), struct list_item, elem));
        }

        /* list_front <name> - print value of front element */
        else if (strcmp(cmd, "list_front") == 0) {
            struct list *lst = get_list(arg1);
            if (!lst || list_empty(lst)) continue;
            printf("%d\n",
                   list_entry(list_front(lst), struct list_item, elem)->data);
        }

        /* list_back <name> - print value of back element */
        else if (strcmp(cmd, "list_back") == 0) {
            struct list *lst = get_list(arg1);
            if (!lst || list_empty(lst)) continue;
            printf("%d\n",
                   list_entry(list_back(lst), struct list_item, elem)->data);
        }

        /* list_size <name> - print number of elements */
        else if (strcmp(cmd, "list_size") == 0) {
            struct list *lst = get_list(arg1);
            if (!lst) continue;
            printf("%zu\n", list_size(lst));
        }

        /* list_empty <name> - print true or false */
        else if (strcmp(cmd, "list_empty") == 0) {
            struct list *lst = get_list(arg1);
            if (!lst) continue;
            printf("%s\n", list_empty(lst) ? "true" : "false");
        }

        /* list_max <name> - print maximum element value */
        else if (strcmp(cmd, "list_max") == 0) {
            struct list *lst = get_list(arg1);
            if (!lst || list_empty(lst)) continue;
            printf("%d\n",
                   list_entry(list_max(lst, list_less, NULL),
                               struct list_item, elem)->data);
        }

        /* list_min <name> - print minimum element value */
        else if (strcmp(cmd, "list_min") == 0) {
            struct list *lst = get_list(arg1);
            if (!lst || list_empty(lst)) continue;
            printf("%d\n",
                   list_entry(list_min(lst, list_less, NULL),
                               struct list_item, elem)->data);
        }

        /* list_sort <name> - sort list in ascending order */
        else if (strcmp(cmd, "list_sort") == 0) {
            struct list *lst = get_list(arg1);
            if (!lst) continue;
            list_sort(lst, list_less, NULL);
        }

        /* list_reverse <name> - reverse the list */
        else if (strcmp(cmd, "list_reverse") == 0) {
            struct list *lst = get_list(arg1);
            if (!lst) continue;
            list_reverse(lst);
        }

        /* list_shuffle <name> - shuffle the list randomly */
        else if (strcmp(cmd, "list_shuffle") == 0) {
            struct list *lst = get_list(arg1);
            if (!lst || list_empty(lst)) continue;
            list_shuffle(lst);
        }

        /* list_swap <name> <idx_a> <idx_b> - swap two elements by index */
        else if (strcmp(cmd, "list_swap") == 0) {
            struct list *lst = get_list(arg1);
            if (!lst) continue;
            int ia = atoi(arg2);
            int ib = atoi(arg3);
            struct list_elem *a = list_elem_at(lst, ia);
            struct list_elem *b = list_elem_at(lst, ib);
            if (a != list_end(lst) && b != list_end(lst))
                list_swap(a, b);
        }

        /* list_insert <name> <idx> <val> - insert before element at idx */
        else if (strcmp(cmd, "list_insert") == 0) {
            struct list *lst = get_list(arg1);
            if (!lst) continue;
            int idx = atoi(arg2);
            int val = atoi(arg3);
            struct list_item *item = malloc(sizeof(struct list_item));
            item->data = val;
            /* list_elem_at returns list_end when idx >= size, which is
             * a valid 'before' pointer (inserts at back). */
            list_insert(list_elem_at(lst, idx), &item->elem);
        }

        /* list_insert_ordered <name> <val> - insert keeping sorted order */
        else if (strcmp(cmd, "list_insert_ordered") == 0) {
            struct list *lst = get_list(arg1);
            if (!lst) continue;
            struct list_item *item = malloc(sizeof(struct list_item));
            item->data = atoi(arg2);
            list_insert_ordered(lst, &item->elem, list_less, NULL);
        }

        /* list_splice <list_a> <before_idx> <list_b> <first_idx> <last_idx>
         * Move elements [first_idx, last_idx) of list_b before
         * element at before_idx in list_a. */
        else if (strcmp(cmd, "list_splice") == 0) {
            struct list *la = get_list(arg1);
            struct list *lb = get_list(arg3);
            if (!la || !lb) continue;
            int before_idx = atoi(arg2);
            int first_idx  = atoi(arg4);
            int last_idx   = atoi(arg5);
            struct list_elem *before = list_elem_at(la, before_idx);
            struct list_elem *first  = list_elem_at(lb, first_idx);
            struct list_elem *last   = list_elem_at(lb, last_idx);
            list_splice(before, first, last);
        }

        /* list_remove <name> <idx> - remove and free element at index */
        else if (strcmp(cmd, "list_remove") == 0) {
            struct list *lst = get_list(arg1);
            if (!lst) continue;
            int idx = atoi(arg2);
            struct list_elem *e = list_elem_at(lst, idx);
            if (e == list_end(lst)) continue;
            list_remove(e);
            free(list_entry(e, struct list_item, elem));
        }

        /* list_unique <name> [dup_name]
         * Remove consecutive duplicates; optionally move them to dup_name. */
        else if (strcmp(cmd, "list_unique") == 0) {
            struct list *lst = get_list(arg1);
            if (!lst) continue;
            if (arg2[0] != '\0') {
                /* Put duplicates into named list */
                struct list *dup = get_list(arg2);
                list_unique(lst, dup, list_less, NULL);
            } else {
                /* No destination: collect into a temp list then free */
                struct list temp;
                list_init(&temp);
                list_unique(lst, &temp, list_less, NULL);
                while (!list_empty(&temp))
                    free(list_entry(list_pop_front(&temp),
                                    struct list_item, elem));
            }
        }

        /* ================================================================
         * HASH TABLE COMMANDS
         * ============================================================== */

        /* hash_insert <name> <val> - insert if not already present */
        else if (strcmp(cmd, "hash_insert") == 0) {
            struct hash *h = get_hash(arg1);
            if (!h) continue;
            struct hash_item *item = malloc(sizeof(struct hash_item));
            item->data = atoi(arg2);
            struct hash_elem *old = hash_insert(h, &item->elem);
            if (old != NULL)
                free(item);  /* duplicate: discard the new one */
        }

        /* hash_replace <name> <val> - insert, replacing any equal element */
        else if (strcmp(cmd, "hash_replace") == 0) {
            struct hash *h = get_hash(arg1);
            if (!h) continue;
            struct hash_item *item = malloc(sizeof(struct hash_item));
            item->data = atoi(arg2);
            struct hash_elem *old = hash_replace(h, &item->elem);
            if (old != NULL)
                free(hash_entry(old, struct hash_item, elem));
        }

        /* hash_find <name> <val> - print value if found */
        else if (strcmp(cmd, "hash_find") == 0) {
            struct hash *h = get_hash(arg1);
            if (!h) continue;
            /* Use a stack-allocated key for the lookup */
            struct hash_item key;
            key.data = atoi(arg2);
            struct hash_elem *found = hash_find(h, &key.elem);
            if (found != NULL)
                printf("%d\n",
                       hash_entry(found, struct hash_item, elem)->data);
        }

        /* hash_delete <name> <val> - remove and free element if present */
        else if (strcmp(cmd, "hash_delete") == 0) {
            struct hash *h = get_hash(arg1);
            if (!h) continue;
            struct hash_item key;
            key.data = atoi(arg2);
            struct hash_elem *found = hash_delete(h, &key.elem);
            if (found != NULL)
                free(hash_entry(found, struct hash_item, elem));
        }

        /* hash_apply <name> <action> - apply function to all elements */
        else if (strcmp(cmd, "hash_apply") == 0) {
            struct hash *h = get_hash(arg1);
            if (!h) continue;
            if      (strcmp(arg2, "square") == 0) hash_apply(h, action_square);
            else if (strcmp(arg2, "triple") == 0) hash_apply(h, action_triple);
        }

        /* hash_size <name> - print number of elements */
        else if (strcmp(cmd, "hash_size") == 0) {
            struct hash *h = get_hash(arg1);
            if (!h) continue;
            printf("%zu\n", hash_size(h));
        }

        /* hash_empty <name> - print true or false */
        else if (strcmp(cmd, "hash_empty") == 0) {
            struct hash *h = get_hash(arg1);
            if (!h) continue;
            printf("%s\n", hash_empty(h) ? "true" : "false");
        }

        /* hash_clear <name> - remove and free all elements */
        else if (strcmp(cmd, "hash_clear") == 0) {
            struct hash *h = get_hash(arg1);
            if (!h) continue;
            hash_clear(h, hash_item_free);
        }

        /* ================================================================
         * BITMAP COMMANDS
         * ============================================================== */

        /* bitmap_set <name> <idx> <true|false> */
        else if (strcmp(cmd, "bitmap_set") == 0) {
            struct bitmap *bm = get_bitmap(arg1);
            if (!bm) continue;
            bitmap_set(bm, (size_t)atoi(arg2),
                       strcmp(arg3, "true") == 0);
        }

        /* bitmap_mark <name> <idx> - set bit to true */
        else if (strcmp(cmd, "bitmap_mark") == 0) {
            struct bitmap *bm = get_bitmap(arg1);
            if (!bm) continue;
            bitmap_mark(bm, (size_t)atoi(arg2));
        }

        /* bitmap_reset <name> <idx> - set bit to false */
        else if (strcmp(cmd, "bitmap_reset") == 0) {
            struct bitmap *bm = get_bitmap(arg1);
            if (!bm) continue;
            bitmap_reset(bm, (size_t)atoi(arg2));
        }

        /* bitmap_flip <name> <idx> - toggle bit */
        else if (strcmp(cmd, "bitmap_flip") == 0) {
            struct bitmap *bm = get_bitmap(arg1);
            if (!bm) continue;
            bitmap_flip(bm, (size_t)atoi(arg2));
        }

        /* bitmap_test <name> <idx> - print true or false */
        else if (strcmp(cmd, "bitmap_test") == 0) {
            struct bitmap *bm = get_bitmap(arg1);
            if (!bm) continue;
            printf("%s\n",
                   bitmap_test(bm, (size_t)atoi(arg2)) ? "true" : "false");
        }

        /* bitmap_set_all <name> <true|false> */
        else if (strcmp(cmd, "bitmap_set_all") == 0) {
            struct bitmap *bm = get_bitmap(arg1);
            if (!bm) continue;
            bitmap_set_all(bm, strcmp(arg2, "true") == 0);
        }

        /* bitmap_set_multiple <name> <start> <cnt> <true|false> */
        else if (strcmp(cmd, "bitmap_set_multiple") == 0) {
            struct bitmap *bm = get_bitmap(arg1);
            if (!bm) continue;
            bitmap_set_multiple(bm,
                                (size_t)atoi(arg2),
                                (size_t)atoi(arg3),
                                strcmp(arg4, "true") == 0);
        }

        /* bitmap_count <name> <start> <cnt> <true|false> - print count */
        else if (strcmp(cmd, "bitmap_count") == 0) {
            struct bitmap *bm = get_bitmap(arg1);
            if (!bm) continue;
            printf("%zu\n",
                   bitmap_count(bm,
                                (size_t)atoi(arg2),
                                (size_t)atoi(arg3),
                                strcmp(arg4, "true") == 0));
        }

        /* bitmap_contains <name> <start> <cnt> <true|false> */
        else if (strcmp(cmd, "bitmap_contains") == 0) {
            struct bitmap *bm = get_bitmap(arg1);
            if (!bm) continue;
            printf("%s\n",
                   bitmap_contains(bm,
                                   (size_t)atoi(arg2),
                                   (size_t)atoi(arg3),
                                   strcmp(arg4, "true") == 0)
                   ? "true" : "false");
        }

        /* bitmap_any <name> <start> <cnt> */
        else if (strcmp(cmd, "bitmap_any") == 0) {
            struct bitmap *bm = get_bitmap(arg1);
            if (!bm) continue;
            printf("%s\n",
                   bitmap_any(bm, (size_t)atoi(arg2), (size_t)atoi(arg3))
                   ? "true" : "false");
        }

        /* bitmap_none <name> <start> <cnt> */
        else if (strcmp(cmd, "bitmap_none") == 0) {
            struct bitmap *bm = get_bitmap(arg1);
            if (!bm) continue;
            printf("%s\n",
                   bitmap_none(bm, (size_t)atoi(arg2), (size_t)atoi(arg3))
                   ? "true" : "false");
        }

        /* bitmap_all <name> <start> <cnt> */
        else if (strcmp(cmd, "bitmap_all") == 0) {
            struct bitmap *bm = get_bitmap(arg1);
            if (!bm) continue;
            printf("%s\n",
                   bitmap_all(bm, (size_t)atoi(arg2), (size_t)atoi(arg3))
                   ? "true" : "false");
        }

        /* bitmap_scan <name> <start> <cnt> <true|false>
         * Print index of first matching run, or SIZE_MAX if not found. */
        else if (strcmp(cmd, "bitmap_scan") == 0) {
            struct bitmap *bm = get_bitmap(arg1);
            if (!bm) continue;
            printf("%zu\n",
                   bitmap_scan(bm,
                               (size_t)atoi(arg2),
                               (size_t)atoi(arg3),
                               strcmp(arg4, "true") == 0));
        }

        /* bitmap_scan_and_flip <name> <start> <cnt> <true|false>
         * Find first matching run, flip it, print its index. */
        else if (strcmp(cmd, "bitmap_scan_and_flip") == 0) {
            struct bitmap *bm = get_bitmap(arg1);
            if (!bm) continue;
            printf("%zu\n",
                   bitmap_scan_and_flip(bm,
                                        (size_t)atoi(arg2),
                                        (size_t)atoi(arg3),
                                        strcmp(arg4, "true") == 0));
        }

        /* bitmap_size <name> - print total number of bits */
        else if (strcmp(cmd, "bitmap_size") == 0) {
            struct bitmap *bm = get_bitmap(arg1);
            if (!bm) continue;
            printf("%zu\n", bitmap_size(bm));
        }

        /* bitmap_expand <name> <extra_bits>
         * Expand bitmap by extra_bits; old bitmap is freed internally. */
        else if (strcmp(cmd, "bitmap_expand") == 0) {
            int i = find_ds(arg1);
            if (i < 0 || store[i].type != DS_BITMAP) continue;
            struct bitmap *new_bm =
                bitmap_expand(store[i].bitmap, atoi(arg2));
            if (new_bm != NULL)
                store[i].bitmap = new_bm;
        }

        /* bitmap_dump <name> - print hex dump of the bitmap's raw bytes */
        else if (strcmp(cmd, "bitmap_dump") == 0) {
            struct bitmap *bm = get_bitmap(arg1);
            if (!bm) continue;
            bitmap_dump(bm);
        }

    } /* end while (fgets) */

    return 0;
}
