#include <stdio.h>
#include "pico/stdlib.h"
#include "pins.h"
#include "game_state.h"
#include "tile_input.h"
#include "chart.h"
#include "audio.h"
#include "render.h"
#include "ui.h"

#define UI_PERIOD_US 100000   // refresh LCD/7-seg at 10 Hz (I2C is slow)

int main(void) {
    stdio_init_all();
    sleep_ms(1500);                       // let USB serial come up
    printf("Rhythm game boot\n");

    tile_input_init();
    audio_init();
    render_init();
    ui_init();
    game_init();

    if (!chart_init()) {
        printf("SD init failed or no songs\n");
    }

    uint32_t last_ui = 0;
    bool resume_countdown_active = false;
    uint32_t resume_countdown_start_ms = 0;
    int pause_overlay_countdown = -1;

    while (true) {
        const game_state_t *s = game_get_state();

        switch (s->phase) {
        case GAME_MENU: {
            int count = chart_count();
            if (count <= 0) {
                printf("No songs on SD card\n");
                sleep_ms(2000);
                chart_init();             // retry (card may have been inserted)
                break;
            }
            int song = ui_menu_select_song(count);
            uint8_t diff = ui_menu_select_difficulty();
            game_start(song, diff);
            if (game_get_state()->phase != GAME_PLAYING) {
                printf("Could not start song %d (check SD card / WAV file)\n", song);
                sleep_ms(2000);
            }
            break;
        }

        case GAME_PLAYING: {
            if (ui_get_key() == '*') {
                game_pause();
                s = game_get_state();

                note_view_t views[MAX_NOTE_VIEWS];
                int n = game_get_note_views(views, MAX_NOTE_VIEWS);
                render_frame(s, views, n, tile_input_pressed_mask());
                render_pause_overlay(0);
                ui_update(s);

                resume_countdown_active = false;
                pause_overlay_countdown = 0;
                break;
            }

            audio_refill();
            tile_input_poll();
            game_update();

            // Get the latest game state after updating.
            s = game_get_state();

            note_view_t views[MAX_NOTE_VIEWS];
            int n = game_get_note_views(views, MAX_NOTE_VIEWS);

            render_frame(s, views, n, tile_input_pressed_mask());

            uint32_t t = time_us_32();
            if (t - last_ui >= UI_PERIOD_US) {
                ui_update(s);
                last_ui = t;
            }
            break;
        }

        case GAME_PAUSED: {
            tile_input_poll();
            char key = ui_get_key();
            uint32_t now = to_ms_since_boot(get_absolute_time());

            if (key == 'D') {
                game_stop();
                render_reset();
                resume_countdown_active = false;
                pause_overlay_countdown = -1;
                break;
            }

            if (key == '*' && !resume_countdown_active) {
                resume_countdown_active = true;
                resume_countdown_start_ms = now;
                pause_overlay_countdown = -1;
            }

            if (resume_countdown_active) {
                uint32_t elapsed = now - resume_countdown_start_ms;
                if (elapsed >= 3000) {
                    game_resume();
                    render_reset();
                    resume_countdown_active = false;
                    pause_overlay_countdown = -1;
                    break;
                }

                int countdown = 3 - (int)(elapsed / 1000);
                if (countdown != pause_overlay_countdown) {
                    render_pause_overlay((uint8_t)countdown);
                    pause_overlay_countdown = countdown;
                }
            }

            sleep_ms(10);
            break;
        }

        case GAME_RESULTS: {
            ui_update(s);
            printf("Done. score=%lu max_combo=%u hits=%u misses=%u\n",
                   (unsigned long)s->score, s->max_combo, s->hits, s->misses);

            uint32_t results_start_ms =
                to_ms_since_boot(get_absolute_time());
            int last_countdown = -1;
            while (true) {
                uint32_t elapsed_ms =
                    to_ms_since_boot(get_absolute_time()) - results_start_ms;
                if (elapsed_ms >= RESULTS_DISPLAY_MS)
                    break;

                uint8_t seconds_remaining =
                    (uint8_t)((RESULTS_DISPLAY_MS - elapsed_ms + 999u) / 1000u);
                if (seconds_remaining != last_countdown) {
                    render_results(s, seconds_remaining);
                    last_countdown = seconds_remaining;
                }

                ui_update(s);
                if (ui_get_key() == '*')
                    break;
                sleep_ms(50);
            }
            game_stop();
            render_reset();
            break;
        }

        default:
            audio_refill();
            break;
        }
    }
}