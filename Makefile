RK3506_TOOLCHAIN ?= $(CURDIR)/../rk3506_toolchain/3506-toolchain/host/bin
ifneq ("$(wildcard $(RK3506_TOOLCHAIN)/arm-buildroot-linux-gnueabihf-gcc)","")
CC := $(RK3506_TOOLCHAIN)/arm-buildroot-linux-gnueabihf-gcc
else
CC := arm-linux-gnueabihf-gcc
endif
CFLAGS ?= -Wall -Wextra -O2

TARGET := rk3506_terminal
HCSR04_TEST := hcsr04_test
SERVO_TEST := servo_test
MPU6050_TEST := mpu6050_test
DS18B20_TEST := ds18b20_test
SRCS := src/main.c src/web.c src/xl9535.c src/oled_ssd1306.c src/ds18b20.c src/hcsr04.c src/mpu6050.c src/servo.c
OBJS := $(SRCS:.c=.o)

.PHONY: all clean deploy hcsr04_test servo_test mpu6050_test ds18b20_test

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^

hcsr04_test: tools/hcsr04_test.c
	$(CC) $(CFLAGS) -o $(HCSR04_TEST) $<

servo_test: tools/servo_test.c
	$(CC) $(CFLAGS) -o $(SERVO_TEST) $<

mpu6050_test: tools/mpu6050_test.c
	$(CC) $(CFLAGS) -o $(MPU6050_TEST) $<

ds18b20_test: tools/ds18b20_test.c
	$(CC) $(CFLAGS) -o $(DS18B20_TEST) $<

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -f src/*.o $(TARGET) $(HCSR04_TEST) $(SERVO_TEST) $(MPU6050_TEST) $(DS18B20_TEST)

deploy: $(TARGET)
	scp $(TARGET) root@$${BOARD_IP:-192.168.66.3}:/tmp/
