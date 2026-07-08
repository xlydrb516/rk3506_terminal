#ifndef SERVO_H
#define SERVO_H

/*
 * 舵机控制驱动。
 * 使用用户态软件 PWM 控制 SG90 舵机，受 Linux 调度影响可能有轻微抖动。
 */

/* 默认接线：P14-4 对应 GPIO1_D2 */
#define SERVO_DEFAULT_CHIP "/dev/gpiochip1"
#define SERVO_DEFAULT_LINE 26

struct servo {
    int fd;
    int angle;    /* 当前角度，0-180 度 */
};

/*
 * 打开舵机。
 * 成功返回 0，失败返回 -1（GPIO 申请失败或权限不足）。
 */
int servo_open(struct servo *servo, const char *chip_path, int line);

/* 关闭舵机并释放 GPIO 资源。 */
void servo_close(struct servo *servo);

/*
 * 移动舵机到指定角度。
 * angle: 目标角度，0-180 度。
 * hold_ms: 保持时间，毫秒，确保舵机有足够时间转动到位。
 * 成功返回 0，失败返回 -1。
 */
int servo_move_to(struct servo *servo, int angle, int hold_ms);

#endif
