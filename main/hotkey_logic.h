/* Pure C hotkey arbitration shared by the Wi-Fi transport loop and host tests.
 *
 * Stadia controller chords are sampled from the gamepad input report.  A chord
 * gesture starts when Assistant goes down and ends when Assistant goes up.  We
 * latch every other button seen during that window so that tap-to-mute can
 * never win just because the third button was released a few milliseconds
 * before Assistant (the old code only looked at the instantaneous button
 * state while Assistant was held).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Stadia gamepad bit numbers (matching dispatch_input() in stadia_transport.c). */
#define HOTKEY_BTN_UP     (1u << 0)
#define HOTKEY_BTN_DOWN   (1u << 1)
#define HOTKEY_BTN_LEFT   (1u << 2)
#define HOTKEY_BTN_RIGHT  (1u << 3)
#define HOTKEY_BTN_OPT    (1u << 5)
#define HOTKEY_BTN_L1     (1u << 8)
#define HOTKEY_BTN_R1     (1u << 9)
#define HOTKEY_BTN_ASST   (1u << 10)
#define HOTKEY_BTN_CAP    (1u << 11)
#define HOTKEY_BTN_A      (1u << 12)
#define HOTKEY_BTN_B      (1u << 13)
#define HOTKEY_BTN_X      (1u << 14)
#define HOTKEY_BTN_Y      (1u << 15)

#define HOTKEY_BASE_MASK  (HOTKEY_BTN_ASST | HOTKEY_BTN_CAP)
#define HOTKEY_HOLD_MASK  (HOTKEY_BTN_A | HOTKEY_BTN_B | HOTKEY_BTN_X | HOTKEY_BTN_Y | \
                           HOTKEY_BTN_L1 | HOTKEY_BTN_R1 | HOTKEY_BTN_OPT)

/* Hold-combo identifiers are just the third button, which keeps matching exact. */
#define HOTKEY_COMBO_STADIA_HID HOTKEY_BTN_A
#define HOTKEY_COMBO_XINPUT     HOTKEY_BTN_X
#define HOTKEY_COMBO_DS4        HOTKEY_BTN_L1
#define HOTKEY_COMBO_SWITCH_PRO HOTKEY_BTN_R1
#define HOTKEY_COMBO_PS3        HOTKEY_BTN_OPT
#define HOTKEY_COMBO_OTA        HOTKEY_BTN_B
#define HOTKEY_COMBO_BOOTLOADER HOTKEY_BTN_Y

#define HOTKEY_TAP_MAX_US   600000  /* 600 ms */
#define HOTKEY_HOLD_US      2000000 /* 2 s */

typedef struct {
    uint32_t prev_buttons;
    int64_t  asst_down_us;
    bool     gesture_active;
    bool     capture_seen;
    uint32_t chord_latch;
} hotkey_gesture_t;

typedef enum {
    HOTKEY_GESTURE_NONE = 0,
    HOTKEY_GESTURE_ASSISTANT_TAP,        /* Assistant only (XInput/DS4 mute) */
    HOTKEY_GESTURE_ASSISTANT_CAP_TAP,    /* Assistant + Capture (any mode mute) */
    HOTKEY_GESTURE_CHORD,                /* Another button joined the gesture */
} hotkey_gesture_event_t;

static inline void hotkey_gesture_clear(hotkey_gesture_t *g) {
    if (!g) return;
    g->prev_buttons   = 0;
    g->asst_down_us   = 0;
    g->gesture_active = false;
    g->capture_seen   = false;
    g->chord_latch    = 0;
}

/* Feed one sampled button word into the gesture state machine. */
static inline hotkey_gesture_event_t hotkey_gesture_update(hotkey_gesture_t *g,
                                                            uint32_t cur,
                                                            int64_t now_us) {
    hotkey_gesture_event_t event = HOTKEY_GESTURE_NONE;
    if (!g) return event;

    const bool asst      = (cur & HOTKEY_BTN_ASST) != 0;
    const bool prev_asst = (g->prev_buttons & HOTKEY_BTN_ASST) != 0;
    const uint32_t rising = cur & ~g->prev_buttons;

    if (asst) {
        if (!g->gesture_active || !prev_asst) {
            g->gesture_active = true;
            g->asst_down_us   = now_us;
            g->capture_seen   = false;
            g->chord_latch    = 0;
        }
        if ((cur & HOTKEY_BTN_CAP) != 0 || (rising & HOTKEY_BTN_CAP) != 0) {
            g->capture_seen = true;
        }
        /* Latch the full chord, including a button that was already held when
         * Assistant went down and one that was tapped and released mid-gesture. */
        g->chord_latch |= (cur | rising) & ~HOTKEY_BASE_MASK;
    } else if (prev_asst && g->gesture_active) {
        const int64_t held_us = now_us - g->asst_down_us;
        const bool short_tap = held_us >= 0 && held_us <= HOTKEY_TAP_MAX_US;

        if (g->chord_latch != 0) {
            event = HOTKEY_GESTURE_CHORD;
        } else if (short_tap) {
            event = g->capture_seen ? HOTKEY_GESTURE_ASSISTANT_CAP_TAP
                                    : HOTKEY_GESTURE_ASSISTANT_TAP;
        }

        g->gesture_active = false;
        g->asst_down_us   = 0;
        g->capture_seen   = false;
        g->chord_latch    = 0;
    } else if (!asst) {
        /* Defensive reset for a state left over from a link drop. */
        g->gesture_active = false;
        g->asst_down_us   = 0;
        g->capture_seen   = false;
        g->chord_latch    = 0;
    }

    g->prev_buttons = cur;
    return event;
}

/* Return the hold-combo ID only when Assistant + Capture are both currently
 * down and exactly one supported hold button is also down. */
static inline uint32_t hotkey_match_hold(uint32_t cur) {
    if ((cur & HOTKEY_BASE_MASK) != HOTKEY_BASE_MASK) return 0;
    switch (cur & HOTKEY_HOLD_MASK) {
        case HOTKEY_COMBO_STADIA_HID: return HOTKEY_COMBO_STADIA_HID;
        case HOTKEY_COMBO_XINPUT:     return HOTKEY_COMBO_XINPUT;
        case HOTKEY_COMBO_DS4:        return HOTKEY_COMBO_DS4;
        case HOTKEY_COMBO_SWITCH_PRO: return HOTKEY_COMBO_SWITCH_PRO;
        case HOTKEY_COMBO_PS3:        return HOTKEY_COMBO_PS3;
        case HOTKEY_COMBO_OTA:        return HOTKEY_COMBO_OTA;
        case HOTKEY_COMBO_BOOTLOADER: return HOTKEY_COMBO_BOOTLOADER;
        default:                      return 0;
    }
}
