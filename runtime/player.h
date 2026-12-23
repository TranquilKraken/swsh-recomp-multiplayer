// Who is playing on this install, as other players and the game see it: the console user's id and nickname.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PLAYER_NAME_SIZE 0x21  // UTF-8 with the final zero: the size the console uses

// The id of this install in the multiplayer: random, made once and kept in larecomp.ini (player_id). Call after
// settings_load. Without it the id is a fixed one, the same on every install, as it always was offline.
void player_use_own_id(void);

const uint8_t *player_user_id(void);     // 16 bytes
uint64_t player_account_id(void);        // the network account's number, made from the id

// The character's name in the game's save, or "Player" when there is none yet. Read from the save at every call.
void player_nickname(char out[PLAYER_NAME_SIZE]);

// The name in the save file at path. false: no such file, or not a Sword / Shield save.
bool player_name_from_save(const char *path, char out[PLAYER_NAME_SIZE]);
