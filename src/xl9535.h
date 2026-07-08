#ifndef XL9535_H
#define XL9535_H

/*
 * XL9535 扩展 IO 驱动。
 * 通过 I2C 控制 Wildfire LubanCat 扩展板的 LED、按键和蜂鸣器。
 */

#include <stdint.h>

#define XL9535_DEFAULT_DEV "/dev/i2c-0"
#define XL9535_DEFAULT_ADDR 0x21

/* P0 端口位定义：LED 低电平点亮，按键低电平按下，蜂鸣器高电平响 */
#define XL9535_LED1 0
#define XL9535_LED2 1
#define XL9535_LED3 2

#define XL9535_KEY1 3
#define XL9535_KEY2 4
#define XL9535_KEY3 5

#define XL9535_BUZZER 6

struct xl9535 {
    int fd;
    uint8_t p0_out;    /* P0 端口输出状态缓存 */
};

/*
 * 打开 XL9535 设备。
 * 成功返回 0，失败返回 -1（I2C 错误或权限不足）。
 */
int xl9535_open(struct xl9535 *dev, const char *i2c_dev, int addr);

/* 关闭 XL9535 并释放 I2C 资源。 */
void xl9535_close(struct xl9535 *dev);

/*
 * 初始化 Wildfire 扩展板。
 * 配置 P0_0..P0_2 为输出（LED），P0_3..P0_5 为输入（按键），P0_6 为输出（蜂鸣器）。
 */
int xl9535_init_fire_board(struct xl9535 *dev);

/* 读取 P0 端口状态，用于检测按键。 */
int xl9535_read_p0(struct xl9535 *dev, uint8_t *value);

/* 判断指定按键是否按下，返回非零表示按下。 */
int xl9535_key_pressed(uint8_t p0, int key_bit);

/* 设置 LED 状态，on 非零点亮。 */
int xl9535_led_set(struct xl9535 *dev, int led_bit, int on);

/* 设置蜂鸣器状态，on 非零响。 */
int xl9535_buzzer_set(struct xl9535 *dev, int on);

/* 设置所有 LED 状态，on 非零全亮。 */
int xl9535_all_leds(struct xl9535 *dev, int on);

#endif
