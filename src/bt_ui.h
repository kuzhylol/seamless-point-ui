#ifndef SP_BT_UI_H
#define SP_BT_UI_H

#include <stdbool.h>

#include "lvgl.h"

// Bluetooth screens: paired list, scan, pairing, details. home is the pager screen.
void bt_ui_init(lv_obj_t *home);
void bt_ui_open(void);
void bt_ui_close(void);
bool bt_ui_active(void);

// True while "Hold to forget" is pressed, a long press must not close the screens then
bool bt_ui_holding(void);
// True while a scan, pairing or connect runs, the idle timeout waits for it
bool bt_ui_working(void);

#endif /* SP_BT_UI_H */
