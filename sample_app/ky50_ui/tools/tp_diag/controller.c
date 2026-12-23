/* Sitronix v45.00.260813: maintenance registers and read-only Flash commands.
 * Only run with the polling driver detached. The caller resets TP afterwards.
 */
#include "diag.h"
#include <errno.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

enum { RUNTIME = 0x55, MAINTENANCE = 0x28, BLOCK = 256 };
static uint8_t image[FLASH_SIZE];

static int transfer(int fd, unsigned address, uint8_t *cmd, unsigned size,
                    uint8_t *out, unsigned count)
{
    struct i2c_msg msg[] = {
        {.addr = address, .len = size, .buf = cmd},
        {.addr = address, .flags = I2C_M_RD, .len = count, .buf = out}
    };
    struct i2c_rdwr_ioctl_data io = {.msgs = msg, .nmsgs = out ? 2 : 1};
    int n = ioctl(fd, I2C_RDWR, &io);
    if (n < 0) return -errno;
    return (unsigned)n == io.nmsgs ? 0 : -EIO;
}

void probe_runtime(int fd, struct probe *result)
{
    *result = (struct probe){0};
    for (int i = 0; i < READ_TRIES; ++i) {
        uint8_t reg[] = {0, 0}, data[16];
        int rc = transfer(fd, RUNTIME, reg, sizeof(reg), data, sizeof(data));
        ++result->tries;
        if (rc) {
            result->error = rc;
            printf("0x55 try=%d error=%d\n", i + 1, rc);
        } else {
            ++result->acks;
            bool valid = be16(data + 5) == 480 && be16(data + 7) == 854 &&
                         data[9] && data[9] <= MAX_POINTS;
            if (valid || !result->valid) memcpy(result->data, data, sizeof(data));
            result->valid += valid;
            printf("0x55 try=%d valid=%d info=", i + 1, valid);
            for (unsigned k = 0; k < sizeof(data); ++k) printf(" %02x", data[k]);
            putchar('\n');
        }
        if (i + 1 < READ_TRIES) usleep(100000);
    }
}

static int read_identity(int fd, bool version, uint8_t *value)
{
    uint8_t setup[][6] = {
        {0, 0x53, 0x71, 0x23, 0xa5, 0x3c},
        {0, 0x53, 0x71, 0x23, 0x14, 0x55},
        {0, 0x53, 0x71, 0x23, 0x55, 0x55}
    };
    for (unsigned i = 0; i < sizeof(setup) / sizeof(setup[0]); ++i) {
        int rc = transfer(fd, MAINTENANCE, setup[i], 6, NULL, 0);
        if (rc) return rc;
        /* Allow the controller time to latch each address-mode key. */
        usleep(5000);
    }
    uint8_t chip[] = {0xa2, 0x81, 0x01, 0x1e};
    uint8_t sfr[] = {0xa2, 0x80, 0xf0, 0x12};
    uint8_t data[3];
    int rc = transfer(fd, MAINTENANCE, version ? sfr : chip, 4, data, 3);
    if (rc) return rc;
    printf("0x28 %s raw=%02x %02x %02x\n", version ? "SFR" : "ID", data[0], data[1], data[2]);
    *value = data[1]; /* sitronix_get_chip_id / sitronix_get_ic_sfrver: off + 1 */
    return 0;
}

/* Volatile MCU/AFE setup from st_icp_flash_wakeup. No write enable, erase,
 * page program or status writes. Only AB, 9F, 05 and 03 reach the Flash. */
static int wake_flash(int fd)
{
    struct step { uint8_t cmd[6]; unsigned delay_ms; };
    struct step steps[] = {
        {{0, 0x53, 0x71, 0x23, 0xa5, 0x3c}, 0},
        {{0, 0x53, 0x71, 0x23, 0xa5, 0x3c}, 0},
        {{0, 0x53, 0x71, 0x23, 0x94, 0x55}, 0},
        {{0, 0x53, 0x71, 0x23, 0x14, 0x55}, 0},
        {{0, 0, 0xf3, 0, 0x5a, 0xa5}, 0},
        {{0, 0, 0xf3, 2, 0, 1}, 200},
        {{0, 1, 1, 0xdc, 0, 0}, 10},
        {{0, 1, 1, 0xdc, 0xf3, 0xf3}, 100},
        {{0, 0, 0xf3, 2, 0, 0}, 0},
        {{0, 0, 0xf3, 0x16, 0, 1}, 100}
    };
    for (unsigned i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
        int rc = transfer(fd, MAINTENANCE, steps[i].cmd, 6, NULL, 0);
        if (rc) return rc;
        usleep(steps[i].delay_ms ? steps[i].delay_ms * 1000 : 5000);
    }
    uint8_t wake[] = {0, 0xab};
    int rc = transfer(fd, MAINTENANCE, wake, sizeof(wake), NULL, 0);
    usleep(100000);
    return rc;
}

static unsigned be24(const uint8_t *p)
{
    return (unsigned)p[0] << 16 | be16(p + 1);
}

