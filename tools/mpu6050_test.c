#include <errno.h>
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define DEFAULT_MPU_DEV "/dev/i2c-0"
#define DEFAULT_MPU_ADDR 0x68

#define REG_PWR_MGMT_1 0x6b
#define REG_SMPLRT_DIV 0x19
#define REG_CONFIG 0x1a
#define REG_GYRO_CONFIG 0x1b
#define REG_ACCEL_CONFIG 0x1c
#define REG_ACCEL_XOUT_H 0x3b
#define REG_WHO_AM_I 0x75

static const char *env_str(const char *name, const char *fallback)
{
    const char *value = getenv(name);
    return value && value[0] ? value : fallback;
}

static int env_int(const char *name, int fallback)
{
    const char *value = getenv(name);
    return value && value[0] ? (int)strtol(value, NULL, 0) : fallback;
}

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

static int init_mpu6050(int fd)
{
    if (write_reg(fd, REG_PWR_MGMT_1, 0x00) < 0)
        return -1;
    usleep(100000);
    if (write_reg(fd, REG_SMPLRT_DIV, 0x07) < 0)
        return -1;
    if (write_reg(fd, REG_CONFIG, 0x03) < 0)
        return -1;
    if (write_reg(fd, REG_GYRO_CONFIG, 0x00) < 0)
        return -1;
    if (write_reg(fd, REG_ACCEL_CONFIG, 0x00) < 0)
        return -1;
    return 0;
}

int main(void)
{
    const char *dev = env_str("MPU_DEV", DEFAULT_MPU_DEV);
    int addr = env_int("MPU_ADDR", DEFAULT_MPU_ADDR);
    int fd;
    uint8_t who = 0;

    printf("MPU6050 %s addr=0x%02x\n", dev, addr);

    fd = open(dev, O_RDWR);
    if (fd < 0) {
        perror("open i2c");
        return 1;
    }

    if (ioctl(fd, I2C_SLAVE, addr) < 0) {
        perror("I2C_SLAVE");
        close(fd);
        return 1;
    }

    if (read_regs(fd, REG_WHO_AM_I, &who, 1) < 0) {
        perror("read WHO_AM_I");
        close(fd);
        return 1;
    }

    printf("WHO_AM_I=0x%02x\n", who);

    if (init_mpu6050(fd) < 0) {
        perror("init mpu6050");
        close(fd);
        return 1;
    }

    for (int i = 0; i < 30; ++i) {
        uint8_t data[14];
        int16_t ax, ay, az, temp, gx, gy, gz;

        if (read_regs(fd, REG_ACCEL_XOUT_H, data, sizeof(data)) < 0) {
            perror("read data");
            printf("try re-init MPU6050...\n");
            init_mpu6050(fd);
            usleep(300000);
            continue;
        }

        ax = be16(&data[0]);
        ay = be16(&data[2]);
        az = be16(&data[4]);
        temp = be16(&data[6]);
        gx = be16(&data[8]);
        gy = be16(&data[10]);
        gz = be16(&data[12]);

        if (ax == 0 && ay == 0 && az == 0 && gx == 0 && gy == 0 && gz == 0) {
            printf("invalid all-zero sample, try re-init MPU6050...\n");
            init_mpu6050(fd);
            usleep(300000);
            continue;
        }

        printf("accel[g] x=% .2f y=% .2f z=% .2f  gyro[dps] x=% .1f y=% .1f z=% .1f  temp=%.1fC\n",
               ax / 16384.0, ay / 16384.0, az / 16384.0,
               gx / 131.0, gy / 131.0, gz / 131.0,
               temp / 340.0 + 36.53);
        usleep(200000);
    }

    close(fd);
    return 0;
}
