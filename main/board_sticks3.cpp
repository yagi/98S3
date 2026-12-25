// M5StickS3: power chip (M5PM1), backlight, speaker codec (ES8311) and the two buttons.
//
// Pin numbers and register values follow M5GFX / M5Unified (MIT, M5Stack) for board_M5StickS3.
#include "board_pins.h"
#if BRD_STICKS3
#include <stdint.h>
#include "board_sticks3.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

extern "C" int  ets_printf(const char *fmt, ...);
extern "C" void usb_kbd_inject(uint8_t nkey, uint8_t down);   // usb_kbd.cpp
extern volatile int g_menu_req, g_menu_active;                 // usb_kbd.cpp

// ---- I2C: PM1 and ES8311 on the internal bus ----------------------------------------------------------------
static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_pm1, s_codec;

static bool wr(i2c_master_dev_handle_t d, uint8_t reg, uint8_t v) {
    const uint8_t b[2] = { reg, v };
    return d && i2c_master_transmit(d, b, 2, 50) == ESP_OK;
}
static bool rd(i2c_master_dev_handle_t d, uint8_t reg, uint8_t *v) {
    return d && i2c_master_transmit_receive(d, &reg, 1, v, 1, 50) == ESP_OK;
}
static void bits(uint8_t reg, uint8_t clear, uint8_t set) {
    uint8_t v;
    if (rd(s_pm1, reg, &v)) wr(s_pm1, reg, (uint8_t)((v & ~clear) | set));
}

static void button_pins(void) {
    gpio_config_t c = {};
    c.pin_bit_mask = (1ULL << BRD_BTN_A) | (1ULL << BRD_BTN_B);
    c.mode = GPIO_MODE_INPUT;
    c.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&c);
}

extern "C" void sticks3_power_init(void) {
    if (s_bus) return;
    button_pins();                       // here, as USB mode reads the front button without the button task
    i2c_master_bus_config_t bc = {};
    bc.i2c_port = BRD_I2C_PORT;
    bc.sda_io_num = (gpio_num_t)BRD_I2C_SDA;
    bc.scl_io_num = (gpio_num_t)BRD_I2C_SCL;
    bc.clk_source = I2C_CLK_SRC_DEFAULT;
    bc.glitch_ignore_cnt = 7;
    bc.flags.enable_internal_pullup = true;
    if (i2c_new_master_bus(&bc, &s_bus) != ESP_OK) { s_bus = nullptr; return; }
    i2c_device_config_t dc = {};
    dc.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dc.scl_speed_hz = 100000;
    dc.device_address = BRD_PM1_ADDR;
    i2c_master_bus_add_device(s_bus, &dc, &s_pm1);
    dc.device_address = BRD_ES8311_ADDR;
    i2c_master_bus_add_device(s_bus, &dc, &s_codec);

    // The PM1 may be asleep on its bus: the first transfer wakes it and goes unanswered.
    bool ok = false;
    for (int i = 0; i < 20 && !(ok = wr(s_pm1, 0x09, 0x00)); i++) vTaskDelay(pdMS_TO_TICKS(10));
    ets_printf("pm1: %s\n", ok ? "OK" : "no answer");
    // GPIO2: panel power on. GPIO3: speaker amplifier, off until the codec runs.
    // 16h function (2 bits a pin, 0 = GPIO), 10h direction (1 = out), 13h drive (0 = push-pull), 11h level.
    bits(0x16, 0xF0, 0x00);
    bits(0x10, 0x00, 0x0C);
    bits(0x13, 0x0C, 0x00);
    bits(0x11, 0x08, 0x04);
    vTaskDelay(pdMS_TO_TICKS(20));
}

extern "C" void sticks3_speaker_on(void) {
    static const uint8_t init[][2] = {
        { 0x00, 0x80 },   // power on
        { 0x01, 0xB5 },   // master clock from BCLK
        { 0x02, 0x18 },   // times 8
        { 0x0D, 0x01 },   // analog on
        { 0x12, 0x00 },   // DAC on
        { 0x13, 0x10 },   // output driver on
        { 0x32, 0xBF },   // 0 dB
        { 0x37, 0x08 },   // no equalizer
    };
    bool ok = true;
    for (const auto &r : init) ok &= wr(s_codec, r[0], r[1]);
    bits(0x11, 0x00, 0x08);
    ets_printf("es8311: %s\n", ok ? "OK" : "FAIL");
}

// ---- backlight -----------------------------------------------------------------------------------------------
static int s_bl = -1;
extern "C" int sticks3_backlight_get(void) { return s_bl < 0 ? 0 : s_bl; }
extern "C" void sticks3_backlight(int percent) {
    if (s_bl < 0) {
        ledc_timer_config_t t = {};
        t.speed_mode = LEDC_LOW_SPEED_MODE;
        t.duty_resolution = LEDC_TIMER_10_BIT;
        t.timer_num = LEDC_TIMER_3;
        t.freq_hz = 5000;
        t.clk_cfg = LEDC_AUTO_CLK;
        ledc_timer_config(&t);
        ledc_channel_config_t c = {};
        c.gpio_num = BRD_LCD_BL;
        c.speed_mode = LEDC_LOW_SPEED_MODE;
        c.channel = LEDC_CHANNEL_7;
        c.timer_sel = LEDC_TIMER_3;
        ledc_channel_config(&c);
    }
    s_bl = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_7, (uint32_t)s_bl * 1023 / 100);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_7);
}

// ---- buttons ---------------------------------------------------------------------------------------------------
//               running                        menu
// front short   RETURN                         RETURN (choose / next value)
// front long    open the menu                  up
// side short    SPACE                          down
// side long     whole screen <-> 1:1           ESC (back)
#define NK_ESC    0x00
#define NK_RETURN 0x1c
#define NK_SPACE  0x34
#define NK_UP     0x3a
#define NK_DOWN   0x3d
#define HOLD_MS   600
#define POLL_MS   10

static volatile int s_view_toggle;
extern "C" int sticks3_take_view_toggle(void) { return __atomic_exchange_n(&s_view_toggle, 0, __ATOMIC_ACQ_REL); }
extern "C" bool sticks3_button_a_down(void) { return gpio_get_level((gpio_num_t)BRD_BTN_A) == 0; }

static void tap(uint8_t nk) {
    usb_kbd_inject(nk, 1);
    vTaskDelay(pdMS_TO_TICKS(60));      // long enough for software that polls the key matrix
    usb_kbd_inject(nk, 0);
}

static void button_task(void *) {
    static const gpio_num_t pin[2] = { (gpio_num_t)BRD_BTN_A, (gpio_num_t)BRD_BTN_B };
    int held[2] = { 0, 0 };             // ms down; -1 = its long press has been acted on
    for (;;) {
        for (int i = 0; i < 2; i++) {
            const bool down = gpio_get_level(pin[i]) == 0;
            if (down) {
                if (held[i] < 0) continue;
                held[i] += POLL_MS;
                if (held[i] < HOLD_MS) continue;
                held[i] = -1;
                if (g_menu_active) tap(i ? NK_ESC : NK_UP);
                else if (i == 0) g_menu_req = 1;
                else s_view_toggle = 1;
            } else {
                if (held[i] >= 2 * POLL_MS) {
                    if (g_menu_active) tap(i ? NK_DOWN : NK_RETURN);
                    else tap(i ? NK_SPACE : NK_RETURN);
                }
                held[i] = 0;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
}

extern "C" void sticks3_buttons_init(void) {
    xTaskCreatePinnedToCore(button_task, "buttons", 2560, nullptr, 3, nullptr, 0);
}
#endif
