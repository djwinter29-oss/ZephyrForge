"""Fault-inject the production storage media cleanup state machine."""

from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
STUBS = r"""
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>

static int fail_unmount;
static int fail_deinit;
static int fail_mount;
static int fail_fmount;
static unsigned int fmount_cleanup_calls;
static unsigned int deinit_calls;

typedef struct {
    int fs_type;
} FATFS;
typedef enum { FR_OK = 0, FR_DISK_ERR = 1 } FRESULT;

struct fs_mount_t {
    int type;
    FATFS *fs_data;
    const char *mnt_point;
    int flags;
};

#define FS_FATFS 1
#define FS_MOUNT_FLAG_NO_FORMAT 2
#define DISK_IOCTL_CTRL_DEINIT 1
#define DISK_IOCTL_GET_SECTOR_COUNT 2
#define DISK_IOCTL_GET_SECTOR_SIZE 3
#define DISK_IOCTL_GET_SD_CID 4
#define IS_ENABLED(config) config

static int fs_mount(struct fs_mount_t *mount)
{
    if (fail_mount) {
        return -EIO;
    }
    mount->fs_data->fs_type = 3;
    return 0;
}

static int fs_unmount(struct fs_mount_t *mount)
{
    (void)mount;
    return fail_unmount ? -EIO : 0;
}

static FRESULT f_mount(void *fs, const char *path, int mount_flag)
{
    (void)path;
    (void)mount_flag;
    if (fs == NULL) {
        ++fmount_cleanup_calls;
    }
    return fail_fmount ? FR_DISK_ERR : FR_OK;
}

static int disk_access_init(const char *name)
{
    (void)name;
    return 0;
}

static int disk_access_ioctl(const char *name, uint8_t command, void *buffer)
{
    (void)name;
    switch (command) {
    case DISK_IOCTL_CTRL_DEINIT:
        ++deinit_calls;
        return fail_deinit ? -EIO : 0;
    case DISK_IOCTL_GET_SECTOR_COUNT:
        *(uint32_t *)buffer = 4096;
        return 0;
    case DISK_IOCTL_GET_SECTOR_SIZE:
        *(uint32_t *)buffer = 512;
        return 0;
    case DISK_IOCTL_GET_SD_CID:
        memset(buffer, 0x1b, 16);
        return 0;
    default:
        return -ENOTSUP;
    }
}

static int k_uptime_get(void)
{
    return 1000;
}
"""
CHECKS = r"""
#include <assert.h>

int main(void)
{
    zf_storage_t storage = {0};

    assert(zf_storage_media_open(false, &storage) == 0);
    fail_unmount = 1;
    assert(zf_storage_media_close() == -EIO);
    assert(zf_storage_media_cleanup_pending());
    fail_unmount = 0;
    assert(zf_storage_media_close() == 0);
    assert(!zf_storage_media_cleanup_pending());

    assert(zf_storage_media_open(true, &storage) == 0);
    fail_deinit = 1;
    assert(zf_storage_media_close() == -EIO);
    assert(zf_storage_media_cleanup_pending());
    fail_deinit = 0;
    assert(zf_storage_media_close() == 0);
    assert(!zf_storage_media_cleanup_pending());

    fail_mount = 1;
    fail_fmount = 1;
    assert(zf_storage_media_open(false, &storage) == -EIO);
    assert(storage.initialized);
    assert(storage.cleanup_required);
    assert(zf_storage_media_cleanup_pending());
    fail_mount = 0;
    unsigned int deinit_before_retry = deinit_calls;
    assert(zf_storage_media_close() == -EIO);
    assert(zf_storage_media_cleanup_pending());
    assert(deinit_calls == deinit_before_retry);
    assert(fmount_cleanup_calls == 2);
    fail_fmount = 0;
    assert(zf_storage_media_close() == 0);
    assert(!zf_storage_media_cleanup_pending());
    assert(fmount_cleanup_calls == 3);
    return 0;
}
"""


class StorageMediaCleanupTests(unittest.TestCase):
    def test_cleanup_failures_remain_pending_until_recovery_succeeds(self):
        with tempfile.TemporaryDirectory(prefix="zephyrforge-storage-media-") as directory:
            temp = Path(directory)
            headers = {
                "devicetree.h": "#define DT_ALIAS(name) 0\n#define DT_NODELABEL(name) 0\n"
                                "#define DT_PROP(node, prop) 25000000\n",
                "fs/fs.h": "",
                "kernel.h": "",
                "logging/log.h": "#define LOG_LEVEL_INF 0\n#define LOG_MODULE_DECLARE(...)\n"
                                 "#define LOG_ERR(...)\n#define LOG_INF(...)\n",
                "storage/disk_access.h": "",
                "sys/util.h": "#define IS_ENABLED(config) config\n",
            }
            for name, text in headers.items():
                header = temp / "zephyr" / name
                header.parent.mkdir(parents=True, exist_ok=True)
                header.write_text(text)
            ff = temp / "ff.h"
            ff.write_text("")
            source = temp / "test_storage_media.c"
            source.write_text(STUBS + '\n#include "storage/storage_media.c"\n' + CHECKS)
            executable = temp / "test_storage_media"
            subprocess.run([
                "gcc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                "-DCONFIG_SPI_SDHC=1", "-DCONFIG_ZF_USB_MSC=1",
                "-I", str(temp), "-I", str(ROOT / "firmware/src"),
                str(source), "-o", str(executable),
            ], check=True)
            subprocess.run([str(executable)], check=True)


if __name__ == "__main__":
    unittest.main()
