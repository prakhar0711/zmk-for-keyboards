/*
 * Custom Corne peripheral display
 * P keycap logo with glitch + ZMK built-in widgets
 */

#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#include <zmk/battery.h>
#include <zmk/display.h>
#include <zmk/display/widgets/layer_status.h>
#include <zmk/display/widgets/output_status.h>
#include <zmk/display/widgets/battery_status.h>
#include <zmk/display/widgets/peripheral_status.h>
#include <lvgl.h>

#if IS_ENABLED(CONFIG_SHIELD_CORNE_RIGHT)
/* ── P keycap extracted from PARIX logo (cols 4-27, 24px wide x 32px tall) ── */

static const uint8_t raw_p_keycap[4 * 24] = {
    /* Page 0 (rows 0-7) */
      0,  0,192,224,112, 48, 48, 48, 48, 48, 48, 48,
     48, 48, 48, 48, 48, 48, 48, 48,112,224,192,  0,
    /* Page 1 (rows 8-15) */
      0,  0,255,255,  0,  0,  0,  0,  0,254, 66, 66,
     66, 66,102, 60,  0,  0,  0,  0,  0,255,255,  0,
    /* Page 2 (rows 16-23) */
      0,  0,255,255,128,  0,  0,  0,  0,  7,  0,  0,
      0,  0,  0,  0,  0,  0,  0,  0,128,255,255,  0,
    /* Page 3 (rows 24-31) */
      0,  0,  7, 15, 31, 31, 31, 31, 31, 31, 31, 31,
     31, 31, 31, 31, 31, 31, 31, 31, 31, 15,  7,  0,
};

#define P_WIDTH  24
#define P_HEIGHT 32
#define P_STRIDE 3

/* ── Glitch engine ── */

#define GLITCH_INTERVAL_MIN_MS 2000
#define GLITCH_INTERVAL_RANGE_MS 6000
#define GLITCH_INITIAL_DELAY_MS 3000
#define GLITCH_FRAMES_MIN 2
#define GLITCH_FRAMES_RANGE 4
#define GLITCH_TIMER_MS 150

static uint16_t glitch_seed = 42;
static uint32_t glitch_next_ms;
static uint8_t glitch_frames_left = 0;

static uint16_t glitch_rand(void) {
    glitch_seed ^= glitch_seed << 7;
    glitch_seed ^= glitch_seed >> 9;
    glitch_seed ^= glitch_seed << 8;
    return glitch_seed;
}

static void apply_glitch(uint8_t *buf) {
    if (glitch_frames_left == 0) return;
    glitch_frames_left--;
    uint8_t fx = glitch_rand() % 4;

    if (fx == 0) {
        uint8_t page = glitch_rand() % 4;
        int8_t shift = (glitch_rand() % 7) - 3;
        if (shift > 0) {
            for (int c = P_WIDTH - 1; c >= shift; c--)
                buf[page * P_WIDTH + c] = buf[page * P_WIDTH + c - shift];
        } else if (shift < 0) {
            for (int c = 0; c < P_WIDTH + shift; c++)
                buf[page * P_WIDTH + c] = buf[page * P_WIDTH + c - shift];
        }
    } else if (fx == 1) {
        uint8_t page = glitch_rand() % 4;
        uint8_t col = glitch_rand() % (P_WIDTH - 4);
        uint8_t w = 3 + (glitch_rand() % 6);
        for (uint8_t c = col; c < col + w && c < P_WIDTH; c++)
            buf[page * P_WIDTH + c] = (uint8_t)glitch_rand();
    } else if (fx == 2) {
        uint8_t page = glitch_rand() % 4;
        uint8_t col = glitch_rand() % (P_WIDTH - 4);
        uint8_t w = 4 + (glitch_rand() % 10);
        for (uint8_t c = col; c < col + w && c < P_WIDTH; c++)
            buf[page * P_WIDTH + c] = ~buf[page * P_WIDTH + c];
    } else {
        uint8_t src = glitch_rand() % 4;
        uint8_t dst = (src + 1 + (glitch_rand() % 3)) % 4;
        uint8_t col = glitch_rand() % (P_WIDTH / 2);
        uint8_t w = P_WIDTH / 3 + (glitch_rand() % (P_WIDTH / 3));
        for (uint8_t c = col; c < col + w && c < P_WIDTH; c++)
            buf[dst * P_WIDTH + c] = buf[src * P_WIDTH + c];
    }
}

/* ── Logo image rendering ── */

static void convert_p_to_lvgl_i1(const uint8_t *qmk_buf, uint8_t *out) {
    out[0] = 0xFF; out[1] = 0xFF; out[2] = 0xFF; out[3] = 0xFF;
    out[4] = 0x00; out[5] = 0x00; out[6] = 0x00; out[7] = 0xFF;
    uint8_t *pixels = out + 8;
    memset(pixels, 0, P_STRIDE * P_HEIGHT);
    for (int page = 0; page < 4; page++) {
        for (int col = 0; col < P_WIDTH; col++) {
            uint8_t val = qmk_buf[page * P_WIDTH + col];
            for (int bit = 0; bit < 8; bit++) {
                if (val & (1 << bit)) {
                    int y = page * 8 + bit;
                    pixels[y * P_STRIDE + (col / 8)] |= (0x80 >> (col % 8));
                }
            }
        }
    }
}

static uint8_t img_buf[8 + P_STRIDE * P_HEIGHT];
static lv_image_dsc_t p_dsc = {
    .header = { .cf = LV_COLOR_FORMAT_I1, .w = P_WIDTH, .h = P_HEIGHT },
    .data_size = sizeof(img_buf),
    .data = img_buf,
};

