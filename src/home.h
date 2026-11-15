#ifndef SP_HOME_H
#define SP_HOME_H

#include <stdbool.h>

#include "lvgl.h"

// Idle screen: logo, IP and a button to the device pager. Loads itself.
void home_init(lv_obj_t *pager);
void home_show(void);
// From the pager: slide in following a swipe, LV_DIR_RIGHT or LV_DIR_LEFT
void home_back(lv_dir_t swipe);
bool home_active(void);
// A cover exists: something plays or just stopped
bool home_has_cover(void);
// Show or close the now playing overlay. It sits above every screen, put the active
// device's screen under it first. It hides by itself when the cover goes away.
void home_cover_show(bool on);
// Same as home_cover_show(true), also before the cover arrives: the device picked with
// meta_pick() shows with an empty art area while its session is open, the art fills in
void home_cover_open(void);
bool home_cover_visible(void);

#endif /* SP_HOME_H */
