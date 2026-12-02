
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>

#include "pico/stdlib.h"
#include "hardware/adc.h"

#include "pins.h"
#include "game_state.h"
#include "ui.h"
#include "lcd.h"
#include "audio.h"
#include "chart.h"
#include "tile_input.h"
#include "render.h"

#define TEST_UPDATE_INTERVAL_US 100000

static void show_error(const char *message) {
    printf("INTEGRATION TEST ERROR: %s\n", message);

    lcd_clear();
    lcd_set_cursor(0, 0);
    lcd_write_string("TEST ERROR:");
    lcd_set_cursor(1, 0);
    lcd_write_string(message);

    while (true) {
        sleep_ms(1000);
    }
}

static uint16_t read_fsr(int lane) {
    adc_select_input(FSR_ADC_CHANNEL(lane));
    return adc_read();
}

static int count_chart_notes(void) {
    chart_note_t note;
    int count = 0;

    while (chart_next_note(&note)) {
        if (note.lane >= NUM_LANES) {
            printf("WARNING: Invalid lane %u in chart\n", note.lane);
        }

        count++;
    }

    return count;
}

int main(void) {
    stdio_init_all();
    sleep_ms(1500);

    printf("\n===============================\n");
    printf(" RHYTHM GAME INTEGRATION TEST\n");
    printf("===============================\n");

    // ---------------------------------------------------------
    // 1. Initialize hardware modules
    // ---------------------------------------------------------

    printf("\n[1] Initializing TFT renderer...\n");
    render_init();

    printf("[2] Initializing UI...\n");
    ui_init();

    printf("[3] Initializing audio...\n");
    audio_init();

    printf("[4] Initializing tile input...\n");
    tile_input_init();

    // ---------------------------------------------------------
    // 2. Initialize SD card and scan for charts
    // ---------------------------------------------------------

    printf("[5] Initializing chart system...\n");

    if (!chart_init()) {
        show_error("SD INIT FAILED");
    }

    int song_count = chart_count();

    printf("Found %d chart(s)\n", song_count);

    if (song_count <= 0) {
        show_error("NO CHARTS FOUND");
    }

    // ---------------------------------------------------------
    // 3. Select a song using the existing keypad UI
    // ---------------------------------------------------------

select_song:
    printf("\n[6] Waiting for song selection...\n");

    int song = ui_menu_select_song(song_count);

    if (song < 0 || song >= song_count) {
        show_error("INVALID SONG");
    }

    uint8_t difficulty = ui_menu_select_difficulty();

    chart_info_t info;

    if (!chart_get_info(song, &info)) {
        show_error("CHART INFO FAILED");
    }

    printf("\nSelected chart: %s\n", info.title);
    printf("Difficulty selection: %u\n", difficulty);

    // ---------------------------------------------------------
    // 4. Test chart parsing
    // ---------------------------------------------------------

    printf("\n[7] Opening chart...\n");

    if (!chart_open(song)) {
        show_error("CHART OPEN FAILED");
    }

    if (!chart_get_info(song, &info)) {
        show_error("CHART INFO FAILED");
    }
    if (info.bpm == 0 || info.length_ms == 0) {
        show_error("CHART META FAILED");
    }

    printf("BPM: %u\n", info.bpm);
    printf("Length: %lu ms\n", (unsigned long)info.length_ms);

    int note_count = count_chart_notes();

    printf("Parsed %d chart notes\n", note_count);

    if (note_count <= 0) {
        show_error("CHART HAS NO NOTES");
    }

    // Reopen to reset the chart note stream.
    if (!chart_open(song)) {
        show_error("CHART RESET FAILED");
    }

    // ---------------------------------------------------------
    // 5. Load the corresponding WAV file
    // ---------------------------------------------------------

    const char *wav_path = chart_audio_path(song);

    if (wav_path == NULL) {
        show_error("NO AUDIO PATH");
    }

    printf("\n[8] Starting game with audio: %s\n", wav_path);

    // ---------------------------------------------------------
    // 6. Start gameplay and monitor all hardware
    // ---------------------------------------------------------

    game_init();
    game_start(song, difficulty);
    if (game_get_state()->phase != GAME_PLAYING) {
        show_error("GAME START FAILED");
    }

    printf("Game started; chart and audio loaded successfully.\n");

    uint32_t last_update = time_us_32();
    const game_state_t *test_state = game_get_state();

    while (test_state->phase == GAME_PLAYING) {
        if (ui_get_key() == '*') {
            game_pause();
            test_state = game_get_state();

            note_view_t paused_views[MAX_NOTE_VIEWS];
            int paused_count =
                game_get_note_views(paused_views, MAX_NOTE_VIEWS);
            render_frame(test_state, paused_views, paused_count,
                         tile_input_pressed_mask());
            render_pause_overlay(0);
            ui_update(test_state);

            bool countdown_active = false;
            uint32_t countdown_start_ms = 0;
            int last_countdown = 0;

            while (game_get_state()->phase == GAME_PAUSED) {
                tile_input_poll();
                char key = ui_get_key();
                uint32_t now =
                    to_ms_since_boot(get_absolute_time());

                if (key == 'D') {
                    game_stop();
                    render_reset();
                    goto select_song;
                }

                if (key == '*' && !countdown_active) {
                    countdown_active = true;
                    countdown_start_ms = now;
                    last_countdown = -1;
                }

                if (countdown_active) {
                    uint32_t elapsed = now - countdown_start_ms;
                    if (elapsed >= 3000) {
                        game_resume();
                        render_reset();
                        break;
                    }

                    int countdown = 3 - (int)(elapsed / 1000);
                    if (countdown != last_countdown) {
                        render_pause_overlay((uint8_t)countdown);
                        last_countdown = countdown;
                    }
                }

                sleep_ms(10);
            }

            last_update = time_us_32();
            continue;
        }

        // Keep the PWM audio buffer filled.
        audio_refill();
        tile_input_poll();
        game_update();

        test_state = game_get_state();
        note_view_t note_views[MAX_NOTE_VIEWS];
        int visible_notes = game_get_note_views(note_views, MAX_NOTE_VIEWS);
        render_frame(test_state, note_views, visible_notes,
                     tile_input_pressed_mask());

        uint32_t now = time_us_32();

        // Update UI and sample FSRs approximately 10 times/sec.
        if ((uint32_t)(now - last_update) >=
            TEST_UPDATE_INTERVAL_US) {

            last_update = now;

            uint32_t elapsed_ms = audio_time_ms();
            ui_update(test_state);

            // Read all four FSR ADC channels.
            uint16_t fsr_values[NUM_LANES];

            for (int lane = 0; lane < NUM_LANES; lane++) {
                fsr_values[lane] = read_fsr(lane);
            }

            printf(
                "Audio: %lu ms | FSR: %u %u %u %u\n",
                (unsigned long)elapsed_ms,
                fsr_values[0],
                fsr_values[1],
                fsr_values[2],
                fsr_values[3]
            );

        }
    }

    // ---------------------------------------------------------
    // 7. Finish and display results
    // ---------------------------------------------------------

    ui_update(test_state);

    printf("\n===============================\n");
    printf(" INTEGRATION TEST COMPLETE\n");
    printf("===============================\n");
    printf("Chart: %s\n", info.title);
    printf("Notes parsed: %d\n", note_count);
    printf("Playback time: %lu ms\n",
           (unsigned long)audio_time_ms());
    printf("FSR monitoring: completed\n");

    uint32_t results_start_ms = to_ms_since_boot(get_absolute_time());
    int last_countdown = -1;
    while (true) {
        uint32_t elapsed_ms =
            to_ms_since_boot(get_absolute_time()) - results_start_ms;
        if (elapsed_ms >= RESULTS_DISPLAY_MS)
            break;

        uint8_t seconds_remaining =
            (uint8_t)((RESULTS_DISPLAY_MS - elapsed_ms + 999u) / 1000u);
        if (seconds_remaining != last_countdown) {
            render_results(test_state, seconds_remaining);
            last_countdown = seconds_remaining;
        }

        ui_update(test_state);
        if (ui_get_key() == '*')
            break;
        sleep_ms(50);
    }

    game_stop();
    render_reset();
    goto select_song;
}
