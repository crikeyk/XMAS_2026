#include "storage.h"

#include "disk_layout.h"
#include "flash_disk.h"
#include "log.h"
#include "seed_files.h"
#include "usb_app.h"
#include "version.h"

#include "ff.h"
#include "hardware/flash.h"

#include <stdio.h>
#include <string.h>

extern char __flash_binary_end;

static FATFS fs;
static uint8_t work[16 * 1024];

static int mount_fs(void) {
    flash_disk_flush();
    return f_mount(&fs, "0:", 1) == FR_OK;
}

static void unmount_fs(void) {
    f_mount(0, "0:", 0);
    flash_disk_flush();
}

static int file_exists(const char *name) {
    char path[40];
    snprintf(path, sizeof path, "0:%s", name);
    FILINFO info;
    return f_stat(path, &info) == FR_OK;
}

static int write_all(const char *name, const void *data, unsigned len) {
    char path[40];
    snprintf(path, sizeof path, "0:%s", name);
    FIL fil;
    if (f_open(&fil, path, FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) return 0;
    UINT put = 0;
    FRESULT fr = f_write(&fil, data, len, &put);
    f_close(&fil);
    return fr == FR_OK && put == len;
}

static int read_all(const char *name, void *buf, int cap) {
    char path[40];
    snprintf(path, sizeof path, "0:%s", name);
    FIL fil;
    if (f_open(&fil, path, FA_READ) != FR_OK) return -1;
    int total = 0;
    uint8_t *p = buf;
    while (total < cap) {
        UINT n = 0;
        if (f_read(&fil, p + total, (UINT)(cap - total), &n) != FR_OK) {
            f_close(&fil);
            return -1;
        }
        if (!n) break;
        total += (int)n;
    }
    f_close(&fil);
    return total;
}

static void seed_files(void) {
    for (unsigned i = 0; i < g_seed_count; i++)
        write_all(g_seed_files[i].name, g_seed_files[i].data, g_seed_files[i].len);
    f_setlabel("0:CANDYCANE");
}

static int our_files_present(void) {
    return file_exists("settings.txt") || file_exists("message.txt") || file_exists("image.bmp");
}

static int keep_file(const char *name) {
    return !strcmp(name, "settings.txt") || !strcmp(name, "message.txt") ||
           !strcmp(name, "image.bmp") || !strcmp(name, "log.txt");
}

/* Drop anything the flasher or an older build left behind. One name at a
 * time, then rescan, because unlinking while reading the directory skips. */
static void remove_junk(void) {
    for (;;) {
        DIR dir;
        FILINFO info;
        char victim[64];
        victim[0] = 0;
        if (f_opendir(&dir, "0:") != FR_OK) return;
        while (f_readdir(&dir, &info) == FR_OK && info.fname[0]) {
            if (info.fattrib & AM_DIR) continue;
            if (keep_file(info.fname)) continue;
            snprintf(victim, sizeof victim, "%s", info.fname);
            break;
        }
        f_closedir(&dir);
        if (!victim[0]) return;
        char path[80];
        snprintf(path, sizeof path, "0:%s", victim);
        if (f_unlink(path) != FR_OK) return;
    }
}

/* The first line names the firmware. User settings below it stay put. */
static void stamp_settings(void) {
    static char buf[4096];
    static char out[4096];
    int n = read_all("settings.txt", buf, (int)sizeof buf - 1);
    if (n < 0 || n >= (int)sizeof buf - 1) return;
    buf[n] = 0;
    char want[40];
    snprintf(want, sizeof want, "# Firmware %s", FW_VERSION);
    int used = 0;
    int saw = 0;
    int changed = 0;
    char *p = buf;
    while (*p) {
        char *eol = strchr(p, '\n');
        int len = eol ? (int)(eol - p) : (int)strlen(p);
        int firmware_line = len >= 11 && memcmp(p, "# Firmware ", 11) == 0;
        if (firmware_line) {
            if (!saw) {
                int k = snprintf(out + used, sizeof out - (size_t)used, "%s\n", want);
                if (k < 0 || used + k >= (int)sizeof out) return;
                used += k;
                if (len != (int)strlen(want) || memcmp(p, want, (size_t)len) != 0) changed = 1;
                saw = 1;
            } else {
                changed = 1;
            }
        } else {
            int take = len + (eol ? 1 : 0);
            if (used + take >= (int)sizeof out) return;
            memcpy(out + used, p, (size_t)take);
            used += take;
        }
        if (!eol) break;
        p = eol + 1;
    }
    if (!saw) {
        char tmp[4096];
        int k = snprintf(tmp, sizeof tmp, "%s\n%.*s", want, used, out);
        if (k < 0 || k >= (int)sizeof tmp) return;
        memcpy(out, tmp, (size_t)k);
        used = k;
        changed = 1;
    }
    if (changed) write_all("settings.txt", out, (unsigned)used);
}

/* A drive formatted by a build that thought the flash was bigger runs past the
 * end of the chip. FatFs does not check that, so the volume has to. */
static int fits_flash(void) {
    uint64_t end = (uint64_t)fs.database + (uint64_t)(fs.n_fatent - 2) * fs.csize;
    return end <= flash_disk_blocks();
}

/* Keep what a person edits across a reformat. A file with data past the end
 * of the chip fails to read and is dropped. */
static struct {
    int n[3];
    char settings[SETTINGS_CAP];
    char message[MESSAGE_CAP];
    uint8_t bmp[BMP_CAP];
} kept;

static void keep_user_files(void) {
    kept.n[0] = read_all("settings.txt", kept.settings, (int)sizeof kept.settings);
    kept.n[1] = read_all("message.txt", kept.message, (int)sizeof kept.message);
    kept.n[2] = read_all("image.bmp", kept.bmp, (int)sizeof kept.bmp);
}

static void restore_user_files(void) {
    if (kept.n[0] > 0) write_all("settings.txt", kept.settings, (unsigned)kept.n[0]);
    if (kept.n[1] > 0) write_all("message.txt", kept.message, (unsigned)kept.n[1]);
    if (kept.n[2] > 0) write_all("image.bmp", kept.bmp, (unsigned)kept.n[2]);
}

/* FatFs writes the type string as "FAT     " for both FAT12 and FAT16, so the
 * name is the keeper. Anything not already called CANDYCANE is rebuilt. */
static int drive_ready(void) {
    char label[16];
    memset(label, 0, sizeof label);
    if (f_getlabel("0:", label, 0) != FR_OK) return 0;
    return strcmp(label, "CANDYCANE") == 0;
}

int storage_init(void) {
    uint32_t used = (uint32_t)&__flash_binary_end - XIP_BASE;
    if (used > FS_FLASH_OFFSET) {
        pov_log("POV> PROBLEM: program is %lu bytes and overlaps the drive", (unsigned long)used);
        return 0;
    }
    g_msc_busy = 1;
    int ok = mount_fs();
    int rescue = 0;
    if (ok && drive_ready() && !fits_flash()) {
        pov_log("POV> the old drive was bigger than the chip. Rebuilding it and keeping your files");
        memset(&kept, 0, sizeof kept);
        keep_user_files();
        rescue = 1;
    }
    if (ok && (rescue || !our_files_present() || !drive_ready())) {
        unmount_fs();
        ok = 0;
    }
    if (!ok) {
        pov_log("POV> preparing the CANDYCANE drive");
        MKFS_PARM opt;
        memset(&opt, 0, sizeof opt);
        opt.fmt = FM_FAT | FM_SFD;
        opt.n_fat = 2;
        opt.align = 8;
        opt.n_root = 512;
        opt.au_size = 512;
        FRESULT fr = f_mkfs("0:", &opt, work, sizeof work);
        if (fr != FR_OK || !mount_fs()) {
            pov_log("POV> PROBLEM: could not create the drive (%d)", (int)fr);
            g_msc_busy = 0;
            return 0;
        }
        seed_files();
        if (rescue) restore_user_files();
        stamp_settings();
    } else {
        remove_junk();
        stamp_settings();
    }
    uint8_t kind[8];
    memset(kind, 0, sizeof kind);
    flash_disk_flush();
    flash_disk_read(0, 0x36, kind, 8);
    pov_log("POV> drive %lu KB, %.8s", (unsigned long)(FS_FLASH_SIZE / 1024), kind);
    unmount_fs();
    g_msc_busy = 0;
    return 1;
}

int storage_load(Loaded *out) {
    memset(out, 0, sizeof *out);
    g_msc_busy = 1;
    if (!mount_fs()) {
        g_msc_busy = 0;
        return 0;
    }
    int n = read_all("settings.txt", out->settings, SETTINGS_CAP - 1);
    if (n >= 0) {
        out->settings[n] = 0;
        out->settings_len = n;
        out->have_settings = 1;
    }
    n = read_all("advanced.txt", out->advanced, SETTINGS_CAP - 1);
    if (n >= 0) {
        out->advanced[n] = 0;
        out->advanced_len = n;
        out->have_advanced = 1;
    }
    n = read_all("message.txt", out->message, MESSAGE_CAP - 1);
    if (n >= 0) {
        out->message[n] = 0;
        out->message_len = n;
        out->have_message = 1;
    }
    n = read_all("image.bmp", out->bmp, BMP_CAP);
    if (n > 0) {
        out->bmp_len = n;
        out->have_bmp = 1;
        if (n == BMP_CAP) pov_log("POV> PROBLEM: image.bmp is too big; the extra is ignored");
    }
    /* Drop a file called bootsel on the drive to reach the USB bootloader without
     * the button. Deleted here so the new firmware does not bounce straight back. */
    static const char *const bootsel_names[] = { "bootsel", "bootsel.txt" };
    for (unsigned i = 0; i < sizeof bootsel_names / sizeof bootsel_names[0]; i++) {
        if (!file_exists(bootsel_names[i])) continue;
        char path[40];
        snprintf(path, sizeof path, "0:%s", bootsel_names[i]);
        f_unlink(path);
        out->bootsel = 1;
    }
    unmount_fs();
    g_msc_busy = 0;
    return 1;
}

void storage_save_log(const char *line) {
    if (!line || !line[0]) return;
    if (usb_host_connected()) return;
    g_msc_busy = 1;
    if (!mount_fs()) {
        g_msc_busy = 0;
        return;
    }
    static char old[6144]; /* static: this is too big for the stack */
    int n = read_all("log.txt", old, (int)sizeof old - 1);
    if (n < 0) n = 0;
    old[n] = 0;
    static char *lines[64];
    int count = 0;
    char *p = old;
    while (*p && count < 63) {
        lines[count++] = p;
        char *nl = strchr(p, '\n');
        if (!nl) break;
        *nl = 0;
        p = nl + 1;
    }
    static char fresh[6144];
    int used = 0;
    int start = count > 59 ? count - 59 : 0;
    for (int i = start; i < count; i++) {
        if (!lines[i][0]) continue;
        int k = snprintf(fresh + used, sizeof fresh - (size_t)used, "%s\n", lines[i]);
        if (k < 0 || used + k >= (int)sizeof fresh) break;
        used += k;
    }
    int k = snprintf(fresh + used, sizeof fresh - (size_t)used, "%s\n", line);
    if (k > 0 && used + k < (int)sizeof fresh) used += k;
    write_all("log.txt", fresh, (unsigned)used);
    unmount_fs();
    g_msc_busy = 0;
}
