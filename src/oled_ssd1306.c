#include "oled_ssd1306.h"

/*
 * SSD1306 OLED 显示驱动。
 * 128x64 像素，I2C 接口，支持 ASCII 文本显示。
 */

#include <ctype.h>
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* 5x7 ASCII 字体表，索引为字符 ASCII 码减 32 */
static const unsigned char font5x7[][5] = {
    [' ' - 32] = {0x00, 0x00, 0x00, 0x00, 0x00},
    ['!' - 32] = {0x00, 0x00, 0x5f, 0x00, 0x00},
    ['-' - 32] = {0x08, 0x08, 0x08, 0x08, 0x08},
    ['.' - 32] = {0x00, 0x60, 0x60, 0x00, 0x00},
    [':' - 32] = {0x00, 0x36, 0x36, 0x00, 0x00},
    ['0' - 32] = {0x3e, 0x51, 0x49, 0x45, 0x3e},
    ['1' - 32] = {0x00, 0x42, 0x7f, 0x40, 0x00},
    ['2' - 32] = {0x42, 0x61, 0x51, 0x49, 0x46},
    ['3' - 32] = {0x21, 0x41, 0x45, 0x4b, 0x31},
    ['4' - 32] = {0x18, 0x14, 0x12, 0x7f, 0x10},
    ['5' - 32] = {0x27, 0x45, 0x45, 0x45, 0x39},
    ['6' - 32] = {0x3c, 0x4a, 0x49, 0x49, 0x30},
    ['7' - 32] = {0x01, 0x71, 0x09, 0x05, 0x03},
    ['8' - 32] = {0x36, 0x49, 0x49, 0x49, 0x36},
    ['9' - 32] = {0x06, 0x49, 0x49, 0x29, 0x1e},
    ['A' - 32] = {0x7e, 0x11, 0x11, 0x11, 0x7e},
    ['B' - 32] = {0x7f, 0x49, 0x49, 0x49, 0x36},
    ['C' - 32] = {0x3e, 0x41, 0x41, 0x41, 0x22},
    ['D' - 32] = {0x7f, 0x41, 0x41, 0x22, 0x1c},
    ['E' - 32] = {0x7f, 0x49, 0x49, 0x49, 0x41},
    ['F' - 32] = {0x7f, 0x09, 0x09, 0x09, 0x01},
    ['G' - 32] = {0x3e, 0x41, 0x49, 0x49, 0x7a},
    ['H' - 32] = {0x7f, 0x08, 0x08, 0x08, 0x7f},
    ['I' - 32] = {0x00, 0x41, 0x7f, 0x41, 0x00},
    ['J' - 32] = {0x20, 0x40, 0x41, 0x3f, 0x01},
    ['K' - 32] = {0x7f, 0x08, 0x14, 0x22, 0x41},
    ['L' - 32] = {0x7f, 0x40, 0x40, 0x40, 0x40},
    ['M' - 32] = {0x7f, 0x02, 0x0c, 0x02, 0x7f},
    ['N' - 32] = {0x7f, 0x04, 0x08, 0x10, 0x7f},
    ['O' - 32] = {0x3e, 0x41, 0x41, 0x41, 0x3e},
    ['P' - 32] = {0x7f, 0x09, 0x09, 0x09, 0x06},
    ['Q' - 32] = {0x3e, 0x41, 0x51, 0x21, 0x5e},
    ['R' - 32] = {0x7f, 0x09, 0x19, 0x29, 0x46},
    ['S' - 32] = {0x46, 0x49, 0x49, 0x49, 0x31},
    ['T' - 32] = {0x01, 0x01, 0x7f, 0x01, 0x01},
    ['U' - 32] = {0x3f, 0x40, 0x40, 0x40, 0x3f},
    ['V' - 32] = {0x1f, 0x20, 0x40, 0x20, 0x1f},
    ['W' - 32] = {0x3f, 0x40, 0x38, 0x40, 0x3f},
    ['X' - 32] = {0x63, 0x14, 0x08, 0x14, 0x63},
    ['Y' - 32] = {0x07, 0x08, 0x70, 0x08, 0x07},
    ['Z' - 32] = {0x61, 0x51, 0x49, 0x45, 0x43},
};

