#ifndef SP_TEST_STUBS_H
#define SP_TEST_STUBS_H

#include <stdbool.h>

// Knobs of the platform stubs in stubs.c
extern int stub_switches;    // airplay_set() calls
extern bool stub_cover_on;   // meta_cover() returns a cover
extern unsigned stub_cover_serial;
extern bool stub_gesture;    // gesture_long_press() returns it once
extern bool stub_bt_working; // the Bluetooth screens show and a scan runs
extern int stub_selects;     // meta_select() calls
extern char stub_selected[32]; // device of the last meta_select()

extern int stub_ndevs;       // devices airplay_devices() returns, at most 2
extern bool stub_bt_v1;      // the Bluetooth device runs classic AirPlay
extern bool stub_follow;     // airplay_set() changes what airplay_get() returns
extern bool stub_bt_only;    // the only device is the Bluetooth one
extern int stub_vol;         // volume_get() result, -1 without hardware volume
#endif /* SP_TEST_STUBS_H */
