// The mods that come with the port: which are on, whether they can be used, and making them (runtime/includedmods.h).
//
// A made mod is a folder, <cache>/included-mods/<name>/: its romfs/, and made-from.txt, which says what it was made from.
// That file is written last. So a folder without it, or with other contents, is unfinished or out of date, and is made
// again. Everything here can be made again at any time, which is why it is in the cache folder.
#include "includedmods.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "hle.h"
#include "mods.h"
#include "paths.h"
#include "platform.h"
#include "settings.h"

void settings_load(void);
bool swsh60_is_sword132(const char *exefs);  // runtime/hle/swsh60.c

// name: in larecomp.ini and in tools/swsh/included_mods/build.py.
// main_file: the game file the mod is about. A mod of the player's own with that file too is its rival: with both on,
// some screens would come from one and some from the other.
static const struct {
    const char *name, *main_file;
    bool sword132_only;
} k_mods[INCLUDED_MODS] = {
    [INCLUDED_GYM_OUTFITS] = {"gym-outfits", "bin/archive/field/resident/placement.gfpak", true},
    [INCLUDED_BLACK_MENUS] = {"black-menus", "bin/appli/common_bg/bin/common_bg_white_00.arc", false},
    [INCLUDED_BLACK_MENUS_SWAPPED_XY] = {"black-menus-swapped-xy", "bin/appli/common_bg/bin/common_bg_white_00.arc", false},
};

static char g_root[1024] = "extracted";
void included_mods_game(const char *root) { snprintf(g_root, sizeof g_root, "%s", root); }

// ------------------------------------------------------------------ the player's choice
// g_settings.included: the names of the ones that are on, '|' between them
static void read_choice(bool on[INCLUDED_MODS]) {
    memset(on, 0, sizeof(bool) * INCLUDED_MODS);
    char list[sizeof g_settings.included];
    snprintf(list, sizeof list, "%s", g_settings.included);
    for (char *save = NULL, *name = strtok_r(list, "|", &save); name; name = strtok_r(NULL, "|", &save))
        for (int i = 0; i < INCLUDED_MODS; i++)
            if (!strcmp(name, k_mods[i].name)) on[i] = true;
    // (never both, whatever the file says: someone can have edited it)
    if (on[INCLUDED_BLACK_MENUS]) on[INCLUDED_BLACK_MENUS_SWAPPED_XY] = false;
}

bool included_mod_on(int mod) {
    bool on[INCLUDED_MODS];
    read_choice(on);
    return on[mod];
}

void included_mod_switch(int mod, bool turn_on) {
    bool on[INCLUDED_MODS];
    read_choice(on);
    on[mod] = turn_on;
    if (turn_on && mod == INCLUDED_BLACK_MENUS) on[INCLUDED_BLACK_MENUS_SWAPPED_XY] = false;
    if (turn_on && mod == INCLUDED_BLACK_MENUS_SWAPPED_XY) on[INCLUDED_BLACK_MENUS] = false;
    char *list = g_settings.included;
    size_t cap = sizeof g_settings.included;
    list[0] = 0;
    for (int i = 0; i < INCLUDED_MODS; i++)
        if (on[i]) {
            if (list[0]) strlcat(list, "|", cap);
            strlcat(list, k_mods[i].name, cap);
        }
}

// ------------------------------------------------------------------ whether it can be used
static bool file_exists(const char *path) {
    struct stat sb;
    return !stat(path, &sb) && S_ISREG(sb.st_mode);
}

const char *included_mod_rival(int mod) { return mod_with_file(k_mods[mod].main_file); }

IncludedState included_mod_state(int mod) {
    char exefs[1100], program[1150];
    snprintf(exefs, sizeof exefs, "%s/exefs", g_root);
    snprintf(program, sizeof program, "%s/main", exefs);
    // (no game files set up yet: the switch can be used, and the version is looked at when there is one)
    if (k_mods[mod].sword132_only && file_exists(program) && !swsh60_is_sword132(exefs)) return INCLUDED_NEEDS_SWORD_132;
    return included_mod_rival(mod) ? INCLUDED_HAS_RIVAL : INCLUDED_USABLE;
}

static bool is_wanted(int mod) { return included_mod_on(mod) && included_mod_state(mod) == INCLUDED_USABLE; }

// ------------------------------------------------------------------ making them
static void mods_folder(char *out, size_t cap) { snprintf(out, cap, "%s/included-mods", rt_cache_dir()); }

static void mod_file(int mod, const char *file, char *out, size_t cap) {
    char folder[1024];
    mods_folder(folder, sizeof folder);
    snprintf(out, cap, "%s/%s/%s", folder, k_mods[mod].name, file);
}

static void game_image(char *out, size_t cap) { snprintf(out, cap, "%s/romfs.bin", g_root); }

// What a mod made now would be made from: this version of the port and these game files
static void current_source(char *out, size_t cap) {
    char image[1100];
    struct stat sb;
    game_image(image, sizeof image);
    if (stat(image, &sb)) memset(&sb, 0, sizeof sb);
    snprintf(out, cap, "%s, game files %lld %lld", RT_APP_VERSION, (long long)sb.st_size, (long long)sb.st_mtime);
}