static unsigned crc24(const uint8_t *p, unsigned length)
{
    unsigned crc = 0;
    for (unsigned i = 0; i < length; ++i) {
        crc ^= (unsigned)p[i] << 16;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc & 0x800000) ? (crc << 1) ^ 0x864cfb : crc << 1;
        crc &= 0xffffff;
    }
    return crc;
}

/* st_check_fw / st_check_cfg. Offsets come from untrusted panel data. */
static void inspect_image(struct flash_check *f, uint8_t chip)
{
    for (unsigned i = 0; i < FLASH_SIZE; ++i) f->non_ff += image[i] != 0xff;
    if (!f->non_ff) return;
    bool large = image[0x84] == 0;
    unsigned end = large ? be24(image + 0x85) : be16(image + 0x84);
    unsigned info = large ? be24(image + 0x96) : be16(image + 0x93);
    f->cfg_offset = large ? 0x12000 : (chip == 0x84 ? 0xf000 : 0x10000);
    if (end >= 0x99 && end < f->cfg_offset) {
        f->crc_available = true;
        f->stored = be24(image + end - 2);
        f->computed = crc24(image, end - 2);
        f->tfi3 = info <= end - 6 && !memcmp(image + info, "TFI3", 4);
    }
    const uint8_t *cfg = image + f->cfg_offset;
    if (!memcmp(cfg, "CFT1", 4)) {
        f->cfg_size = 3 + be16(cfg + (cfg[8] == 0x84 ? 11 : 10));
        f->cft1 = f->cfg_size >= 13 && f->cfg_size <= FLASH_SIZE - f->cfg_offset;
    }
}

static int read_flash(int fd, struct flash_check *f)
{
    int rc = wake_flash(fd);
    if (rc) return rc;
    for (unsigned pass = 0; pass < 2; ++pass) {
        uint8_t id_cmd[] = {0xa0, 0x9f}, sr_cmd[] = {0xa0, 0x05}, id[4], data[BLOCK];
        f->pass = pass + 1;
        f->blocks = 0;
        rc = transfer(fd, MAINTENANCE, id_cmd, 2, id, sizeof(id));
        if (rc) return rc;
        rc = transfer(fd, MAINTENANCE, sr_cmd, 2, &f->status, 1);
        if (rc) return rc;
        printf("pass=%u JEDEC=%02x %02x %02x SR=%02x\n", f->pass, id[0], id[1], id[2], f->status);
        if (pass && memcmp(id, f->id, 3)) return -EILSEQ;
        memcpy(f->id, id, 3);
        f->identified = true;
        if (!id[0] || id[0] == 0xff || !id[2] || id[2] == 0xff) return -ENODEV;
        if (f->status & 1) return -EBUSY;
        for (unsigned i = 0; i < FLASH_SIZE; i += BLOCK) {
            unsigned a = pass ? FLASH_SIZE - BLOCK - i : i;
            uint8_t cmd[] = {0xa3, 0x03, a >> 16, a >> 8, a};
            rc = transfer(fd, MAINTENANCE, cmd, sizeof(cmd), data, BLOCK);
            if (rc) return rc;
            if (pass && memcmp(image + a, data, BLOCK)) return -EILSEQ;
            if (!pass) memcpy(image + a, data, BLOCK);
            ++f->blocks;
            if (!(f->blocks % 32)) show_progress();
        }
    }
    return 0;
}

void check_controller(int fd, struct diagnostic *d)
{
    d->phase = IDS;
    show_progress();
    for (int i = 0; i < READ_TRIES; ++i) {
        uint8_t chip, sfr;
        int rc = read_identity(fd, false, &chip);
        if (!rc) rc = read_identity(fd, true, &sfr);
        if (rc) {
            d->id_error = rc;
            continue;
        }
        if (d->id_count && (chip != d->chip || sfr != d->sfr)) {
            d->id_error = -EILSEQ;
            break;
        }
        d->chip = chip;
        d->sfr = sfr;
        ++d->id_count;
    }
    printf("0x28 count=%d chip=%02x sfr=%02x error=%d\n", d->id_count, d->chip, d->sfr, d->id_error);
    /* Restrict the ICP setup to the verified KY50 controller. */
    if (d->id_count != READ_TRIES || d->chip != 0x86 || !d->sfr || d->sfr == 0xff) return;
    d->phase = FLASH;
    show_progress();
    struct flash_check *f = &d->flash;
    f->error = read_flash(fd, f);
    if (!f->error) {
        f->complete = true;
        inspect_image(f, d->chip);
        printf("0..01ffff two equal reads, non_ff=%u ff=%u TFI3=%d CFT1=%d cfg=%06x size=%u crc=%06x/%06x\n",
               f->non_ff, FLASH_SIZE - f->non_ff, f->tfi3, f->cft1, f->cfg_offset,
               f->cfg_size, f->stored, f->computed);
    } else {
        printf("Flash error=%d pass=%u blocks=%u\n", f->error, f->pass, f->blocks);
    }
}
