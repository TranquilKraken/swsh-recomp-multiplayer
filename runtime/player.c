// The player's id and name: runtime/player.h.
#include "player.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rt.h"
#include "settings.h"

void fs_save_path(char *out, size_t cap, const char *sub);  // runtime/services/fs.c

// ------------------------------------------------------------------ the id
static uint8_t g_id[16] = {0x4c, 0x41, 0x52, 0x65, 0x63, 0x6f, 0x6d, 0x70, 0x01, 0, 0, 0, 0, 0, 0, 0x01};

static bool g_id_is_own;

static bool parse_id(const char *text, uint8_t id[16]) {
    if (strlen(text) != 32 || strspn(text, "0123456789abcdefABCDEF") != 32) return false;
    for (int i = 0; i < 16; i++) sscanf(text + 2 * i, "%2hhx", &id[i]);
    return true;
}

void player_use_own_id(void) {
    g_id_is_own = true;
    if (parse_id(g_settings.player_id, g_id)) return;
    for (int i = 0; i < 16; i++) g_id[i] = (uint8_t)arc4random();
    for (int i = 0; i < 16; i++) snprintf(g_settings.player_id + 2 * i, 3, "%02x", g_id[i]);
    LOG("[player] made this install's own id\n");
    settings_save();
}

const uint8_t *player_user_id(void) { return g_id; }

uint64_t player_account_id(void) {
    if (!g_id_is_own) return 0x1234567890abcdefull;
    uint64_t a, b;
    memcpy(&a, g_id, 8);
    memcpy(&b, g_id + 8, 8);
    return a ^ b;
}

// ------------------------------------------------------------------ the name in the save
// A Sword / Shield save is a list of blocks, {uint32_t key; uint8_t type; [sizes]; data}, then a 32 byte hash. Two
// layers hide it: the whole file is XORed with a fixed pad, and everything after a block's key with a stream made from
// that key. (Format: PKHeX's SwishCrypto; checked against a 1.3.2 save.) We only read it, so the hash doesn't matter.
#define SAVE_HASH_SIZE 32
#define MY_STATUS_KEY 0xF25C070Eu  // the block with the trainer's name, id, looks...
#define MY_STATUS_NAME 0xB0        // UTF-16, 12 characters and a zero
#define NAME_LENGTH 12

static const uint8_t k_pad[127] = {
    0xA0, 0x92, 0xD1, 0x06, 0x07, 0xDB, 0x32, 0xA1, 0xAE, 0x01, 0xF5, 0xC5, 0x1E, 0x84, 0x4F, 0xE3,
    0x53, 0xCA, 0x37, 0xF4, 0xA7, 0xB0, 0x4D, 0xA0, 0x18, 0xB7, 0xC2, 0x97, 0xDA, 0x5F, 0x53, 0x2B,
    0x75, 0xFA, 0x48, 0x16, 0xF8, 0xD4, 0x8A, 0x6F, 0x61, 0x05, 0xF4, 0xE2, 0xFD, 0x04, 0xB5, 0xA3,
    0x0F, 0xFC, 0x44, 0x92, 0xCB, 0x32, 0xE6, 0x1B, 0xB9, 0xB1, 0x2E, 0x01, 0xB0, 0x56, 0x53, 0x36,
    0xD2, 0xD1, 0x50, 0x3D, 0xDE, 0x5B, 0x2E, 0x0E, 0x52, 0xFD, 0xDF, 0x2F, 0x7B, 0xCA, 0x63, 0x50,
    0xA4, 0x67, 0x5D, 0x23, 0x17, 0xC0, 0x52, 0xE1, 0xA6, 0x30, 0x7C, 0x2B, 0xB6, 0x70, 0x36, 0x5B,
    0x2A, 0x27, 0x69, 0x33, 0xF5, 0x63, 0x7B, 0x36, 0x3F, 0x26, 0x9B, 0xA3, 0xED, 0x7A, 0x53, 0x00,
    0xA4, 0x48, 0xB3, 0x50, 0x9E, 0x14, 0xA0, 0x52, 0xDE, 0x7E, 0x10, 0x2B, 0x1B, 0x77, 0x6E};

typedef struct { const uint8_t *data; size_t size, at; uint32_t stream; int used; } SaveReader;

static uint32_t next_random(uint32_t x) {  // xorshift
    x ^= x << 2;
    x ^= x >> 15;
    return x ^ x << 13;
}

static uint8_t raw_byte(SaveReader *r) {  // past the end: zeros (callers check at against size)
    uint8_t b = r->at < r->size ? r->data[r->at] ^ k_pad[r->at % sizeof k_pad] : 0;
    r->at++;
    return b;
}

