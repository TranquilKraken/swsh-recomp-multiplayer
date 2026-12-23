// The Multiplayer pages (the network itself: runtime/vnet.c). The start screen has the settings; the F12 menu only
// shows the state, because the network starts with the game and changing it there would drop everyone connected.
#pragma once

void ui_page_multiplayer_settings(void);  // start screen: saves larecomp.ini by itself
void ui_page_multiplayer_status(void);    // F12 menu
