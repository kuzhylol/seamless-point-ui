#ifndef SP_UI_H
#define SP_UI_H

#include "lvgl.h"

void ui_create(lv_obj_t *scr);
void ui_destroy(void);
// Long hold anywhere: Bluetooth from the idle screen, idle from the device screens,
// back from Bluetooth. LVGL's long press and the controller's gesture both call it.
void ui_long_hold(void);

#endif /* SP_UI_H */
