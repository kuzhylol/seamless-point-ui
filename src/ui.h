#ifndef SP_UI_H
#define SP_UI_H

#include "lvgl.h"

void ui_create(lv_obj_t *scr);
void ui_destroy(void);
// Long hold anywhere: Bluetooth from the idle screen, idle from the device screens,
// back from Bluetooth. LVGL's long press and the controller's gesture both call it.
void ui_long_hold(void);
// A media or volume key of a USB headset (name NULL) or of the Bluetooth speaker of that
// name (keys.h): play, pause, next and previous go to the device's sender, volume keys step
// its volume. Counts as activity, as the volume changes and commands of the senders do.
void ui_media_key(const char *name, bool bt, int code, int value);
// The hearing warning shows: a device was to go above 80% without a confirmation in the last
// 20 hours. It stays at 80% until Raise is tapped.
bool ui_loud_asking(void);

#endif /* SP_UI_H */
