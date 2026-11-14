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

#endif /* SP_TEST_STUBS_H */
