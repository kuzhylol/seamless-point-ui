#include "bt.h"
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

static int failures;

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #x); failures++; } } while (0)

static void write_file(const char *dir, const char *name, const char *text)
{
    char path[512];
    FILE *f;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    f = fopen(path, "w");
    CHECK(f != NULL);
    if (!f)
        return;
    CHECK(fputs(text, f) >= 0);
    CHECK(fclose(f) == 0);
}

static void test_device_files(const char *dir)
{
    struct bt_dev dev[4];
    int n;
    write_file(dir, "bt-paired",
               "F8:5C:7D:E6:C3:AA\t1\tJBL Flip Essential 2\t83\t0\n"
               "bad\t1\tignored\t10\t1\n"
               "11:22:33:44:55:66\t0\tOther speaker\t-1\t0\n"
               "22:33:44:55:66:77\t1\tReady speaker\t50\t1\n"
               "33:44:55:66:77:88\t1\tLegacy speaker\t40\n"
               "missing fields\n");
    memset(dev, 0xa5, sizeof(dev));
    n = bt_paired(dev, 4);
    CHECK(n == 4);
    CHECK(!strcmp(dev[0].mac, "F8:5C:7D:E6:C3:AA"));
    CHECK(!strcmp(dev[0].name, "JBL Flip Essential 2"));
    CHECK(dev[0].connected && !dev[0].ready && dev[0].paired && dev[0].battery == 83);
    CHECK(!dev[1].connected && !dev[1].ready && dev[1].paired && dev[1].battery == -1);
    CHECK(dev[2].connected && dev[2].ready && dev[2].paired && dev[2].battery == 50);
    CHECK(dev[3].connected && dev[3].ready && dev[3].paired && dev[3].battery == 40);
    write_file(dir, "bt-found",
               "AA:BB:CC:DD:EE:FF\t-42\tNearby speaker\n"
               "00:11:22:33:44:55\t-80\tQuiet speaker\n");
    memset(dev, 0, sizeof(dev));
    n = bt_found(dev, 1);
    CHECK(n == 1);
    CHECK(!strcmp(dev[0].name, "Nearby speaker"));
    CHECK(dev[0].rssi == -42 && !dev[0].paired && !dev[0].connected && !dev[0].ready);
}

static void test_pair_state(const char *dir)
{
    int step = -1;
    write_file(dir, "bt-state", "pair f8:5c:7d:e6:c3:aa 2\n");
    CHECK(bt_pair_state("F8:5C:7D:E6:C3:AA", &step) == BT_PAIR_RUNNING);
    CHECK(step == 2);
    write_file(dir, "bt-state", "ok F8:5C:7D:E6:C3:AA\n");
    CHECK(bt_pair_state("F8:5C:7D:E6:C3:AA", &step) == BT_PAIR_OK);
    CHECK(step == 0);
    write_file(dir, "bt-state", "fail F8:5C:7D:E6:C3:AA 3\n");
    CHECK(bt_pair_state("F8:5C:7D:E6:C3:AA", &step) == BT_PAIR_FAIL);
    CHECK(step == 3);
    CHECK(bt_pair_state("00:00:00:00:00:00", &step) == BT_PAIR_NONE);
}

static void test_keep_awake(const char *dir)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/keep-awake.conf", dir);
    CHECK(setenv("BT_KEEP_AWAKE_CONF", path, 1) == 0);
    write_file(dir, "keep-awake.conf", "001122334455\nf85c7de6c3aa\n");
    CHECK(bt_keep_awake("f85c7de6c3aa"));
    CHECK(!bt_keep_awake("ffffffffffff"));
}

static void test_pair_clears_stale_state(const char *dir)
{
    char path[512];
    int i;
    write_file(dir, "bt-state", "fail F8:5C:7D:E6:C3:AA 1\n");
    bt_run("pair", "F8:5C:7D:E6:C3:AA");
    snprintf(path, sizeof(path), "%s/bt-state", dir);
    CHECK(access(path, F_OK) == -1 && errno == ENOENT);
    for (i = 0; i < 100 && bt_busy(); i++)
        usleep(10000);
    CHECK(i < 100);
}

int main(void)
{
    char dir[] = "/tmp/sp-bt-test-XXXXXX";
    char ctl[512];
    FILE *f;
    CHECK(mkdtemp(dir) != NULL);
    CHECK(setenv("BT_DEVICE_DIR", dir, 1) == 0);
    snprintf(ctl, sizeof(ctl), "%s/fake-bt-device-ctl", dir);
    f = fopen(ctl, "w");
    CHECK(f != NULL);
    if (f) {
        fputs("#!/bin/sh\nexit 0\n", f);
        fclose(f);
        chmod(ctl, 0700);
    }
    CHECK(setenv("BT_DEVICE_CTL", ctl, 1) == 0);
    test_device_files(dir);
    test_pair_state(dir);
    test_keep_awake(dir);
    test_pair_clears_stale_state(dir);
    printf("bt unit tests: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}
