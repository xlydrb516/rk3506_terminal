#include "hcsr04.h"

/*
 * HC-SR04 超声波测距驱动。
 * 通过 GPIO 字符设备产生 10us TRIG 脉冲，并测量 ECHO 高电平持续时间。
 * 距离 = 高电平时间(us) / 58，单位为厘米。
 */

#include <fcntl.h>
#include <linux/gpio.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

static long long now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000LL + ts.tv_nsec / 1000LL;
}

static int request_output(const char *chip_path, int line, int initial)
{
    int chip = open(chip_path, O_RDONLY);
    struct gpiohandle_request req;

    if (chip < 0)
        return -1;

    memset(&req, 0, sizeof(req));
    req.lineoffsets[0] = (uint32_t)line;
    req.lines = 1;
    req.flags = GPIOHANDLE_REQUEST_OUTPUT;
    req.default_values[0] = (uint8_t)initial;
    snprintf(req.consumer_label, sizeof(req.consumer_label), "hcsr04-trig");

    if (ioctl(chip, GPIO_GET_LINEHANDLE_IOCTL, &req) < 0) {
        close(chip);
        return -1;
    }

    close(chip);
    return req.fd;
}

static int request_input(const char *chip_path, int line)
{
    int chip = open(chip_path, O_RDONLY);
    struct gpiohandle_request req;

    if (chip < 0)
        return -1;

    memset(&req, 0, sizeof(req));
    req.lineoffsets[0] = (uint32_t)line;
    req.lines = 1;
    req.flags = GPIOHANDLE_REQUEST_INPUT;
    snprintf(req.consumer_label, sizeof(req.consumer_label), "hcsr04-echo");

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

static int gpio_get(int fd)
{
    struct gpiohandle_data data;

    memset(&data, 0, sizeof(data));
    if (ioctl(fd, GPIOHANDLE_GET_LINE_VALUES_IOCTL, &data) < 0)
        return -1;
    return data.values[0] ? 1 : 0;
}

int hcsr04_open(struct hcsr04 *sensor, const char *trig_chip, int trig_line,
                const char *echo_chip, int echo_line)
{
    if (!sensor)
        return -1;

    sensor->trig_fd = request_output(trig_chip, trig_line, 0);
    sensor->echo_fd = -1;
    if (sensor->trig_fd < 0)
        return -1;

    sensor->echo_fd = request_input(echo_chip, echo_line);
    if (sensor->echo_fd < 0) {
        hcsr04_close(sensor);
        return -1;
    }

    return 0;
}

void hcsr04_close(struct hcsr04 *sensor)
{
    if (!sensor)
        return;
    if (sensor->trig_fd >= 0) {
        gpio_set(sensor->trig_fd, 0);
        close(sensor->trig_fd);
    }
    if (sensor->echo_fd >= 0)
        close(sensor->echo_fd);
    sensor->trig_fd = -1;
    sensor->echo_fd = -1;
}

int hcsr04_measure_cm(struct hcsr04 *sensor, double *distance_cm)
{
    long long deadline;
    long long rise_us;
    long long fall_us;
    int value;

    if (!sensor || sensor->trig_fd < 0 || sensor->echo_fd < 0 || !distance_cm)
        return -1;

    /* 先拉低 2ms 确保模块处于空闲状态 */
    gpio_set(sensor->trig_fd, 0);
    usleep(2000);

    /* 产生 10us TRIG 脉冲触发测距 */
    if (gpio_set(sensor->trig_fd, 1) < 0)
        return -1;
    usleep(12);
    if (gpio_set(sensor->trig_fd, 0) < 0)
        return -1;

    /* 等待 ECHO 上升沿，超时约 40ms（对应约 6.8m） */
    deadline = now_us() + 40000;
    while ((value = gpio_get(sensor->echo_fd)) == 0) {
        if (now_us() > deadline)
            return -2;
    }
    if (value < 0)
        return -1;
    rise_us = now_us();

    /* 等待 ECHO 下降沿，超时约 40ms */
    deadline = rise_us + 40000;
    while ((value = gpio_get(sensor->echo_fd)) == 1) {
        if (now_us() > deadline)
            return -3;
    }
    if (value < 0)
        return -1;
    fall_us = now_us();

    /* 距离 = 高电平时间(us) / 58，声速约 340m/s */
    *distance_cm = (fall_us - rise_us) / 58.0;
    return 0;
}
