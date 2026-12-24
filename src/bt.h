#ifndef SP_BT_H
#define SP_BT_H

#include <stdbool.h>

#define BT_DEV_MAX 16

struct bt_dev {
    char mac[18];
    char name[64];
    int rssi;
    bool connected;
    bool ready;
    bool paired;
    int battery;
};

enum bt_pair {
    BT_PAIR_NONE,
    BT_PAIR_RUNNING,
    BT_PAIR_OK,
    BT_PAIR_FAIL,
};

// Paired devices from the last bt-device-ctl run
int bt_paired(struct bt_dev *out, int max);

// Unpaired audio devices from the running or last scan, strongest first
int bt_found(struct bt_dev *out, int max);

// Pairing progress of mac, step is 1..3 (pair, trust, connect)
enum bt_pair bt_pair_state(const char *mac, int *step);

// Run bt-device-ctl CMD [ARG] in the background, queued while another command runs
void bt_run(const char *cmd, const char *arg);

// True while a command runs or waits, starts the queued command when idle. A pairing waits for
// the scan to exit.
bool bt_busy(void);

// Discover for seconds beside the commands, nothing when one runs already
void bt_scan(const char *seconds);
void bt_scan_stop(void);
bool bt_scanning(void);

bool bt_keep_awake(const char *dev);

#endif /* SP_BT_H */
