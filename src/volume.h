#ifndef SP_VOLUME_H
#define SP_VOLUME_H

#include "airplay.h"

// Hardware volume of a device in percent, -1 if it has no usable mixer
int volume_get(const struct airplay_dev *d);

// Set the hardware volume in percent, returns 0 on success
int volume_set(const struct airplay_dev *d, int pct);

// Close all mixers, they reopen on the next call
void volume_close_all(void);

#endif /* SP_VOLUME_H */
