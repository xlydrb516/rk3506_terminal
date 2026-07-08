#include "mpu6050.h"

/*
 * MPU6050 六轴 IMU 驱动。
 * 通过 I2C 读取加速度、角速度和芯片温度。
 */

#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <stdint.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* MPU6050 寄存器地址 */
#define REG_PWR_MGMT_1 0x6b      /* 电源管理，写 0x00 唤醒 */
#define REG_SMPLRT_DIV 0x19      /* 采样率分频器 */
#define REG_CONFIG 0x1a          /* 低通滤波器配置 */
#define REG_GYRO_CONFIG 0x1b     /* 陀螺仪量程配置 */
#define REG_ACCEL_CONFIG 0x1c    /* 加速度计量程配置 */
#define REG_ACCEL_XOUT_H 0x3b    /* 加速度计数据起始地址（14 字节连续读取） */
#define REG_WHO_AM_I 0x75        /* 设备 ID，应返回 0x68 */

static int write_reg(int fd, uint8_t reg, uint8_t value)
{
    uint8_t buf[2] = {reg, value};
    return write(fd, buf, sizeof(buf)) == (ssize_t)sizeof(buf) ? 0 : -1;
}

static int read_regs(int fd, uint8_t reg, uint8_t *buf, size_t len)
{
    if (write(fd, &reg, 1) != 1)
        return -1;
    return read(fd, buf, len) == (ssize_t)len ? 0 : -1;
}

static int16_t be16(const uint8_t *p)
{
    return (int16_t)((p[0] << 8) | p[1]);
}

/* 初始化 MPU6050：唤醒、设置采样率 1kHz、滤波器、量程 */
static int init_mpu6050(int fd)
{
    /* 写 0x00 唤醒 MPU6050（默认睡眠模式） */
    if (write_reg(fd, REG_PWR_MGMT_1, 0x00) < 0)
        return -1;
    usleep(100000);

    /* 采样率分频 8，实际采样率 1kHz */
    if (write_reg(fd, REG_SMPLRT_DIV, 0x07) < 0)
        return -1;

    /* 低通滤波器约 44Hz */
    if (write_reg(fd, REG_CONFIG, 0x03) < 0)
        return -1;

    /* 陀螺仪量程 ±250deg/s */
    if (write_reg(fd, REG_GYRO_CONFIG, 0x00) < 0)
        return -1;

    /* 加速度计量程 ±2g */
    if (write_reg(fd, REG_ACCEL_CONFIG, 0x00) < 0)
        return -1;

    return 0;
}

int mpu6050_open(struct mpu6050 *mpu, const char *dev, int addr)
{
    uint8_t who = 0;

    if (!mpu || !dev)
        return -1;

    memset(mpu, 0, sizeof(*mpu));
    mpu->fd = -1;
    mpu->addr = addr;

    mpu->fd = open(dev, O_RDWR);
    if (mpu->fd < 0)
        return -1;

    if (ioctl(mpu->fd, I2C_SLAVE, addr) < 0) {
        mpu6050_close(mpu);
        return -1;
    }

    /* WHO_AM_I 校验：确认设备确实是 MPU6050（ID=0x68） */
    if (read_regs(mpu->fd, REG_WHO_AM_I, &who, 1) < 0 || who != 0x68) {
        mpu6050_close(mpu);
        return -1;
    }

    if (init_mpu6050(mpu->fd) < 0) {
        mpu6050_close(mpu);
        return -1;
    }

    return 0;
}

void mpu6050_close(struct mpu6050 *mpu)
{
    if (!mpu)
        return;
    if (mpu->fd >= 0)
        close(mpu->fd);
    mpu->fd = -1;
}

int mpu6050_read(struct mpu6050 *mpu, struct mpu6050_sample *sample)
{
    uint8_t data[14];
    int16_t ax, ay, az, temp, gx, gy, gz;

    if (!mpu || mpu->fd < 0 || !sample)
        return -1;

    /* 连续读取 14 字节：加速度(6) + 温度(2) + 陀螺仪(6) */
    if (read_regs(mpu->fd, REG_ACCEL_XOUT_H, data, sizeof(data)) < 0) {
        init_mpu6050(mpu->fd);
        return -1;
    }

    ax = be16(&data[0]);
    ay = be16(&data[2]);
    az = be16(&data[4]);
    temp = be16(&data[6]);
    gx = be16(&data[8]);
    gy = be16(&data[10]);
    gz = be16(&data[12]);

    /* 全零样本通常表示 I2C 读取异常，重新初始化后返回失败 */
    if (ax == 0 && ay == 0 && az == 0 && gx == 0 && gy == 0 && gz == 0) {
        init_mpu6050(mpu->fd);
        return -1;
    }

    /* ±2g 量程：原始值 / 16384 得到 g 值 */
    sample->ax_g = ax / 16384.0;
    sample->ay_g = ay / 16384.0;
    sample->az_g = az / 16384.0;

    /* ±250deg/s 量程：原始值 / 131 得到 deg/s */
    sample->gx_dps = gx / 131.0;
    sample->gy_dps = gy / 131.0;
    sample->gz_dps = gz / 131.0;

    /* 芯片温度公式：T = raw/340 + 36.53 */
    sample->temp_c = temp / 340.0 + 36.53;
    return 0;
}
