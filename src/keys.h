#ifndef SP_KEYS_H
#define SP_KEYS_H
#include <stdbool.h>
// Media and volume keys of the audio devices: the USB headset's HID controls
// (/dev/input/usbsound_control_*, udev) and the Bluetooth speakers' buttons, which BlueZ
// hands to a uinput device named "<speaker name> (AVRCP)".
// name is the speaker's name for Bluetooth, NULL for the USB headset. value is 1 for a
// press, 2 for an autorepeat.
typedef void (*keys_cb)(const char *name, bool bt, int code, int value);
// Read every key that came since the last call, call often. Devices are picked up and
// dropped as they come and go.
void keys_poll(keys_cb cb);
#endif /* SP_KEYS_H */
