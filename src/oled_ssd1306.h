#ifndef OLED_SSD1306_H
#define OLED_SSD1306_H

/*
 * SSD1306 OLED 显示驱动。
 * 128x64 像素，I2C 接口，支持文本显示。
 */

#define OLED_DEFAULT_DEV "/dev/i2c-2"
#define OLED_DEFAULT_ADDR 0x3c
#define OLED_WIDTH 128
#define OLED_HEIGHT 64

struct oled_ssd1306 {
    int fd;
    unsigned char buf[OLED_WIDTH * OLED_HEIGHT / 8];    /* 显存缓冲区 */
};

/* 打开 OLED 设备。成功返回 0，失败返回 -1。 */
int oled_open(struct oled_ssd1306 *oled, const char *i2c_dev, int addr);

/* 关闭 OLED 设备。 */
void oled_close(struct oled_ssd1306 *oled);

/* 初始化 OLED 控制器。成功返回 0，失败返回 -1。 */
int oled_init(struct oled_ssd1306 *oled);

/* 清空显存缓冲区。 */
void oled_clear(struct oled_ssd1306 *oled);

/*
 * 在指定位置绘制文本。
 * x: 列坐标（0-127）。
 * page: 页坐标（0-7），每页 8 像素高。
 * text: 要显示的文本。
 */
void oled_text(struct oled_ssd1306 *oled, int x, int page, const char *text);

/* 将显存缓冲区刷新到 OLED 屏幕。成功返回 0，失败返回 -1。 */
int oled_flush(struct oled_ssd1306 *oled);

#endif
