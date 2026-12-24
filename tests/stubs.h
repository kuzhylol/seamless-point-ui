#ifndef SP_TEST_STUBS_H
#define SP_TEST_STUBS_H

#include <stdbool.h>

// Knobs of the platform stubs in stubs.c
extern int stub_switches;    // airplay_set() calls
extern bool stub_cover_on;   // meta_cover() returns a cover
extern bool stub_session;    // a sender's session is open: meta_pick() and meta_now() answer without a cover
extern unsigned stub_cover_serial;
extern bool stub_gesture;    // gesture_long_press() returns it once
extern bool stub_bt_working; // the Bluetooth screens show and a scan runs
extern int stub_selects;     // meta_select() calls
extern char stub_selected[32]; // device of the last meta_select()

extern int stub_ndevs;       // devices airplay_devices() returns, at most 2
extern bool stub_bt_v1;      // the Bluetooth device runs classic AirPlay
extern bool stub_follow;     // airplay_set() changes what airplay_get() returns
extern bool stub_bt_only;    // the only device is the Bluetooth one
extern int stub_bt_rows;     // paired speakers bt_paired() returns, with the real bt_ui.c
extern bool stub_bt_ready;   // first paired speaker has a complete audio path
extern int stub_bt_found;    // unpaired speakers bt_found() returns
extern int stub_bt_battery;  // battery of the connected speaker bt1, -1 unknown
extern int stub_bt_lists;    // bt-device-ctl list runs
extern bool stub_bt_awake;   // bt1 kept awake, set by bt_run("awake"/"sleep", "bt1")
extern bool stub_bt_scanning; // between bt_scan() and bt_scan_stop()
extern bool stub_remote;     // the cover's source has DACP remote control
extern bool stub_timed;      // meta_now() tells position and length
extern double stub_pos;      // meta_position() result
extern int stub_remotes;     // meta_remote() calls
extern char stub_remote_cmd[16]; // command of the last meta_remote() or meta_remote_device()
extern int stub_dev_remotes;      // meta_remote_device() calls
extern char stub_remote_dev[32];  // device of the last meta_remote_device()
extern unsigned stub_meta_activity; // meta_activity() result
extern char stub_host[64];          // meta_host_label() result
extern unsigned stub_pin_asked;     // meta_pin_asked() result
extern char stub_pin_asked_dev[32]; // and the device it names
extern char stub_pins[2][8];        // AirPlay codes of usb and bt1, "" for none
extern int stub_pin_news;           // pin_new() calls
extern int stub_vol_set;          // percent of the last volume_set(), -1 before
extern bool stub_net_link;        // net_link() of every interface
extern char stub_net_ip[16];      // net_ipv4(), empty for none
extern char stub_vol_dev[32];     // device of the last volume_set()
extern int stub_clients;     // clients of the USB device
extern char stub_sender[64]; // meta_sender() result
extern char stub_last_dev[32]; // meta_last_device() result
extern int stub_vol;         // volume_get() result, -1 without hardware volume
#endif /* SP_TEST_STUBS_H */
