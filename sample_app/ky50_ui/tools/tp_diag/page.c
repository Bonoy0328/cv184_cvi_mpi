#include "diag.h"
#include "glyphs.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

enum {
    BG = 0x0a1523, PANEL = 0x122439, WHITE = 0xf3f8ff, MUTED = 0xa9bfd5,
    BLUE = 0x73caff, GREEN = 0x59e2ba, AMBER = 0xffcd77, RED = 0xff8585
};
static uint8_t *screen;
static unsigned pitch;

static void rect(int x, int y, int w, int h, unsigned color)
{
    for (int j = y; j < y + h; ++j) {
        if (j < 0 || j >= 854) continue;
        for (int i = x; i < x + w; ++i) {
            if (i < 0 || i >= 480) continue;
            uint8_t *p = screen + j * pitch + 3 * i;
            p[0] = color >> 16;
            p[1] = color >> 8;
            p[2] = color;
        }
    }
}

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
static const struct glyph *lookup(const char *s, bool large)
{
    const struct glyph *table = large ? glyphs_25 : glyphs_19;
    size_t lo = 0, hi = COUNT(glyphs_19);
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        int cmp = strncmp(s, table[mid].utf8, strlen(table[mid].utf8));
        if (!cmp) return table + mid;
        if (cmp < 0) hi = mid;
        else lo = mid + 1;
    }
    return NULL;
}

/* Negative x anchors a string at its right edge. */
static void label(int x, int y, unsigned color, bool large, const char *fmt, ...)
    __attribute__((format(printf, 5, 6)));