static bool is_made(int mod) {
    char path[1200], made_from[128] = "", source[128];
    mod_file(mod, "made-from.txt", path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    size_t n = fread(made_from, 1, sizeof made_from - 1, f);
    fclose(f);
    made_from[n] = 0;
    current_source(source, sizeof source);
    return !strcmp(made_from, source);
}

static bool mark_as_made(int mod) {
    char path[1200], source[128];
    mod_file(mod, "made-from.txt", path, sizeof path);
    current_source(source, sizeof source);
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fputs(source, f) >= 0;
    return fclose(f) == 0 && ok;
}

static void remove_mod(int mod) {
    char folder[1200];
    mod_file(mod, "", folder, sizeof folder);
    folder[strlen(folder) - 1] = 0;  // (the '/')
    struct stat sb;
    if (!stat(folder, &sb)) plat_remove_tree(folder);
}

typedef struct {
    char program[1100], script[1100];  // script: "" for a release's modbuilder, which has it inside
} Builder;

static bool find_builder(Builder *b) {
    b->script[0] = 0;
    if (rt_resource("modbuilder/modbuilder" PLAT_EXE_SUFFIX, NULL, b->program, sizeof b->program)) return true;
    return rt_resource(NULL, "." PLAT_VENV_PYTHON, b->program, sizeof b->program) &&  // (a source checkout: .venv)
           rt_resource(NULL, "tools/swsh/included_mods/build.py", b->script, sizeof b->script);
}

static void copy_to_log(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f)) LOG("[mods]   %.*s\n", (int)strcspn(line, "\r\n"), line);
    fclose(f);
}

static bool make(const Builder *b, int mod) {
    char image[1100], folder[1024], output[1100];
    game_image(image, sizeof image);
    mods_folder(folder, sizeof folder);
    snprintf(output, sizeof output, "%s/last-run.txt", folder);
    mkdir(rt_cache_dir(), 0755);
    mkdir(folder, 0755);
    remove_mod(mod);  // (an earlier version may have changed a file that this one leaves alone)

    const char *argv[6];
    int n = 0;
    argv[n++] = b->program;
    if (b->script[0]) argv[n++] = b->script;
    argv[n++] = image, argv[n++] = folder, argv[n++] = k_mods[mod].name;
    argv[n] = NULL;
    PlatProc p = plat_spawn(argv, output, false);
    int code = p ? plat_proc_wait(p, true) : -1;
    if (code == 0 && mark_as_made(mod)) {
        LOG("[mods] made %s\n", k_mods[mod].name);
        return true;
    }
    LOG("[mods] couldn't make %s (exit code %d):\n", k_mods[mod].name, code);
    copy_to_log(output);
    return false;
}

static int g_failed;
int included_mods_failed(void) { return g_failed; }

static bool make_all(const bool wanted[INCLUDED_MODS]) {
    Builder b;
    bool have_builder = find_builder(&b), all_made = true;
    for (int i = 0; i < INCLUDED_MODS; i++) {
        if (!wanted[i]) {
            remove_mod(i);  // (they take up to 85 MB, and are made again in a second or two)
            continue;
        }
        // (in a source checkout the scripts may have been changed since: always made again)
        if (is_made(i) && !(have_builder && b.script[0])) continue;
        if (!have_builder) LOG("[mods] couldn't make %s: modbuilder is missing\n", k_mods[i].name);
        if (!have_builder || !make(&b, i)) g_failed = i, all_made = false;
    }
    return all_made;
}

static void find_wanted(bool wanted[INCLUDED_MODS]) {
    for (int i = 0; i < INCLUDED_MODS; i++) wanted[i] = is_wanted(i);
}

bool included_mods_make(void) {
    settings_load();  // (read once; without the start screen nothing has read larecomp.ini yet)
    bool wanted[INCLUDED_MODS];
    find_wanted(wanted);
    bool all_made = make_all(wanted);
    mods_changed();
    return all_made;
}

// The start screen goes on drawing meanwhile, and looks at the player's own mods for it (runtime/mods.c). So everything
// that needs those is done before the thread starts and after it ended, and the thread only makes files.
static _Atomic int g_making;
static bool g_wanted[INCLUDED_MODS];

static void *make_thread(void *arg) {
    (void)arg;
    g_making = make_all(g_wanted) ? INCLUDED_MADE : INCLUDED_FAILED;
    return NULL;
}

void included_mods_make_start(void) {
    if (g_making == INCLUDED_MAKING) return;
    find_wanted(g_wanted);
    g_making = INCLUDED_MAKING;
    pthread_t t;
    pthread_create(&t, NULL, make_thread, NULL);
    pthread_detach(t);
}

IncludedMaking included_mods_making(void) { return g_making; }

bool included_mod_in_use(int mod, const char **name, char *romfs, size_t cap) {
    if (!is_wanted(mod) || !is_made(mod)) return false;
    if (name) *name = k_mods[mod].name;
    if (romfs) mod_file(mod, "romfs", romfs, cap);
    return true;
}
