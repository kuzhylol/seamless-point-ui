#ifndef SP_PIN_H
#define SP_PIN_H
#include <stdbool.h>
#include <stddef.h>
// AirPlay code per device: the password of airplay-password-ctl, which a sender types to play
// on that device. Read from /etc/seamless-point/airplay-password.conf (SP_PIN_CONF overrides),
// changed through airplay-password-ctl (SP_PIN_CTL overrides).
#define PIN_LEN 4
// The device's code (or a password set otherwise) into out, false when it has none
bool pin_get(const char *dev, char *out, size_t size);
// A new random code of PIN_LEN digits for the device, into out at once (PIN_LEN + 1 bytes) and
// stored in the background. The code goes to airplay-password-ctl on its stdin. 0 when started.
int pin_new(const char *dev, char *out);
// No code for the device, in the background. 0 when started.
int pin_clear(const char *dev);
// A change still runs (also reaps the finished one)
bool pin_busy(void);
#endif /* SP_PIN_H */
