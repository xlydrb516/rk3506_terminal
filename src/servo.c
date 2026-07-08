#include "servo.h"

/*
 * 舵机控制驱动。
 * 使用用户态软件 PWM 控制 SG90 舵机。
 * PWM 周期 20ms，脉宽 0.5ms-2.5ms 对应 0-180 度。
 */

#include <fcntl.h>
#include <linux/gpio.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* PWM 周期 20ms（50Hz），符合 SG90 舵机要求 */
#define SERVO_PERIOD_US 20000

static int request_output(const char *chip_path, int line)
{
    int chip = open(chip_path, O_RDONLY);
    struct gpiohandle_request req;

    if (chip < 0)
        return -1;

    memset(&req, 0, sizeof(req));
    req.lineoffsets[0] = (uint32_t)line;
    req.lines = 1;
    req.flags = GPIOHANDLE_REQUEST_OUTPUT;
    req.default_values[0] = 0;
    snprintf(req.consumer_label, sizeof(req.consumer_label), "servo");

    if (ioctl(chip, GPIO_GET_LINEHANDLE_IOCTL, &req) < 0) {
        close(chip);
        return -1;
    }

    close(chip);
    return req.fd;
}

static int gpio_set(int fd, int value)
{
    struct gpiohandle_data data;

    memset(&data, 0, sizeof(data));
    data.values[0] = (uint8_t)value;
    return ioctl(fd, GPIOHANDLE_SET_LINE_VALUES_IOCTL, &data);
}

/* 角度转换为脉宽：0度=0.5ms, 180度=2.5ms */
static int angle_to_pulse_us(int angle)
{
    if (angle < 0)
        angle = 0;
    if (angle > 180)
        angle = 180;

    return 500 + angle * 2000 / 180;
}

int servo_open(struct servo *servo, const char *chip_path, int line)
{
    if (!servo || !chip_path)
        return -1;

    servo->fd = request_output(chip_path, line);
    servo->angle = 90;
    return servo->fd < 0 ? -1 : 0;
}

void servo_close(struct servo *servo)
{
    if (!servo)
        return;
    if (servo->fd >= 0) {
        gpio_set(servo->fd, 0);
        close(servo->fd);
    }
    servo->fd = -1;
}

int servo_move_to(struct servo *servo, int angle, int hold_ms)
{
    int pulse_us;
    int cycles;

    if (!servo || servo->fd < 0)
        return -1;

    if (angle < 0)
        angle = 0;
    if (angle > 180)
        angle = 180;

    pulse_us = angle_to_pulse_us(angle);

    /* 计算需要输出的 PWM 周期数，确保舵机有足够时间转动到位 */
    cycles = hold_ms * 1000 / SERVO_PERIOD_US;
    if (cycles < 1)
        cycles = 1;

    /* 用户态软件 PWM：高电平持续 pulse_us，低电平补足 20ms 周期 */
    for (int i = 0; i < cycles; ++i) {
        gpio_set(servo->fd, 1);
        usleep((useconds_t)pulse_us);
        gpio_set(servo->fd, 0);
        usleep((useconds_t)(SERVO_PERIOD_US - pulse_us));
    }

    servo->angle = angle;
    return 0;
}
