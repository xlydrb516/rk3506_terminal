#include "xl9535.h"

/*
 * XL9535 扩展 IO 驱动。
 * 通过 I2C 控制 Wildfire LubanCat 扩展板的 LED、按键和蜂鸣器。
 */

#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/i2c-dev.h>

/* XL9535 寄存器地址 */
#define REG_INPUT_P0  0x00    /* P0 端口输入寄存器（只读） */
#define REG_OUTPUT_P0 0x02    /* P0 端口输出寄存器 */
#define REG_CONFIG_P0 0x06    /* P0 端口方向配置（0=输出，1=输入） */

static int write_reg(struct xl9535 *dev, uint8_t reg, uint8_t value)
{
    uint8_t buf[2] = {reg, value};
    return write(dev->fd, buf, sizeof(buf)) == (ssize_t)sizeof(buf) ? 0 : -1;
}

static int read_reg(struct xl9535 *dev, uint8_t reg, uint8_t *value)
{
    if (write(dev->fd, &reg, 1) != 1)
        return -1;

    return read(dev->fd, value, 1) == 1 ? 0 : -1;
}

int xl9535_open(struct xl9535 *dev, const char *i2c_dev, int addr)
{
    dev->fd = open(i2c_dev, O_RDWR);
    if (dev->fd < 0) {
        perror("open i2c");
        return -1;
    }

    if (ioctl(dev->fd, I2C_SLAVE, addr) < 0) {
        perror("ioctl I2C_SLAVE");
        close(dev->fd);
        dev->fd = -1;
        return -1;
    }

    dev->p0_out = 0xbf;
    return 0;
}

void xl9535_close(struct xl9535 *dev)
{
    if (dev->fd >= 0)
        close(dev->fd);
    dev->fd = -1;
}

int xl9535_init_fire_board(struct xl9535 *dev)
{
    /*
     * Wildfire LubanCat 扩展板接线：
     * P0_0..P0_2 = LED，低电平点亮
     * P0_3..P0_5 = 按键，低电平按下
     * P0_6       = 有源蜂鸣器，高电平响
     */

    /* 初始状态：LED 灭，蜂鸣器不响 */
    dev->p0_out = 0xbf;
    if (write_reg(dev, REG_OUTPUT_P0, dev->p0_out) < 0)
        return -1;

    /* 方向配置：0xb8 = 0b10111000，P0_0..P0_2 和 P0_6 为输出 */
    return write_reg(dev, REG_CONFIG_P0, 0xb8);
}

int xl9535_read_p0(struct xl9535 *dev, uint8_t *value)
{
    return read_reg(dev, REG_INPUT_P0, value);
}

/* 按键低电平按下，取反后与掩码相与为 0 表示按下 */
int xl9535_key_pressed(uint8_t p0, int key_bit)
{
    return (p0 & (1u << key_bit)) == 0;
}

/* LED 低电平点亮：清零点亮，置位熄灭 */
int xl9535_led_set(struct xl9535 *dev, int led_bit, int on)
{
    if (on)
        dev->p0_out &= (uint8_t)~(1u << led_bit);
    else
        dev->p0_out |= (uint8_t)(1u << led_bit);

    return write_reg(dev, REG_OUTPUT_P0, dev->p0_out);
}

/* 蜂鸣器高电平响：置位响，清零不响 */
int xl9535_buzzer_set(struct xl9535 *dev, int on)
{
    if (on)
        dev->p0_out |= (uint8_t)(1u << XL9535_BUZZER);
    else
        dev->p0_out &= (uint8_t)~(1u << XL9535_BUZZER);

    return write_reg(dev, REG_OUTPUT_P0, dev->p0_out);
}

/* 同时控制所有 LED：0x07 = P0_0..P0_2 三位掩码 */
int xl9535_all_leds(struct xl9535 *dev, int on)
{
    if (on)
        dev->p0_out &= (uint8_t)~0x07;
    else
        dev->p0_out |= 0x07;

    return write_reg(dev, REG_OUTPUT_P0, dev->p0_out);
}
