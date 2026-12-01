/* Host tests for controller hotkey chord arbitration.
 * Compile/run with: tools/test_hotkeys.sh
 */
#include <stdio.h>

#include "hotkey_logic.h"

#define CHECK(cond, msg) do { \
    if (!(cond)) { printf("FAIL: %s\n", msg); return 1; } \
    printf("OK:   %s\n", msg); \
} while (0)

int main(void) {
    const uint32_t A  = HOTKEY_BTN_ASST;
    const uint32_t C  = HOTKEY_BTN_CAP;
    const uint32_t X  = HOTKEY_BTN_X;
    const uint32_t UP = HOTKEY_BTN_UP;

    { /* Assistant-only tap. */
        hotkey_gesture_t g;
        hotkey_gesture_clear(&g);
        CHECK(hotkey_gesture_update(&g, 0, 0) == HOTKEY_GESTURE_NONE,
              "idle sample produces no event");
        CHECK(hotkey_gesture_update(&g, A, 1000) == HOTKEY_GESTURE_NONE,
              "Assistant down produces no event");
        CHECK(hotkey_gesture_update(&g, 0, 1200) == HOTKEY_GESTURE_ASSISTANT_TAP,
              "Assistant tap is reported");
    }

    { /* Assistant + Capture tap in any USB mode. */
        hotkey_gesture_t g;
        hotkey_gesture_clear(&g);
        hotkey_gesture_update(&g, A, 0);
        hotkey_gesture_update(&g, A | C, 50);
        CHECK(hotkey_gesture_update(&g, 0, 120) == HOTKEY_GESTURE_ASSISTANT_CAP_TAP,
              "Assistant + Capture tap is reported");
    }

    { /* Capture pressed before Assistant still counts as the two-button tap. */
        hotkey_gesture_t g;
        hotkey_gesture_clear(&g);
        hotkey_gesture_update(&g, C, 0);
        hotkey_gesture_update(&g, A | C, 50);
        CHECK(hotkey_gesture_update(&g, 0, 120) == HOTKEY_GESTURE_ASSISTANT_CAP_TAP,
              "Capture latches when pressed before Assistant");
    }

    { /* The reported bug: third button released before Assistant. */
        hotkey_gesture_t g;
        hotkey_gesture_clear(&g);
        hotkey_gesture_update(&g, X, 0);
        hotkey_gesture_update(&g, A | C | X, 100);
        hotkey_gesture_update(&g, A | C, 200);
        CHECK(hotkey_gesture_update(&g, 0, 300) == HOTKEY_GESTURE_CHORD,
              "chord stays latched when X is released first");
    }

    { /* Third button tapped and released entirely between samples. */
        hotkey_gesture_t g;
        hotkey_gesture_clear(&g);
        hotkey_gesture_update(&g, A | C, 0);
        hotkey_gesture_update(&g, A | C | UP, 50);
        hotkey_gesture_update(&g, A | C, 100);
        CHECK(hotkey_gesture_update(&g, 0, 150) == HOTKEY_GESTURE_CHORD,
              "brief third-button tap suppresses mic mute");
    }

    { /* Long Assistant hold is not a mute tap. */
        hotkey_gesture_t g;
        hotkey_gesture_clear(&g);
        hotkey_gesture_update(&g, A, 0);
        CHECK(hotkey_gesture_update(&g, 0, HOTKEY_TAP_MAX_US + 1) == HOTKEY_GESTURE_NONE,
              "long Assistant hold does not toggle mute");
    }

    { /* Clear on link drop must not synthesize a release event. */
        hotkey_gesture_t g;
        hotkey_gesture_clear(&g);
        hotkey_gesture_update(&g, A, 0);
        hotkey_gesture_clear(&g);
        CHECK(hotkey_gesture_update(&g, 0, 100) == HOTKEY_GESTURE_NONE,
              "link reset drops a pending gesture");
    }

    { /* Hold-combo matching is exact. */
        CHECK(hotkey_match_hold(A | C | X) == HOTKEY_COMBO_XINPUT,
              "Assistant + Capture + X matches XInput hold combo");
        CHECK(hotkey_match_hold(A | C | X | HOTKEY_BTN_A) == 0,
              "two hold buttons do not match any combo");
        CHECK(hotkey_match_hold(A | X) == 0,
              "Assistant + X without Capture does not match");
    }

    printf("\nAll hotkey arbitration checks passed.\n");
    return 0;
}
