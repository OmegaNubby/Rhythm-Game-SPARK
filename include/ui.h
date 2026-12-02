#ifndef UI_H
#define UI_H

#include "game_state.h"

#define RESULTS_DISPLAY_MS 9000u

// Public UI API functions required by the engine
void ui_init(void);
char ui_get_key(void);
void ui_update(const game_state_t *st);
int  ui_menu_select_song(int count);
uint8_t ui_menu_select_difficulty(void);

#endif // UI_H