static lv_obj_t *p_img;
static int64_t last_glitch_time;
static bool logo_dirty = true;

static void update_p(bool with_glitch) {
    uint8_t buf[4 * P_WIDTH];
    memcpy(buf, raw_p_keycap, sizeof(buf));
    if (with_glitch) apply_glitch(buf);
    convert_p_to_lvgl_i1(buf, img_buf);
    p_dsc.data = img_buf;
    p_dsc.header.cf = LV_COLOR_FORMAT_I1;
    lv_image_set_src(p_img, &p_dsc);
    lv_obj_invalidate(p_img);
}

static void glitch_timer_cb(lv_timer_t *timer) {
    int64_t now = k_uptime_get();
    if (glitch_frames_left == 0) {
        if ((now - last_glitch_time) > (int64_t)glitch_next_ms) {
            last_glitch_time = now;
            glitch_frames_left = GLITCH_FRAMES_MIN + (glitch_rand() % GLITCH_FRAMES_RANGE);
            glitch_next_ms = GLITCH_INTERVAL_MIN_MS + (glitch_rand() % GLITCH_INTERVAL_RANGE_MS);
        } else if (logo_dirty) {
            update_p(false);
            logo_dirty = false;
        }
        return;
    }
    update_p(true);
    logo_dirty = true;
}

#endif /* CONFIG_SHIELD_CORNE_RIGHT */

/* ── Screen layout (128x32) ──
 *
 * +----------+---------+---------+
 * | BT status|         | Battery |
 * +----------+  [P]    +---------+
 * |          |         |         |
 * +----------+---------+---------+
 */


#if IS_ENABLED(CONFIG_ZMK_WIDGET_BATTERY_STATUS)
static struct zmk_widget_battery_status battery_widget;
#endif

#if IS_ENABLED(CONFIG_ZMK_WIDGET_PERIPHERAL_STATUS)
static struct zmk_widget_peripheral_status peripheral_widget;
#endif

#if IS_ENABLED(CONFIG_ZMK_WIDGET_OUTPUT_STATUS)
static struct zmk_widget_output_status output_widget;
#endif

#if IS_ENABLED(CONFIG_ZMK_WIDGET_LAYER_STATUS)
static struct zmk_widget_layer_status layer_widget;
#endif

static lv_obj_t *battery_percentage_label;

static void update_battery_percentage(void) {
    char text[5];

    snprintf(text, sizeof(text), "%u%%",
             (unsigned int)zmk_battery_state_of_charge());

    lv_label_set_text(battery_percentage_label, text);
}

static void battery_percentage_timer_cb(lv_timer_t *timer) {
    (void)timer;
    update_battery_percentage();
}

lv_obj_t *zmk_display_status_screen(void) {
    lv_obj_t *screen = lv_obj_create(NULL);

#if IS_ENABLED(CONFIG_SHIELD_CORNE_RIGHT)
    /* PARIX P keycap logo — center */
    p_img = lv_image_create(screen);
    lv_obj_align(p_img, LV_ALIGN_CENTER, 0, 0);

    update_p(false);
    logo_dirty = false;
    last_glitch_time = k_uptime_get();
    glitch_next_ms = GLITCH_INITIAL_DELAY_MS;

    lv_timer_create(glitch_timer_cb, GLITCH_TIMER_MS, NULL);
#endif

#if IS_ENABLED(CONFIG_ZMK_WIDGET_PERIPHERAL_STATUS)
    /* Right half — split connection status */
    zmk_widget_peripheral_status_init(&peripheral_widget, screen);

    lv_obj_align(
        zmk_widget_peripheral_status_obj(&peripheral_widget),
        LV_ALIGN_TOP_LEFT, 0, 0
    );
#endif

#if IS_ENABLED(CONFIG_ZMK_WIDGET_OUTPUT_STATUS)
    /* Left half — USB/Bluetooth output status */
    zmk_widget_output_status_init(&output_widget, screen);

    lv_obj_align(
        zmk_widget_output_status_obj(&output_widget),
        LV_ALIGN_TOP_LEFT, 0, 0
    );
#endif

#if IS_ENABLED(CONFIG_ZMK_WIDGET_LAYER_STATUS)
    /* Left half — active layer */
    zmk_widget_layer_status_init(&layer_widget, screen);

    lv_obj_set_style_text_font(
        zmk_widget_layer_status_obj(&layer_widget),
        lv_theme_get_font_small(screen),
        LV_PART_MAIN
    );

    lv_obj_align(
        zmk_widget_layer_status_obj(&layer_widget),
        LV_ALIGN_BOTTOM_LEFT, 0, 0
    );
#endif

#if IS_ENABLED(CONFIG_ZMK_WIDGET_BATTERY_STATUS)
    /* Battery icon — top right */
    zmk_widget_battery_status_init(&battery_widget, screen);

    lv_obj_align(
        zmk_widget_battery_status_obj(&battery_widget),
        LV_ALIGN_TOP_RIGHT, 0, 0
    );
#endif

    /* Battery percentage — immediately before the battery icon */
    battery_percentage_label = lv_label_create(screen);

    lv_obj_set_style_text_font(
        battery_percentage_label,
        lv_theme_get_font_small(screen),
        LV_PART_MAIN
    );

    lv_obj_align(
        battery_percentage_label,
        LV_ALIGN_TOP_RIGHT, -22, 0
    );

    update_battery_percentage();

    /* Refresh battery percentage every 30 seconds */
    lv_timer_create(
        battery_percentage_timer_cb,
        30000,
        NULL
    );

    return screen;
}
