// How fast messages type (Sword and Shield 1.3.2; the addresses are Sword's): the F12 menu's text speeds, Faster and
// Instant, and the right speed at 60 fps.
//
// A message types in tries: so many per update, and one try in (interval + 1) shows a letter. The game picks both numbers
// from a table by the text speed in its Options, meant for 30 updates per second:
//             interval  tries           letters per second
//   Slow      1         1 (Latin 2)     15 (30)
//   Normal    0         1 (Latin 2)     30 (60)
//   Fast      0         3 (Latin 4)     90 (120)
//   (3)       0         255             all at once; not in the Options, for messages the game shows whole
// With 60 updates per second the same numbers type twice as fast, so there the gap between two letters is made twice as
// long. (The game also has a table for 60 updates per second. It isn't used here: its Slow is a third faster than this one,
// and its Fast a third slower outside the Latin alphabet.)
//
// A message that is there at once can also be over at once, sooner than the game expects: see box_animation_ended_hook.
#include "../hle.h"
#include "../settings.h"

void rt_register_fnhook_abs(uint64_t addr, int (*fn)(Cpu *c, uint64_t addr));  // runtime/fnhook.c
void rt_call_original(Cpu *c, uint64_t addr);
uint64_t swsh132_addr(uint64_t sword132);  // runtime/hle/swsh60.c: that address in the running build (Sword or Shield 1.3.2)
bool swsh60_enabled(void);  // runtime/hle/swsh60.c: the game runs at 60 fps

#define SET_SPEED 0x70013bcfa0ull       // (x0 = the text, w1 = the text speed, w2 = 1: it counts 60 updates per second)
#define SET_HELD_SPEED 0x70006800d0ull  // (x0 = the text, w1 = interval, w2 = tries): for this update, a button is held
#define SET_CLOSING 0x7000680090ull     // (x0 = the text, w1 = how it closes, w2 = updates it stays when it closes by itself)
#define BOX_ANIMATION_ENDED 0x700095a270ull  // (x0 = the battle's message box, w1 = which of its animations has ended)

// In the text, one byte each: the numbers in use, and the ones it goes back to after an update with a button held
#define TEXT_INTERVAL 0x9d
#define TEXT_TRIES 0xa4
#define TEXT_BASE_INTERVAL 0xa5
#define TEXT_BASE_TRIES 0xa6
#define TEXT_COUNTS_60 0x19c  // (two bytes) 1: the pauses written into a message count 60 updates per second

// In the battle's message box, one byte: 1 from the moment it is opened until it is told to close
#define BOX_OPEN 0x689

enum { SPEED_FAST = 2, SPEED_WHOLE = 3 };  // two of the game's own text speeds
enum { BOX_OPENING = 2 };  // one of the box's animations (closing is 3)

// A count that takes n + 1 updates, for twice as many updates (the game keeps it in a byte)
static uint8_t twice_as_long(uint32_t n) { return n > 127 ? 255 : (uint8_t)(2 * n + 1); }

static int set_speed_hook(Cpu *c, uint64_t addr) {
    uint8_t *text = (uint8_t *)(uintptr_t)c->x[0];
    bool at60 = swsh60_enabled(), faster = false;
    if ((uint32_t)c->x[1] < SPEED_WHOLE) {  // (a message the game shows whole stays so)
        faster = g_settings.text_speed == TEXT_FASTER;
        if (faster) c->x[1] = SPEED_FAST;
        else if (g_settings.text_speed == TEXT_INSTANT) c->x[1] = SPEED_WHOLE;
    }
    bool whole = (uint32_t)c->x[1] == SPEED_WHOLE;
    c->x[2] = 0;  // the table for 30 updates per second
    rt_call_original(c, addr);
    if (at60) *(uint16_t *)(text + TEXT_COUNTS_60) = 1;
    // Faster types twice as fast as Fast: at 60 fps by leaving the gap as it is, at 30 with twice the tries
    if (at60 && !faster && !whole) text[TEXT_INTERVAL] = text[TEXT_BASE_INTERVAL] = twice_as_long(text[TEXT_INTERVAL]);
    if (!at60 && faster) text[TEXT_TRIES] = text[TEXT_BASE_TRIES] = (uint8_t)(2 * text[TEXT_TRIES]);
    return 1;
}

// While a button is held the game types twice as fast: 1 off the interval, or twice the tries where it is 0. Slow's
// interval of 1 is 3 at 60 fps, and there twice as fast is 1, not 2.
static int set_held_speed_hook(Cpu *c, uint64_t addr) {
    (void)addr;
    if (swsh60_enabled() && (uint32_t)c->x[1] == 2) c->x[1] = 1;
    return 0;
}

static int set_closing_hook(Cpu *c, uint64_t addr) {
    (void)addr;
    if (swsh60_enabled()) c->x[2] = twice_as_long((uint32_t)c->x[2] & 0xff);
    return 0;
}

// The battle's message box shows itself when its opening animation ends (5 frames) and hides when its closing one does (3).
// Closing doesn't stop the opening. The game never needed that: its text is still typing while the box opens. But with a
// faster text speed and a press of A in the box's first moments the message is over by then, the box closes before it has
// finished opening, and the late "opened" showed it again: it stayed there, over the battle's menus, until the next message.
// So "opened" counts only while the box is still meant to be open.
static int box_animation_ended_hook(Cpu *c, uint64_t addr) {
    (void)addr;
    const uint8_t *box = (const uint8_t *)(uintptr_t)c->x[0];
    return (uint32_t)c->x[1] == BOX_OPENING && !box[BOX_OPEN];  // 1: the game's own handler doesn't run
}

static bool g_known;
bool textspeed_known(void) { return g_known; }  // (the F12 menu: the choice is offered)

// runtime/hle/swsh60.c, before each boot: version 1.3.2 only
void textspeed_configure(bool v132) {
    g_known = v132;
    if (!v132) return;
    rt_register_fnhook_abs(swsh132_addr(SET_SPEED), set_speed_hook);
    rt_register_fnhook_abs(swsh132_addr(SET_HELD_SPEED), set_held_speed_hook);
    rt_register_fnhook_abs(swsh132_addr(SET_CLOSING), set_closing_hook);
    rt_register_fnhook_abs(swsh132_addr(BOX_ANIMATION_ENDED), box_animation_ended_hook);
}
