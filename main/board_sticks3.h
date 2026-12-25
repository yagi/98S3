// M5StickS3 hardware outside the emulator's common paths (board_sticks3.cpp).
#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
void sticks3_power_init(void);          // PM1: panel power on, speaker amplifier off. Before lcd_init().
void sticks3_backlight(int percent);    // 0-100
int  sticks3_backlight_get(void);
void sticks3_speaker_on(void);          // ES8311 and the amplifier. After the I2S clocks run.
void sticks3_buttons_init(void);        // front (G11) and side (G12) buttons as keys. After hid_map_init().
bool sticks3_button_a_down(void);       // the raw front button, for USB mode
int  sticks3_take_view_toggle(void);    // nonzero once after the side button was held
#ifdef __cplusplus
}
#endif
