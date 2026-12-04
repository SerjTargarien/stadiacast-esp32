/* Phase 3-5: Display Link (UDP 50000+slot*4) + Game Session Rumble (UDP 50002+slot*4). */
#ifndef STADIA_TRANSPORT_H
#define STADIA_TRANSPORT_H

#include <stdbool.h>
#include <stdint.h>

#define STADIA_LOCAL_UDP_PORT      50000
#define STADIA_GAME_LOCAL_UDP_PORT 50002

#define STADIA_SLOT_DISP_PORT(slot) (uint16_t)(STADIA_LOCAL_UDP_PORT + (slot) * 4)
#define STADIA_SLOT_GAME_PORT(slot) (uint16_t)(STADIA_GAME_LOCAL_UDP_PORT + (slot) * 4)

void stadia_transport_init(void);
void stadia_transport_set_remote(const char *ice_ufrag, const char *ice_pwd,
                                 const char *cand_ip, uint16_t cand_port);
void stadia_transport_set_remote_slot(int slot, const char *ice_ufrag, const char *ice_pwd,
                                      const char *cand_ip, uint16_t cand_port);
void stadia_transport_set_rumble(uint16_t left_strong, uint16_t right_weak);
void stadia_transport_set_rumble_slot(int slot, uint16_t left_strong, uint16_t right_weak);

bool stadia_transport_is_ready(void);
bool stadia_transport_is_slot_ready(int slot);
bool stadia_transport_is_slot_game_ready(int slot);
int  stadia_transport_get_battery_pct(void);
int  stadia_transport_get_slot_battery_pct(int slot);

/* TEST BUILD ONLY: raw controller fields, to find a charging indicator. */
typedef struct {
    int n11, n11_count;           /* notification #11 (enum 1..3), last value and count */
    float m9, m19;                /* notifications #9 and #19 (floats), last values */
    int m9_count, m19_count;
    int other_tag, other_count;   /* any other unhandled notification variant */
    int state_count;              /* controller state replies seen */
    int f11, f2, f3, f5, f8;      /* state reply fields, -1 = absent */
} stadia_dbg_t;
void stadia_transport_get_slot_dbg(int slot, stadia_dbg_t *out);
uint32_t stadia_transport_get_slot_peer_ip(int slot);
bool stadia_transport_is_headset_plugged(void);
int  stadia_transport_get_connected_count(void);

#endif /* STADIA_TRANSPORT_H */
