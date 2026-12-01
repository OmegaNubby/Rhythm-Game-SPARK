#ifndef RENDER_H
#define RENDER_H

#include "game_state.h"

void render_init(void);

// Draw one frame. Redraw only what changed where possible.
// pressed_lanes uses bit N to indicate that lane N's FSR is currently down.
void render_frame(const game_state_t *st, const note_view_t *notes, int count,
                  uint8_t pressed_lanes);

#endif // RENDER_H