static int oled_write_cmd(struct oled_ssd1306 *oled, unsigned char cmd)
{
    unsigned char buf[2] = {0x00, cmd};
    return write(oled->fd, buf, sizeof(buf)) == (ssize_t)sizeof(buf) ? 0 : -1;
}

static int oled_write_cmds(struct oled_ssd1306 *oled, const unsigned char *cmds, int count)
{
    for (int i = 0; i < count; ++i) {
        if (oled_write_cmd(oled, cmds[i]) < 0)
            return -1;
    }
    return 0;
}

int oled_open(struct oled_ssd1306 *oled, const char *i2c_dev, int addr)
{
    memset(oled, 0, sizeof(*oled));
    oled->fd = open(i2c_dev, O_RDWR);
    if (oled->fd < 0) {
        perror("open oled i2c");
        return -1;
    }

    if (ioctl(oled->fd, I2C_SLAVE, addr) < 0) {
        perror("ioctl oled I2C_SLAVE");
        close(oled->fd);
        oled->fd = -1;
        return -1;
    }

    return 0;
}

void oled_close(struct oled_ssd1306 *oled)
{
    if (oled->fd >= 0)
        close(oled->fd);
    oled->fd = -1;
}

int oled_init(struct oled_ssd1306 *oled)
{
    /* SSD1306 初始化命令序列 */
    static const unsigned char init_cmds[] = {
        0xae,       /* display off */
        0xd5, 0x80, /* clock divider */
        0xa8, 0x3f, /* multiplex ratio 1/64 */
        0xd3, 0x00, /* display offset 0 */
        0x40,       /* start line 0 */
        0x8d, 0x14, /* charge pump enable */
        0x20, 0x00, /* horizontal addressing mode */
        0xa1,       /* segment remap（左右翻转） */
        0xc8,       /* COM scan direction（上下翻转） */
        0xda, 0x12, /* COM pins 配置 */
        0x81, 0xcf, /* contrast 亮度 */
        0xd9, 0xf1, /* pre-charge period */
        0xdb, 0x40, /* VCOMH deselect level */
        0xa4,       /* resume RAM display */
        0xa6,       /* normal display（非反显） */
        0xaf        /* display on */
    };

    oled_clear(oled);
    if (oled_write_cmds(oled, init_cmds, (int)sizeof(init_cmds)) < 0)
        return -1;
    return oled_flush(oled);
}

void oled_clear(struct oled_ssd1306 *oled)
{
    memset(oled->buf, 0, sizeof(oled->buf));
}

static const unsigned char *glyph_for(char ch)
{
    unsigned char c = (unsigned char)toupper((unsigned char)ch);

    if (c < 32 || c > 90)
        c = ' ';

    return font5x7[c - 32];
}

void oled_text(struct oled_ssd1306 *oled, int x, int page, const char *text)
{
    int pos = x;

    if (page < 0 || page >= 8)
        return;

    while (*text && pos + 5 < OLED_WIDTH) {
        const unsigned char *g = glyph_for(*text++);

        for (int col = 0; col < 5; ++col)
            oled->buf[page * OLED_WIDTH + pos++] = g[col];
        if (pos < OLED_WIDTH)
            oled->buf[page * OLED_WIDTH + pos++] = 0x00;
    }
}

int oled_flush(struct oled_ssd1306 *oled)
{
    unsigned char chunk[17];

    /* 设置列地址范围 0-127，页地址范围 0-7 */
    if (oled_write_cmd(oled, 0x21) < 0 ||
        oled_write_cmd(oled, 0x00) < 0 ||
        oled_write_cmd(oled, 0x7f) < 0 ||
        oled_write_cmd(oled, 0x22) < 0 ||
        oled_write_cmd(oled, 0x00) < 0 ||
        oled_write_cmd(oled, 0x07) < 0)
        return -1;

    /* 分 16 字节一块写入显存，0x40 表示数据模式 */
    chunk[0] = 0x40;
    for (int off = 0; off < (int)sizeof(oled->buf); off += 16) {
        memcpy(&chunk[1], &oled->buf[off], 16);
        if (write(oled->fd, chunk, sizeof(chunk)) != (ssize_t)sizeof(chunk))
            return -1;
    }

    return 0;
}
