#ifndef SP_HOME_H
#define SP_HOME_H

#include <stdbool.h>

#include "lvgl.h"

// Idle screen: logo, IP and a button to the device pager. Loads itself.
void home_init(lv_obj_t *pager);
void home_show(void);
// From the pager: slide back in from the left
void home_back(void);
bool home_active(void);

#endif /* SP_HOME_H */
