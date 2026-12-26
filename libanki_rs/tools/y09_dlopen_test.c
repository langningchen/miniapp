/* Minimal uClibc harness for loading the Y09 libanki.so on device. */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef char *(*init_fn)(const char *, const char *);
typedef char *(*noarg_fn)(void);
typedef void (*free_fn)(char *);
typedef int (*destroy_fn)(void);

int main(int argc, char **argv)
{
    const char *lib = argc > 1 ? argv[1] : "/userdisk/libanki.so";
    const char *coll = argc > 2 ? argv[2] : "/tmp/anki_y09_test/collection.anki2";
    void *h = dlopen(lib, RTLD_NOW);
    if (!h) {
        fprintf(stderr, "dlopen FAILED: %s\n", dlerror());
        return 1;
    }
    printf("dlopen OK: %s\n", lib);
    const char *req[] = {
        "anki_init", "anki_get_decks", "anki_get_due_cards", "anki_get_due_counts",
        "anki_get_next_card", "anki_get_card", "anki_answer_card", "anki_suspend_card",
        "anki_bury_card", "anki_undo_answer", "anki_sync_login", "anki_sync_normal",
        "anki_sync_full", "anki_sync_upload", "anki_debug_state", "anki_free_string",
        "anki_destroy", NULL
    };
    for (int i = 0; req[i]; i++) {
        if (!dlsym(h, req[i])) {
            fprintf(stderr, "MISSING symbol %s: %s\n", req[i], dlerror());
            return 2;
        }
    }
    const char *opt[] = { "anki_answer_card_with_time", "anki_get_next_labels",
        "anki_studied_today", "anki_get_due_cards_limit", "anki_redo",
        "anki_unbury_card", "anki_unbury_deck", "anki_rebuild_filtered_deck",
        "anki_empty_filtered_deck", "anki_set_deck_collapsed", "anki_get_deck_collapsed", NULL };
    for (int i = 0; opt[i]; i++) {
        if (!dlsym(h, opt[i])) {
            fprintf(stderr, "MISSING optional symbol %s\n", opt[i]);
            return 3;
        }
    }
    printf("all %d required + optional symbols found\n", 17 + 11);
    if (argc > 3 && strcmp(argv[3], "--symbols-only") == 0) {
        dlclose(h);
        return 0;
    }
    char dir[512];
    snprintf(dir, sizeof(dir), "%s", coll);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = 0; mkdir(dir, 0755); }
    init_fn init = (init_fn)dlsym(h, "anki_init");
    free_fn free_s = (free_fn)dlsym(h, "anki_free_string");
    noarg_fn get_decks = (noarg_fn)dlsym(h, "anki_get_decks");
    noarg_fn debug_state = (noarg_fn)dlsym(h, "anki_debug_state");
    destroy_fn destroy = (destroy_fn)dlsym(h, "anki_destroy");
    char *r = init(coll, "zh-CN");
    printf("anki_init -> %s\n", r ? r : "(null)");
    if (r) free_s(r);
    r = get_decks();
    printf("anki_get_decks -> %.200s%s\n", r ? r : "(null)", (r && strlen(r) > 200) ? "..." : "");
    if (r) free_s(r);
    r = debug_state();
    printf("anki_debug_state -> %.200s%s\n", r ? r : "(null)", (r && strlen(r) > 200) ? "..." : "");
    if (r) free_s(r);
    destroy();
    dlclose(h);
    printf("ALL OK\n");
    return 0;
}
