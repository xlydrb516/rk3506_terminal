#include "ds18b20.h"

/*
 * DS18B20 1-Wire 温度传感器驱动。
 * 使用 GPIO 字符设备实现位操作，对微秒级时序敏感。
 * 读取失败时通过 CRC 校验和重试机制过滤无效样本。
 */

#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

/* 读取失败时最多重试 5 次，过滤偶发时序异常 */
#define READ_RETRIES 5

/* 忙等待微秒延时，使用 CLOCK_MONOTONIC 避免系统时间跳变影响 */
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

/*
 * 尝试提升为实时调度，减少 1-Wire 时序抖动。
 * 用户态程序无法保证严格时序，但可以降低被调度打断的概率。
 */
static void prefer_realtime(void)
{
    struct sched_param sp;

    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = 70;
    sched_setscheduler(0, SCHED_FIFO, &sp);
    mlockall(MCL_CURRENT | MCL_FUTURE);
}

/* 申请 GPIO 线路，初始为输入模式，用于 1-Wire 通信 */
static int request_line(const char *chip_path, int line)
{
    int chip = open(chip_path, O_RDONLY);
    struct gpiohandle_request req;

    if (chip < 0)
        return -1;

    memset(&req, 0, sizeof(req));
    req.lineoffsets[0] = (uint32_t)line;
    req.lines = 1;
    req.flags = GPIOHANDLE_REQUEST_INPUT;
    snprintf(req.consumer_label, sizeof(req.consumer_label), "ds18b20");

    if (ioctl(chip, GPIO_GET_LINEHANDLE_IOCTL, &req) < 0) {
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

/*
 * 1-Wire 复位时序：主机拉低 480us，释放后等待 70us 采样存在脉冲。
 * 返回 0 表示设备存在，-2 表示无设备应答。
 */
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

/*
 * 单次读取 DS18B20 温度。
 * 0xCC = 跳过 ROM（单设备总线），0x44 = 启动温度转换，0xBE = 读暂存器。
 * 转换需要 750ms（12 位精度），完成后读取 9 字节并校验 CRC。
 */
static int read_once(int fd, double *temp_c)
{
    uint8_t scratchpad[9];
    int16_t raw;
    int ret;

    ret = ow_reset(fd);
    if (ret < 0)
        return ret;
    if (ow_write_byte(fd, 0xcc) < 0 || ow_write_byte(fd, 0x44) < 0)
        return -1;

    /* 等待 12 位温度转换完成 */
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

    /* CRC 校验失败说明传输受干扰，丢弃本次数据 */
    if (crc8_dallas(scratchpad, 8) != scratchpad[8])
        return -3;

    raw = (int16_t)((scratchpad[1] << 8) | scratchpad[0]);
    *temp_c = raw / 16.0;
    return 0;
}

int ds18b20_open(struct ds18b20 *sensor, const char *chip_path, int line)
{
    if (!sensor || !chip_path)
        return -1;

    memset(sensor, 0, sizeof(*sensor));
    sensor->fd = -1;
    snprintf(sensor->chip, sizeof(sensor->chip), "%s", chip_path);
    sensor->line = line;

    /* 尝试提升为实时调度，减少 1-Wire 时序抖动 */
    prefer_realtime();

    sensor->fd = request_line(chip_path, line);
    if (sensor->fd < 0)
        return -1;

    line_input(sensor->fd);
    return 0;
}

void ds18b20_close(struct ds18b20 *sensor)
{
    if (!sensor)
        return;
    if (sensor->fd >= 0) {
        line_input(sensor->fd);
        close(sensor->fd);
    }
    sensor->fd = -1;
}

int ds18b20_read_temperature(struct ds18b20 *sensor, double *temp_c)
{
    int ret = -ENODEV;

    if (!sensor || sensor->fd < 0 || !temp_c)
        return -ENODEV;

    /* 重试读取，过滤偶发时序失败和 CRC 错误 */
    for (int i = 0; i < READ_RETRIES; ++i) {
        ret = read_once(sensor->fd, temp_c);
        if (ret == 0)
            return 0;
        usleep(120000);
    }

    return ret;
}
