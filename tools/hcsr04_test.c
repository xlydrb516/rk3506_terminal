#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define DEFAULT_TRIG_CHIP "/dev/gpiochip3"
#define DEFAULT_ECHO_CHIP "/dev/gpiochip3"
#define DEFAULT_TRIG_LINE 12
#define DEFAULT_ECHO_LINE 11

static long long now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000LL + ts.tv_nsec / 1000LL;
}

static const char *env_str(const char *name, const char *fallback)
{
    const char *value = getenv(name);
    return value && value[0] ? value : fallback;
}

static int env_int(const char *name, int fallback)
{
    const char *value = getenv(name);
    return value && value[0] ? atoi(value) : fallback;
}

static int request_output(const char *chip_path, int line, int initial)
{
    int chip = open(chip_path, O_RDONLY);
    struct gpiohandle_request req;

    if (chip < 0) {
        perror("open trig gpiochip");
        return -1;
    }

    memset(&req, 0, sizeof(req));
    req.lineoffsets[0] = (uint32_t)line;
    req.lines = 1;
    req.flags = GPIOHANDLE_REQUEST_OUTPUT;
    req.default_values[0] = (uint8_t)initial;
    snprintf(req.consumer_label, sizeof(req.consumer_label), "hcsr04-trig");

    if (ioctl(chip, GPIO_GET_LINEHANDLE_IOCTL, &req) < 0) {
        perror("request trig line");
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

    if (chip < 0) {
        perror("open echo gpiochip");
        return -1;
    }

    memset(&req, 0, sizeof(req));
    req.lineoffsets[0] = (uint32_t)line;
    req.lines = 1;
    req.flags = GPIOHANDLE_REQUEST_INPUT;
    snprintf(req.consumer_label, sizeof(req.consumer_label), "hcsr04-echo");

    if (ioctl(chip, GPIO_GET_LINEHANDLE_IOCTL, &req) < 0) {
        perror("request echo line");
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

static int measure_once(int trig_fd, int echo_fd, double *distance_cm)
{
    long long deadline;
    long long rise_us;
    long long fall_us;

    gpio_set(trig_fd, 0);
    usleep(2000);
    if (gpio_set(trig_fd, 1) < 0)
        return -1;
    usleep(12);
    if (gpio_set(trig_fd, 0) < 0)
        return -1;

    deadline = now_us() + 40000;
    while (gpio_get(echo_fd) == 0) {
        if (now_us() > deadline)
            return -2;
    }
    rise_us = now_us();

    deadline = rise_us + 40000;
    while (gpio_get(echo_fd) == 1) {
        if (now_us() > deadline)
            return -3;
    }
    fall_us = now_us();

    *distance_cm = (fall_us - rise_us) / 58.0;
    return 0;
}

int main(void)
{
    const char *trig_chip = env_str("HCSR04_TRIG_CHIP", DEFAULT_TRIG_CHIP);
    const char *echo_chip = env_str("HCSR04_ECHO_CHIP", DEFAULT_ECHO_CHIP);
    int trig_line = env_int("HCSR04_TRIG_LINE", DEFAULT_TRIG_LINE);
    int echo_line = env_int("HCSR04_ECHO_LINE", DEFAULT_ECHO_LINE);
    int trig_fd;
    int echo_fd;

    printf("HCSR04 trig=%s:%d echo=%s:%d\n",
           trig_chip, trig_line, echo_chip, echo_line);

    trig_fd = request_output(trig_chip, trig_line, 0);
    if (trig_fd < 0)
        return 1;

    echo_fd = request_input(echo_chip, echo_line);
    if (echo_fd < 0) {
        close(trig_fd);
        return 1;
    }

    for (int i = 0; i < 20; ++i) {
        double cm = 0.0;
        int ret = measure_once(trig_fd, echo_fd, &cm);

        if (ret == 0)
            printf("distance: %.1f cm\n", cm);
        else if (ret == -2)
            printf("timeout: echo did not rise\n");
        else if (ret == -3)
            printf("timeout: echo did not fall\n");
        else
            printf("measure error: %s\n", strerror(errno));
        usleep(250000);
    }

    gpio_set(trig_fd, 0);
    close(echo_fd);
    close(trig_fd);
    return 0;
}
