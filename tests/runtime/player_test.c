// Tests for runtime/player.c: this install's id, and the name in a save. The saves are made here, no game file is used.
// player_test [<save file>]: with a file, prints the name in it instead.
#include "../../runtime/player.c"

Settings g_settings;
static int g_saved;
void settings_save(void) { g_saved++; }
void rt_log(const char *fmt, ...) { (void)fmt; }
#define SAVE_PATH "build/player_test.sav"
static const char *g_save_path = SAVE_PATH;
void fs_save_path(char *out, size_t cap, const char *sub) { (void)sub; snprintf(out, cap, "%s", g_save_path); }

static int g_failures;
static void check(bool ok, const char *what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    g_failures += !ok;
}

// ------------------------------------------------------------------ a made-up save
static uint8_t g_save[8192];
static size_t g_size;

// The stream is its own inverse, so the reader's own functions hide the data too.
static void put_block(uint32_t key, const uint8_t *plain, size_t size) {
    SaveReader r = {.data = g_save, .size = sizeof g_save, .at = g_size};
    memset(g_save + g_size, 0, size + 4);
    for (int i = 0; i < 4; i++) g_save[g_size + i] = (uint8_t)(key >> 8 * i) ^ k_pad[(g_size + i) % sizeof k_pad];
    begin_block(&r);
    for (size_t i = 0; i < size; i++) {
        uint8_t hidden = block_byte(&r) ^ plain[i];
        g_save[g_size + 4 + i] = hidden;
    }
    g_size += 4 + size;
}

static void make_save(const uint16_t name[NAME_LENGTH]) {
    static const uint8_t k_true[] = {2}, k_u32[] = {10, 1, 2, 3, 4}, k_array[] = {5, 3, 0, 0, 0, 9, 1, 1, 2, 2, 3, 3};
    uint8_t status[5 + 0x110] = {4, 0x10, 0x01};  // an object of 0x110 bytes
    memcpy(status + 5 + MY_STATUS_NAME, name, 2 * NAME_LENGTH);
    g_size = 0;
    put_block(0x00000001, k_true, sizeof k_true);
    put_block(0x12345678, k_u32, sizeof k_u32);
    put_block(0xDEADBEEF, k_array, sizeof k_array);
    put_block(MY_STATUS_KEY, status, sizeof status);
    put_block(0xFFFFFFFF, k_true, sizeof k_true);
    memset(g_save + g_size, 0, SAVE_HASH_SIZE);
    g_size += SAVE_HASH_SIZE;
}

static void write_save(size_t size) {
    FILE *f = fopen(SAVE_PATH, "wb");
    if (!f) exit(2);
    fwrite(g_save, 1, size, f);
    fclose(f);
}

static bool reads_as(const uint16_t name[NAME_LENGTH], const char *expected) {
    char got[PLAYER_NAME_SIZE] = "";
    make_save(name);
    write_save(g_size);
    player_nickname(got);
    return !strcmp(got, expected);
}

// ------------------------------------------------------------------ the tests
static void test_names(void) {
    check(reads_as((uint16_t[NAME_LENGTH]){'L', 'e', 'o', 'n'}, "Leon"), "reads a short name");
    check(reads_as((uint16_t[NAME_LENGTH]){'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L'}, "ABCDEFGHIJKL"),
          "reads a name of 12 letters");
    check(reads_as((uint16_t[NAME_LENGTH]){'Z', 'o', 0xEB}, "Zo\xC3\xAB"), "reads an accent");
    uint16_t japanese[NAME_LENGTH];
    for (int i = 0; i < NAME_LENGTH; i++) japanese[i] = 0x30A2;
    char ten[31] = "";
    for (int i = 0; i < 10; i++) strcat(ten, "\xE3\x82\xA2");
    check(reads_as(japanese, ten), "cuts a long Japanese name between characters");
    check(reads_as((uint16_t[NAME_LENGTH]){0}, "Player"), "an empty name is \"Player\"");
    g_save_path = "build/no-such-file.sav";
    char name[PLAYER_NAME_SIZE];
    player_nickname(name);
    check(!strcmp(name, "Player"), "no save yet is \"Player\"");
    g_save_path = SAVE_PATH;
}

static void test_damaged(void) {
    char name[PLAYER_NAME_SIZE];
    make_save((uint16_t[NAME_LENGTH]){'L', 'e', 'o', 'n'});
    bool all_fine = true;
    for (size_t size = 0; size < g_size; size += 3) {
        write_save(size);
        player_nickname(name);
        all_fine = all_fine && (!strcmp(name, "Player") || !strcmp(name, "Leon"));
    }
    check(all_fine, "a save cut short anywhere gives the name or \"Player\"");
    srand(1);
    for (int i = 0; i < 300; i++) {
        for (size_t b = 0; b < sizeof g_save; b++) g_save[b] = (uint8_t)rand();
        write_save(sizeof g_save);
        player_nickname(name);
        all_fine = all_fine && memchr(name, 0, sizeof name);
    }
    check(all_fine, "random files are survived");
}

static void test_id(void) {
    uint8_t first[16], fixed[16];
    memcpy(fixed, player_user_id(), 16);
    check(player_account_id() == 0x1234567890abcdefull, "without multiplayer the account is the old fixed one");
    player_use_own_id();
    memcpy(first, player_user_id(), 16);
    check(memcmp(first, fixed, 16) && strlen(g_settings.player_id) == 32 && g_saved == 1, "makes an id and saves it");
    memset(g_id, 0, sizeof g_id);
    player_use_own_id();
    check(!memcmp(first, player_user_id(), 16) && g_saved == 1, "the next start has the same id");
    strcpy(g_settings.player_id, "not an id");
    player_use_own_id();
    check(memcmp(first, player_user_id(), 16) && g_saved == 2, "a damaged id is replaced, and never like the last one");
}

int main(int argc, char **argv) {
    if (argc > 1) {
        char name[PLAYER_NAME_SIZE];
        printf("%s\n", player_name_from_save(argv[1], name) ? name : "(none)");
        return 0;
    }
    test_names();
    test_damaged();
    test_id();
    remove(SAVE_PATH);
    return g_failures != 0;
}
