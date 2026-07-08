#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define DEFAULT_CHIP "/dev/gpiochip3"
#define DEFAULT_LINE 10
#define READ_RETRIES 8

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

static void delay_us(unsigned int us)
{
    struct timespec start;
    struct timespec now;
    long long deadline;

    clock_gettime(CLOCK_MONOTONIC, &start);
    deadline = (long long)start.tv_sec * 1000000LL + start.tv_nsec / 1000LL + us;
    do {
        clock_gettime(CLOCK_MONOTONIC, &now);
    } while ((long long)now.tv_sec * 1000000LL + now.tv_nsec / 1000LL < deadline);
}

static int request_line(const char *chip_path, int line)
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
    req.flags = GPIOHANDLE_REQUEST_INPUT;
    snprintf(req.consumer_label, sizeof(req.consumer_label), "ds18b20");

    if (ioctl(chip, GPIO_GET_LINEHANDLE_IOCTL, &req) < 0) {
        perror("request gpio line");
        close(chip);
        return -1;
    }

    close(chip);
    return req.fd;
}

static int line_input(int fd)
{
    struct gpiohandle_config cfg;

    memset(&cfg, 0, sizeof(cfg));
    cfg.flags = GPIOHANDLE_REQUEST_INPUT;
    return ioctl(fd, GPIOHANDLE_SET_CONFIG_IOCTL, &cfg);
}

static int line_low(int fd)
{
    struct gpiohandle_config cfg;
    struct gpiohandle_data data;

    memset(&cfg, 0, sizeof(cfg));
    cfg.flags = GPIOHANDLE_REQUEST_OUTPUT;
    cfg.default_values[0] = 0;
    if (ioctl(fd, GPIOHANDLE_SET_CONFIG_IOCTL, &cfg) < 0)
        return -1;

    memset(&data, 0, sizeof(data));
    data.values[0] = 0;
    return ioctl(fd, GPIOHANDLE_SET_LINE_VALUES_IOCTL, &data);
}

static int line_read(int fd)
{
    struct gpiohandle_data data;

    memset(&data, 0, sizeof(data));
    if (ioctl(fd, GPIOHANDLE_GET_LINE_VALUES_IOCTL, &data) < 0)
        return -1;
    return data.values[0] ? 1 : 0;
}

static int ow_reset(int fd)
{
    int presence;

    if (line_low(fd) < 0)
        return -1;
    delay_us(480);
    if (line_input(fd) < 0)
        return -1;
    delay_us(70);
    presence = line_read(fd);
    delay_us(410);

    if (presence < 0)
        return -1;
    return presence == 0 ? 0 : -2;
}

static int ow_write_bit(int fd, int bit)
{
    if (line_low(fd) < 0)
        return -1;

    if (bit) {
        delay_us(1);
        if (line_input(fd) < 0)
            return -1;
        delay_us(70);
    } else {
        delay_us(60);
        if (line_input(fd) < 0)
            return -1;
        delay_us(10);
    }

    return 0;
}

static int ow_read_bit(int fd)
{
    int value;

    if (line_low(fd) < 0)
        return -1;
    delay_us(1);
    if (line_input(fd) < 0)
        return -1;
    delay_us(1);
    value = line_read(fd);
    delay_us(65);

    return value;
}

static int ow_write_byte(int fd, uint8_t value)
{
    for (int i = 0; i < 8; ++i) {
        if (ow_write_bit(fd, (value >> i) & 1) < 0)
            return -1;
    }
    return 0;
}

static int ow_read_byte(int fd, uint8_t *value)
{
    uint8_t data = 0;

    for (int i = 0; i < 8; ++i) {
        int bit = ow_read_bit(fd);
        if (bit < 0)
            return -1;
        data |= (uint8_t)(bit << i);
    }

    *value = data;
    return 0;
}

static uint8_t crc8_dallas(const uint8_t *data, size_t len)
{
    uint8_t crc = 0;

    for (size_t i = 0; i < len; ++i) {
        uint8_t in = data[i];
        for (int b = 0; b < 8; ++b) {
            uint8_t mix = (crc ^ in) & 0x01;
            crc >>= 1;
            if (mix)
                crc ^= 0x8c;
            in >>= 1;
        }
    }

    return crc;
}

static int ds18b20_read_temp(int fd, double *temp_c)
{
    uint8_t scratchpad[9];
    int16_t raw;

    int ret = ow_reset(fd);
    if (ret < 0)
        return ret;
    if (ow_write_byte(fd, 0xcc) < 0 || ow_write_byte(fd, 0x44) < 0)
        return -1;

    usleep(750000);

    ret = ow_reset(fd);
    if (ret < 0)
        return ret;
    if (ow_write_byte(fd, 0xcc) < 0 || ow_write_byte(fd, 0xbe) < 0)
        return -1;

    for (int i = 0; i < 9; ++i) {
        if (ow_read_byte(fd, &scratchpad[i]) < 0)
            return -1;
    }

    if (crc8_dallas(scratchpad, 8) != scratchpad[8])
        return -3;

    raw = (int16_t)((scratchpad[1] << 8) | scratchpad[0]);
    *temp_c = raw / 16.0;
    return 0;
}

static int ds18b20_read_temp_retry(int fd, double *temp_c, int *last_ret)
{
    int ret = -1;

    for (int i = 0; i < READ_RETRIES; ++i) {
        ret = ds18b20_read_temp(fd, temp_c);
        if (ret == 0) {
            if (last_ret)
                *last_ret = 0;
            return 0;
        }
        usleep(120000);
    }

    if (last_ret)
        *last_ret = ret;
    return ret;
}

static void prefer_realtime(void)
{
    struct sched_param sp;

    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = 70;
    sched_setscheduler(0, SCHED_FIFO, &sp);
    mlockall(MCL_CURRENT | MCL_FUTURE);
}

int main(int argc, char **argv)
{
    const char *chip = argc > 1 ? argv[1] : env_str("DS18B20_CHIP", DEFAULT_CHIP);
    int line = argc > 2 ? atoi(argv[2]) : env_int("DS18B20_LINE", DEFAULT_LINE);
    int fd;

    printf("DS18B20 data=%s:%d\n", chip, line);
    printf("Wiring: VCC->3V3, GND->GND, DQ->selected GPIO, 4.7K pull-up to 3V3\n");
    prefer_realtime();

    fd = request_line(chip, line);
    if (fd < 0)
        return 1;

    line_input(fd);
    printf("idle level: %d\n", line_read(fd));
    for (int i = 0; i < 10; ++i) {
        double temp_c = 0.0;
        int last_ret = 0;
        int ret = ds18b20_read_temp_retry(fd, &temp_c, &last_ret);

        if (ret == 0)
            printf("temperature: %.2f C\n", temp_c);
        else if (last_ret == -2)
            printf("failed after retries: no presence pulse\n");
        else if (last_ret == -3)
            printf("failed after retries: crc/timing noise\n");
        else
            printf("failed after retries: %s\n", strerror(errno));
        sleep(1);
    }

    line_input(fd);
    close(fd);
    return 0;
}