static void label(int x, int y, unsigned color, bool large, const char *fmt, ...)
{
    char text[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    const struct glyph *glyph[sizeof(text)];
    int n = 0, width = 0;
    for (const char *s = text; *s;) {
        const struct glyph *g = lookup(s, large);
        if (!g) {
            fprintf(stderr, "Missing glyph: %s\n", s);
            return;
        }
        glyph[n++] = g;
        width += g->width;
        s += strlen(g->utf8);
    }
    if (x < 0) x = -x - width;
    if (x < 0 || x + width > 480) {
        fprintf(stderr, "Label overflow: %s\n", text);
        return;
    }
    unsigned h = large ? 31 : 25;
    for (int i = 0; i < n; ++i) {
        const struct glyph *g = glyph[i];
        const uint8_t *alpha = (large ? alpha_25 : alpha_19) + g->offset;
        for (unsigned row = 0; row < h; ++row) {
            uint8_t *p = screen + (y + row) * pitch + x * 3;
            for (unsigned col = 0; col < g->width; ++col, p += 3) {
                unsigned a = *alpha++;
                if (!a) continue;
                for (unsigned k = 0; k < 3; ++k) {
                    unsigned c = (color >> (16 - k * 8)) & 255;
                    p[k] = (c * a + p[k] * (255 - a)) / 255;
                }
            }
        }
        x += g->width;
    }
}

static void status_line(unsigned color, const char *title, const char *hint)
{
    rect(14, 55, 452, 80, PANEL);
    rect(14, 55, 5, 80, color);
    label(31, 64, color, true, "%s", title);
    label(31, 101, WHITE, false, "%s", hint);
}

static void summary(const struct diagnostic *d)
{
    const struct flash_check *f = &d->flash;
    if (d->phase != LIVE) {
        const char *stages[] = {"读取工作地址", "识别触控芯片", "校验触控 Flash", "恢复触控工作模式"};
        status_line(BLUE, stages[d->phase], "正在自检，请稍候");
    } else if (d->bus_error || !d->mux_ok) {
        status_line(RED, "I2C1 总线异常", "检查总线设备及 C20 / C21 引脚复用");
    } else if (d->reset_error || d->rst == 0) {
        status_line(RED, "TP 复位异常", "检查 C18 和屏端 TP_RST 电平");
    } else if (f->complete && !f->non_ff) {
        status_line(RED, "触控区全为 FF", "请核对该模组的固件和配置烧录记录");
    } else if (f->error == -EILSEQ) {
        status_line(RED, "两次 Flash 读取不一致", "检查供电和总线，断电后重新检测");
    } else if (f->complete && (!f->crc_available || f->stored != f->computed || !f->tfi3 || !f->cft1)) {
        status_line(AMBER, "固件或配置校验异常", "请核对固件版本、存储布局和配置头");
    } else if (!d->after.acks && !d->id_count) {
        status_line(RED, "两个接口均未读通", "检查排线、供电、复位和 I2C1 接线");
    } else if (!d->after.acks) {
        status_line(RED, "工作地址 0x55 读取失败", "检查触控固件启动、复位和供电时序");
    } else if (!d->after.valid) {
        status_line(RED, "0x55 参数异常", "核对分辨率、触点数和驱动协议");
    } else if (d->driver_error || !d->stats_available) {
        status_line(RED, "驱动或输入设备异常", "检查驱动加载和 Linux 输入设备");
    } else if (d->consecutive >= 3) {
        status_line(RED, "触控数据连续读取失败", "查看底部错误码，检查通信和供电");
    } else if (!d->initial.valid) {
        status_line(AMBER, "复位后已识别触控", "初次探测异常，核对上电及复位时序");
    } else if (!d->standalone && !d->original_bound) {
        status_line(AMBER, "原驱动未绑定，当前已识别", "核对开机探测时机，并滑动测试上报");
    } else if (d->after.valid < READ_TRIES || d->initial.valid < READ_TRIES) {
        status_line(AMBER, "0x55 回读不稳定", "检查排线和上电时序，再滑动测试");
    } else if (d->id_error == -EILSEQ) {
        status_line(AMBER, "芯片识别结果不一致", "已跳过 Flash 检查，请核对样品和复位时序");
    } else if (d->id_count == READ_TRIES && d->chip != 0x86) {
        status_line(AMBER, "芯片型号待核对", "已跳过 Flash 检查，请核对 Chip ID");
    } else if (!f->complete) {
        status_line(AMBER, "Flash 校验未完成", "工作地址可读，请滑动检查触控上报");
    } else if (d->invalid || d->lost) {
        status_line(AMBER, "坐标越界或事件丢失", "检查触控范围和输入事件计数");
    } else if (d->presses) {
        status_line(GREEN, d->active ? "已收到触摸坐标" : "已收到按下和抬起", "请划过四角和中心，观察十字与手指是否重合");
    } else if (d->updates >= 3) {
        status_line(AMBER, "数据有更新，尚无有效触点", "请滑动屏幕，核对坐标格式和输入事件");
    } else if (d->falls >= 3) {
        status_line(AMBER, "INT 有跳变，坐标未更新", "请滑动屏幕，检查触控数据和中断来源");
    } else {
        status_line(BLUE, "通信和固件校验通过", "请点击并滑动屏幕，确认触控上报");
    }
}

static void probe_line(int y, const char *title, const struct probe *p)
{
    label(24, y, MUTED, false, "%s", title);
    if (!p->tries) label(-456, y, MUTED, false, "--");
    else if (!p->acks) label(-456, y, RED, false, "读取失败  %d   0/%d", p->error, p->tries);
    else if (p->valid != p->tries)
        label(-456, y, AMBER, false, "应答 %d/%d   有效 %d/%d", p->acks, p->tries, p->valid, p->tries);
    else label(-456, y, GREEN, false, "有效  %d/%d", p->valid, p->tries);
}

static void runtime(const struct diagnostic *d)
{
    label(22, 149, BLUE, false, "I2C1    0x55 工作模式");
    if (d->bus_error) label(-456, 149, RED, false, "总线错误 %d", d->bus_error);
    else if (d->standalone) label(-456, 149, MUTED, false, "KY50 / ST7102");
    else label(-456, 149, d->original_bound ? WHITE : AMBER, false,
               "原驱动%s", d->original_bound ? "已绑定" : "未绑定");
    probe_line(180, "维护前", &d->initial);
    probe_line(209, "TP 复位后", &d->after);
    const struct probe *p = d->after.acks ? &d->after : &d->initial;
    const uint8_t *b = p->data;
    if (p->acks) {
        label(24, 238, WHITE, false, "FW %02X    Rev %02X.%02X.%02X.%02X", b[0], b[12], b[13], b[14], b[15]);
        label(-456, 238, WHITE, false, "状态 0x%02X", b[1]);
        label(24, 267, WHITE, false, "%u x %u     %u 点", be16(b + 5), be16(b + 7), b[9]);
        label(-456, 267, MUTED, false, "%s参数", p == &d->after ? "复位后" : "维护前");
    } else {
        label(24, 238, MUTED, false, "FW  --      Rev  --      状态  --");
        label(24, 267, MUTED, false, "分辨率  --      触点数  --");
    }
}

static void flash_info(const struct diagnostic *d)
{
    const struct flash_check *f = &d->flash;
    rect(14, 307, 452, 219, PANEL);
    label(24, 318, BLUE, false, "0x28 维护模式");
    if (d->id_error == -EILSEQ) label(-456, 318, RED, false, "读数不一致");
    else if (d->id_error) label(-456, 318, RED, false, "错误 %d   %d/3", d->id_error, d->id_count);
    else if (d->id_count) label(-456, 318, GREEN, false, "回读一致  %d/3", d->id_count);
    if (d->id_count && d->id_error != -EILSEQ)
        label(24, 347, WHITE, false, "Chip ID  0x%02X       SFR  0x%02X", d->chip, d->sfr);
    else label(24, 347, MUTED, false, "Chip ID  --       SFR  --");
    if (f->identified)
        label(24, 376, WHITE, false, "JEDEC  %02X %02X %02X       SR1  %02X",
              f->id[0], f->id[1], f->id[2], f->status);
    else label(24, 376, MUTED, false, "JEDEC  --       SR1  --");
    label(24, 405, MUTED, false, "Flash  00000-1FFFF");
    if (f->error) label(-456, 405, RED, false, "读取异常  %d", f->error);
    else if (f->complete) label(-456, 405, GREEN, false, "两遍一致  128 KiB");
    else if (d->phase == FLASH) label(-456, 405, BLUE, false, "第 %u 遍   %u%%", f->pass ? f->pass : 1, f->blocks * 100 / 512);
    else label(-456, 405, MUTED, false, "未校验");
    if (f->complete) {
        label(24, 434, f->non_ff ? WHITE : RED, false, "非 FF  %u      FF  %u 字节", f->non_ff, FLASH_SIZE - f->non_ff);
        label(24, 463, f->tfi3 ? GREEN : RED, false, "TFI3  %s", f->tfi3 ? "有" : "缺失");
        if (f->cft1) label(-456, 463, GREEN, false, "CFT1  %05X   %u B", f->cfg_offset, f->cfg_size);
        else label(-456, 463, RED, false, "CFT1  缺失或无效");
    } else {
        label(24, 434, MUTED, false, "非 FF  --      FF  --");
        label(24, 463, MUTED, false, "TFI3  --         CFT1  --");
    }
    if (f->crc_available)
        label(24, 492, f->stored == f->computed ? GREEN : RED, false, "CRC24  存储 %06X    计算 %06X", f->stored, f->computed);
    else label(24, 492, MUTED, false, "CRC24  --");
}

static const char *level(int value)
{
    if (value < 0) return "--";
    return value ? "H" : "L";
}

static void reports(const struct diagnostic *d)
{
    label(24, 541, BLUE, false, "触控上报");
    if (d->event >= 0) label(-456, 541, GREEN, false, "ky50_tddi   event%d", d->event);
    else if (d->phase == LIVE) label(-456, 541, RED, false, "输入设备不可用");
    label(24, 572, WHITE, false, "C18 RST  %s", level(d->rst));
    if (d->irq_available) label(-456, 572, WHITE, false, "C19 INT  %s    下降沿 %u", level(d->irq), d->falls);
    else label(-456, 572, MUTED, false, "C19 INT  未采集");
    if (d->stats_available) {
        label(24, 601, WHITE, false, "轮询 %u    更新 %u", d->polls, d->updates);
        if (d->errors) label(-456, 601, RED, false, "错误 %u (%d)", d->errors, d->last_error);
        else label(-456, 601, GREEN, false, "错误 0");
        label(24, 630, WHITE, false, "事件帧 %u    越界 %u    丢帧 %u", d->reports, d->invalid, d->lost);
    } else {
        label(24, 601, MUTED, false, "轮询 --    更新 --    错误 --");
        label(24, 630, MUTED, false, "事件帧 --    越界 --    丢帧 --");
    }
    rect(14, 669, 452, 82, PANEL);
    label(24, 677, d->active ? GREEN : WHITE, true, "%u 指    按下 %u    抬起 %u", d->active, d->presses, d->releases);
    if (d->presses) label(24, 717, WHITE, false, "%s坐标    X  %d      Y  %d", d->active ? "当前" : "最后", d->x, d->y);
    else label(24, 717, MUTED, false, "尚未收到触摸坐标");
    label(24, 765, MUTED, false, "LCD 复位设置  H20 / L20 / H120 ms");
    label(24, 797, MUTED, false, "TP 单独复位  L20 / H120 ms");
    label(-456, 797, d->mux_ok ? MUTED : RED, false, "C20/21 %s", d->mux_ok ? "I2C1" : "异常");
    for (int i = 0; i < MAX_POINTS; ++i) {
        const struct point *p = d->points + i;
        if (!p->down) continue;
        rect(p->x - 23, p->y - 2, 47, 5, BG);
        rect(p->x - 2, p->y - 23, 5, 47, BG);
        rect(p->x - 22, p->y - 1, 45, 3, AMBER);
        rect(p->x - 1, p->y - 22, 3, 45, AMBER);
    }
}

void draw_page(const struct diagnostic *d, uint8_t *pixels, unsigned stride, unsigned seconds)
{
    screen = pixels;
    pitch = stride;
    rect(0, 0, 480, 854, BG);
    label(20, 11, WHITE, true, "触控诊断");
    if (d->ipv4[0]) label(139, 16, GREEN, false, "ETH  %s", d->ipv4);
    else if (d->eth_link) label(139, 16, AMBER, false, "ETH  等待获取 IP");
    else label(139, 16, MUTED, false, "ETH  未连接");
    label(-456, 16, WHITE, false, "%02u:%02u:%02u", seconds / 3600, seconds / 60 % 60, seconds % 60);
    summary(d);
    runtime(d);
    flash_info(d);
    reports(d);
}
