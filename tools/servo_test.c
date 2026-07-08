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

#define DEFAULT_SERVO_CHIP "/dev/gpiochip1"
#define DEFAULT_SERVO_LINE 26
#define SERVO_PERIOD_US 20000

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

static int request_output(const char *chip_path, int line)
{
    int chip = open(chip_path, O_RDONLY);
    struct gpiohandle_request req;

    if (chip < 0) {
        perror("open gpiochip");
        return -1;
    }

    memset(&req, 0, sizeof(req));
    req.lineoffsets[0] = (uint32_t)line;
    req.lines = 1;
    req.flags = GPIOHANDLE_REQUEST_OUTPUT;
    req.default_values[0] = 0;
    snprintf(req.consumer_label, sizeof(req.consumer_label), "servo-soft-pwm");

    if (ioctl(chip, GPIO_GET_LINEHANDLE_IOCTL, &req) < 0) {
        perror("request gpio line");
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

static int angle_to_pulse_us(int angle)
{
    if (angle < 0)
        angle = 0;
    if (angle > 180)
        angle = 180;

    return 500 + angle * 2000 / 180;
}

static void hold_angle(int fd, int angle, int hold_ms)
{
    int pulse_us = angle_to_pulse_us(angle);
    int cycles = hold_ms * 1000 / SERVO_PERIOD_US;

    printf("servo angle=%d pulse=%dus\n", angle, pulse_us);
    fflush(stdout);

    for (int i = 0; i < cycles; ++i) {
        gpio_set(fd, 1);
        usleep((useconds_t)pulse_us);
        gpio_set(fd, 0);
        usleep((useconds_t)(SERVO_PERIOD_US - pulse_us));
    }
}

int main(int argc, char **argv)
{
    const char *chip = env_str("SERVO_CHIP", DEFAULT_SERVO_CHIP);
    int line = env_int("SERVO_LINE", DEFAULT_SERVO_LINE);
    int fd;

    printf("Servo soft PWM: %s line %d\n", chip, line);
    fd = request_output(chip, line);
    if (fd < 0)
        return 1;

    if (argc > 1) {
        int angle = atoi(argv[1]);
        hold_angle(fd, angle, 1500);
    } else {
        hold_angle(fd, 0, 1200);
        hold_angle(fd, 90, 1200);
        hold_angle(fd, 180, 1200);
        hold_angle(fd, 90, 1200);
        hold_angle(fd, 0, 1200);
    }

    gpio_set(fd, 0);
    close(fd);
    return 0;
}