static uint32_t begin_block(SaveReader *r) {
    uint32_t key = 0;
    for (int i = 0; i < 4; i++) key |= (uint32_t)raw_byte(r) << 8 * i;
    r->stream = key;
    for (int bits = __builtin_popcount(key); bits > 0; bits--) r->stream = next_random(r->stream);
    r->used = 0;
    return key;
}

static uint8_t block_byte(SaveReader *r) {
    if (r->used == 4) r->stream = next_random(r->stream), r->used = 0;
    return raw_byte(r) ^ (uint8_t)(r->stream >> 8 * r->used++);
}

static uint32_t block_u32(SaveReader *r) {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) v |= (uint32_t)block_byte(r) << 8 * i;
    return v;
}

// The size of a block's data, read from its header. -1: not a type a save has.
static int64_t block_data_size(SaveReader *r) {
    static const int8_t k_value_size[] = {[3] = 1, [8] = 1, [9] = 2, [10] = 4, [11] = 8, [12] = 1, [13] = 2, [14] = 4,
                                          [15] = 8, [16] = 4, [17] = 8};
    enum { TYPE_FALSE = 1, TYPE_TRUE, TYPE_BOOL, TYPE_OBJECT, TYPE_ARRAY };
    uint8_t type = block_byte(r);
    if (type >= TYPE_FALSE && type <= TYPE_BOOL) return 0;
    if (type == TYPE_OBJECT) return block_u32(r);
    int64_t count = 1;
    if (type == TYPE_ARRAY) {
        count = block_u32(r);
        type = block_byte(r);
    }
    return type < sizeof k_value_size && k_value_size[type] ? count * k_value_size[type] : -1;
}

// Leaves the reader at the data of the block with this key.
static bool find_block(SaveReader *r, uint32_t key, size_t min_size) {
    while (r->at < r->size) {
        uint32_t k = begin_block(r);
        int64_t size = block_data_size(r);
        if (size < 0 || r->at > r->size || (uint64_t)size > r->size - r->at) return false;
        if (k == key) return (uint64_t)size >= min_size;
        r->at += (size_t)size;
    }
    return false;
}

// UTF-16 to UTF-8, whole characters only. A name of 12 Japanese characters is 36 bytes: the last ones don't fit.
static void to_utf8(const uint16_t *in, int n, char out[PLAYER_NAME_SIZE]) {
    size_t at = 0;
    for (int i = 0; i < n && in[i]; i++) {
        uint32_t c = in[i];
        int length = c < 0x80 ? 1 : c < 0x800 ? 2 : 3;  // (names have no characters beyond 16 bits)
        if (at + (size_t)length >= PLAYER_NAME_SIZE) break;
        if (length == 1) out[at++] = (char)c;
        else {
            out[at++] = (char)(length == 2 ? 0xC0 | c >> 6 : 0xE0 | c >> 12);
            if (length == 3) out[at++] = (char)(0x80 | (c >> 6 & 0x3F));
            out[at++] = (char)(0x80 | (c & 0x3F));
        }
    }
    out[at] = 0;
}

static uint8_t *read_file(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *data = NULL;
    long n = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
    if (n > SAVE_HASH_SIZE && !fseek(f, 0, SEEK_SET) && (data = malloc((size_t)n)) && fread(data, 1, (size_t)n, f) != (size_t)n) {
        free(data);
        data = NULL;
    }
    fclose(f);
    *size = data ? (size_t)n : 0;
    return data;
}

bool player_name_from_save(const char *path, char out[PLAYER_NAME_SIZE]) {
    size_t size;
    uint8_t *data = read_file(path, &size);
    if (!data) return false;
    SaveReader r = {.data = data, .size = size - SAVE_HASH_SIZE};
    bool found = find_block(&r, MY_STATUS_KEY, MY_STATUS_NAME + 2 * NAME_LENGTH);
    if (found) {
        for (int i = 0; i < MY_STATUS_NAME; i++) block_byte(&r);  // (the stream has to run through what is before it)
        uint16_t name[NAME_LENGTH];
        for (int i = 0; i < NAME_LENGTH; i++) {
            name[i] = block_byte(&r);
            name[i] |= (uint16_t)(block_byte(&r) << 8);
        }
        to_utf8(name, NAME_LENGTH, out);
    }
    free(data);
    return found && out[0];
}

void player_nickname(char out[PLAYER_NAME_SIZE]) {
    char path[1200];
    fs_save_path(path, sizeof path, "save_0/main");
    if (!player_name_from_save(path, out)) strcpy(out, "Player");
}
