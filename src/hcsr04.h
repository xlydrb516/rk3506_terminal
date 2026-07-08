#ifndef HCSR04_H
#define HCSR04_H

/*
 * HC-SR04 超声波测距模块。
 * 通过 GPIO 字符设备产生 TRIG 脉冲，并测量 ECHO 高电平宽度。
 */

/* 默认接线：TRIG=P9-29 (GPIO3_B4), ECHO=P9-31 (GPIO3_B3) */
#define HCSR04_DEFAULT_TRIG_CHIP "/dev/gpiochip3"
#define HCSR04_DEFAULT_ECHO_CHIP "/dev/gpiochip3"
#define HCSR04_DEFAULT_TRIG_LINE 12
#define HCSR04_DEFAULT_ECHO_LINE 11

struct hcsr04 {
    int trig_fd;
    int echo_fd;
};

/*
 * 打开 HC-SR04 传感器。
 * 成功返回 0，失败返回 -1（GPIO 申请失败或权限不足）。
 */
int hcsr04_open(struct hcsr04 *sensor, const char *trig_chip, int trig_line,
                const char *echo_chip, int echo_line);

/* 关闭传感器并释放 GPIO 资源。 */
void hcsr04_close(struct hcsr04 *sensor);

/*
 * 测量前方距离，单位为厘米。
 * 成功返回 0，并通过 distance_cm 输出距离值。
 * 失败返回 -1（GPIO 错误），-2（ECHO 上升沿超时），-3（ECHO 下降沿超时）。
 */
int hcsr04_measure_cm(struct hcsr04 *sensor, double *distance_cm);

#endif
