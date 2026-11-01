#ifndef SP_HOME_H
#define SP_HOME_H

#include <stdbool.h>

#include "lvgl.h"

// Idle screen: logo, IP and a button to the device pager. Loads itself.
void home_init(lv_obj_t *pager);
void home_show(void);
bool home_active(void);

#endif /* SP_HOME_H */
