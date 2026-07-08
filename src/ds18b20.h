#ifndef DS18B20_H
#define DS18B20_H

/*
 * DS18B20 温度传感器驱动。
 * 通过 GPIO 字符设备实现 1-Wire 协议，对微秒级时序敏感。
 */

/* 默认接线：P14-33 对应 GPIO1_A0 */
#define DS18B20_DEFAULT_CHIP "/dev/gpiochip1"
#define DS18B20_DEFAULT_LINE 0

struct ds18b20 {
    int fd;
    char chip[64];
    int line;
};

/*
 * 打开 DS18B20 传感器。
 * 成功返回 0，失败返回 -1（GPIO 申请失败或权限不足）。
 */
int ds18b20_open(struct ds18b20 *sensor, const char *chip_path, int line);

/* 关闭传感器并释放 GPIO 资源。 */
void ds18b20_close(struct ds18b20 *sensor);

/*
 * 读取 DS18B20 温度值。
 * 成功返回 0，并通过 temp_c 输出摄氏温度。
 * 失败返回负数：-ENODEV 设备未打开，-1 无响应，-3 CRC 校验失败。
 */
int ds18b20_read_temperature(struct ds18b20 *sensor, double *temp_c);

#endif
