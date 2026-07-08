#ifndef MPU6050_H
#define MPU6050_H

/*
 * MPU6050 六轴 IMU 驱动。
 * 通过 I2C 读取加速度、角速度和芯片温度。
 */

#define MPU6050_DEFAULT_DEV "/dev/i2c-0"
#define MPU6050_DEFAULT_ADDR 0x68

struct mpu6050 {
    int fd;
    int addr;
};

struct mpu6050_sample {
    double ax_g;      /* X 轴加速度，单位 g */
    double ay_g;      /* Y 轴加速度，单位 g */
    double az_g;      /* Z 轴加速度，单位 g */
    double gx_dps;    /* X 轴角速度，单位 deg/s */
    double gy_dps;    /* Y 轴角速度，单位 deg/s */
    double gz_dps;    /* Z 轴角速度，单位 deg/s */
    double temp_c;    /* 芯片温度，单位摄氏度 */
};

/*
 * 打开 MPU6050 并初始化。
 * 成功返回 0，失败返回 -1（I2C 错误或 WHO_AM_I 校验失败）。
 */
int mpu6050_open(struct mpu6050 *mpu, const char *dev, int addr);

/* 关闭 MPU6050 并释放 I2C 资源。 */
void mpu6050_close(struct mpu6050 *mpu);

/*
 * 读取 MPU6050 传感器数据。
 * 成功返回 0，失败返回 -1（I2C 错误或全零样本）。
 */
int mpu6050_read(struct mpu6050 *mpu, struct mpu6050_sample *sample);

#endif
