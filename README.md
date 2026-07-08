# 基于 RK3506B 的智能交互终端

本项目基于 ELF-RK3506 嵌入式开发板和 Buildroot Linux 6.1.99+ 环境，实现了一套面向小型设备安全监测与人机交互场景的智能交互终端。

系统通过温度、距离、姿态、按键等多源状态采集，完成异常判断、OLED 本地显示、Web 控制台展示、LED/蜂鸣器报警、舵机联动和事件记录，形成“感知 - 判断 - 显示 - 控制 - 记录”的完整闭环。

项目特点是尽量采用纯用户态 C 程序实现，不依赖完整 RK SDK，不修改内核与设备树，在开发板已有 Linux 设备节点基础上完成 I2C、GPIO、Socket 和文件接口的综合应用。

## 功能概览

- XL9535 扩展 IO：三路 LED、三路按键、蜂鸣器
- SSD1306 OLED：本地状态显示
- DS18B20：环境温度采集
- HC-SR04：前方距离检测
- MPU6050：姿态与运动状态检测
- 舵机：模拟保护机构或执行机构动作
- Web 控制台：浏览器查看状态、控制 LED/蜂鸣器/舵机/模式
- JSON API：提供板端状态查询和控制接口
- 自动安全联动：异常触发声光报警和舵机动作，恢复后自动复位
- 事件日志：记录模式切换、报警触发、外设状态和执行器动作
- 独立测试工具：用于单独验证超声波、舵机、MPU6050、DS18B20

## 系统业务逻辑

系统不是单独展示外设，而是围绕设备安全监测建立统一状态判断：

1. 采集温度、距离、姿态、运动和按键状态。
2. 将数据汇入 `app_state` 统一状态结构。
3. 根据预设阈值判断当前安全状态。
4. 通过 OLED 和 Web 页面显示当前状态。
5. 在自动模式下触发 LED、蜂鸣器和舵机联动。
6. 将关键事件写入日志，便于演示和追踪。

自动模式下的主要判断规则：

| 条件 | 状态 | 联动动作 |
|---|---|---|
| 距离有效且 `< 8 cm` | `DANGER / near_object` | 报警，舵机转到 180 度 |
| 温度有效且 `>= 40 C` | `DANGER / high_temperature` | 报警，舵机转到 180 度 |
| 温度有效且 `>= 35 C` | `WARN / temperature_warning` | 报警，舵机转到 180 度 |
| 设备倾斜 | `WARN / device_tilt` | 报警，舵机转到 180 度 |
| 异常运动 | `WARN / abnormal_motion` | 报警，舵机转到 180 度 |
| 故障解除 | `NORMAL / normal` | 清除自动报警，舵机回到 90 度 |

姿态判断阈值：

- 倾斜异常：`|az| < 0.85` 或 `|ax| > 0.35` 或 `|ay| > 0.35`
- 运动异常：任一轴角速度绝对值 `> 80 deg/s`

## 硬件连接

### 开发板与系统环境

| 项目 | 说明 |
|---|---|
| 主控平台 | ELF-RK3506 / RK3506B |
| 操作系统 | Buildroot Linux 6.1.99+ |
| CPU 架构 | ARMv7 |
| 默认板端 IP | `192.168.66.3` |
| Web 端口 | `8080` |
| 程序目录 | `/userdata/rk3506_terminal` |

### XL9535 扩展板

XL9535 通过 I2C0 接入：

| 功能 | XL9535 位 | 有效电平 |
|---|---:|---|
| LED1 | P0_0 | 低电平点亮 |
| LED2 | P0_1 | 低电平点亮 |
| LED3 | P0_2 | 低电平点亮 |
| KEY1 | P0_3 | 低电平按下 |
| KEY2 | P0_4 | 低电平按下 |
| KEY3 | P0_5 | 低电平按下 |
| 蜂鸣器 | P0_6 | 高电平响 |

默认设备：

```text
/dev/i2c-0, address 0x21
```

按键实测值：

```text
默认 P0 = 0xbf
KEY1   = 0xb7
KEY2   = 0xaf
KEY3   = 0x9f
```

### 其他外设映射

| 模块 | 连接 | Linux 访问对象 | 作用 |
|---|---|---|---|
| OLED | I2C2, `0x3c` | `/dev/i2c-2` | 128x64 本地显示 |
| MPU6050 | I2C0, `0x68` | `/dev/i2c-0` | 加速度、角速度、芯片温度 |
| DS18B20 | P14-33, GPIO1_A0 | `/dev/gpiochip1` line `0` | 环境温度 |
| HC-SR04 TRIG | P9-29, GPIO3_B4 | `/dev/gpiochip3` line `12` | 触发测距 |
| HC-SR04 ECHO | P9-31, GPIO3_B3 | `/dev/gpiochip3` line `11` | 回波测量 |
| 舵机信号 | P14-4, GPIO1_D2 | `/dev/gpiochip1` line `26` | 软件 PWM 控制 |

舵机接线：

```text
棕/黑线 -> P14-36 GND
红线    -> P14-40 5V
黄/橙线 -> P14-4 GPIO1_D2
```

DS18B20 接线：

```text
P14-39 -> GND
P14-37 -> 3V3
P14-35 -> GND
P14-33 -> DQ
```

## 软件结构

```text
.
├── Makefile
├── README.md
├── docs                        # 技术文档
├── media                       # 演示视频
├── scripts
│   ├── deploy.sh
│   └── package.sh
├── src
│   ├── main.c
│   ├── web.c / web.h
│   ├── xl9535.c / xl9535.h
│   ├── oled_ssd1306.c / oled_ssd1306.h
│   ├── ds18b20.c / ds18b20.h
│   ├── hcsr04.c / hcsr04.h
│   ├── mpu6050.c / mpu6050.h
│   └── servo.c / servo.h
└── tools
    ├── hcsr04_test.c
    ├── servo_test.c
    ├── mpu6050_test.c
    └── ds18b20_test.c
```

核心模块说明：

| 文件 | 作用 |
|---|---|
| `src/main.c` | 主循环、按键处理、传感器调度、安全规则、OLED 刷新、报警和演示逻辑 |
| `src/web.c` | 嵌入式 HTTP 服务、Web 页面、JSON API、配置和事件日志 |
| `src/xl9535.c` | 扩展板 LED、按键、蜂鸣器访问 |
| `src/oled_ssd1306.c` | SSD1306 OLED 初始化与文本显示 |
| `src/ds18b20.c` | 用户态 1-Wire 温度读取、CRC 校验和重试 |
| `src/hcsr04.c` | 超声波 TRIG/ECHO 测距 |
| `src/mpu6050.c` | MPU6050 初始化、WHO_AM_I 校验和数据读取 |
| `src/servo.c` | 用户态软件 PWM 舵机控制 |

## 编译

默认使用工程同级目录下的 ARM Buildroot 工具链：

```text
../rk3506_toolchain/3506-toolchain/host/bin/arm-buildroot-linux-gnueabihf-gcc
```

在 Ubuntu 开发机执行：

```sh
cd rk3506_terminal
make clean
make
```

如工具链位于其他目录，可通过环境变量指定：

```sh
RK3506_TOOLCHAIN=/path/to/3506-toolchain/host/bin make clean all
```

编译单个测试工具：

```sh
make hcsr04_test
make servo_test
make mpu6050_test
make ds18b20_test
```

## 部署

一键部署到开发板：

```sh
cd rk3506_terminal
BOARD_IP=192.168.66.3 ./scripts/deploy.sh
```

脚本会完成：

1. 清理并重新编译主程序。
2. 停止板端旧服务。
3. 复制程序到 `/userdata/rk3506_terminal/`。
4. 设置执行权限。
5. 重新启动服务。

部署完成后访问：

```text
http://192.168.66.3:8080/
```

## 板端运行

手动运行：

```sh
cd /userdata/rk3506_terminal
chmod +x rk3506_terminal
./rk3506_terminal
```

通过启动脚本运行：

```sh
/etc/init.d/S99rk3506-terminal start
/etc/init.d/S99rk3506-terminal stop
/etc/init.d/S99rk3506-terminal restart
```

查看日志：

```sh
tail -f /userdata/rk3506_terminal/rk3506_terminal.log
tail -f /userdata/rk3506_terminal/events.log
```

运行时文件：

| 文件 | 说明 |
|---|---|
| `/userdata/rk3506_terminal/config.txt` | 保存自动模式和 LED 状态 |
| `/userdata/rk3506_terminal/events.log` | 保存事件日志 |
| `/userdata/rk3506_terminal/rk3506_terminal.log` | 保存程序标准输出 |

## Web API

状态查询：

```sh
wget -q -O - http://192.168.66.3:8080/api/status
```

常用控制接口：

| 接口 | 说明 |
|---|---|
| `GET /api/status` | 获取完整系统状态 |
| `GET /api/led?led=1&on=1` | 打开 LED1 |
| `GET /api/led?led=1&on=0` | 关闭 LED1 |
| `GET /api/buzzer` | 蜂鸣器响 300 ms |
| `GET /api/alarm?on=1` | 触发报警 |
| `GET /api/alarm?on=0` | 清除报警 |
| `GET /api/demo` | 启动演示自检 |
| `GET /api/servo?angle=90` | 舵机转到指定角度 |
| `GET /api/mode?auto=1` | 切换自动模式 |
| `GET /api/mode?auto=0` | 切换手动模式 |

统一命令接口示例：

```text
/api/command?name=led1_on
/api/command?name=led1_off
/api/command?name=buzzer
/api/command?name=alarm
/api/command?name=clear_alarm
/api/command?name=all_on
/api/command?name=all_off
/api/command?name=auto_mode
/api/command?name=manual_mode
/api/command?name=servo_0
/api/command?name=servo_90
/api/command?name=servo_180
```

`/api/status` 中的关键字段：

| 字段 | 说明 |
|---|---|
| `safety_status` | 当前安全状态，如 `NORMAL`、`WARN`、`DANGER`、`ALARM` |
| `safety_reason` | 状态原因，如 `near_object`、`device_tilt` |
| `env_temp_valid` / `env_temp_c` | DS18B20 温度状态和数值 |
| `distance_valid` / `distance_cm` | HC-SR04 距离状态和数值 |
| `mpu_valid` | MPU6050 是否在线 |
| `accel_x_g` / `accel_y_g` / `accel_z_g` | 三轴加速度 |
| `gyro_x_dps` / `gyro_y_dps` / `gyro_z_dps` | 三轴角速度 |
| `tilt_alert` | 倾斜告警 |
| `motion_alert` | 运动异常告警 |
| `servo_online` | 舵机是否在线 |
| `servo_angle` / `servo_target_angle` | 当前角度和目标角度 |
| `uptime_sec` | 程序运行时间 |
| `mem_available_kb` | 可用内存 |
| `cpu_temp_milli_c` | CPU 温度，单位为毫摄氏度 |

## 按键功能

| 按键 | 功能 |
|---|---|
| KEY1 | 切换自动/手动模式 |
| KEY2 | 蜂鸣器响 300 ms |
| KEY3 | 手动触发或清除报警 |

## 独立测试工具

这些工具用于在整合前单独验证外设。

### HC-SR04

```sh
make hcsr04_test
scp hcsr04_test root@192.168.66.3:/tmp/
ssh root@192.168.66.3 'chmod +x /tmp/hcsr04_test && /tmp/hcsr04_test'
```

### 舵机

```sh
make servo_test
scp servo_test root@192.168.66.3:/tmp/
ssh root@192.168.66.3 'chmod +x /tmp/servo_test && /tmp/servo_test 90'
```

### MPU6050

```sh
make mpu6050_test
scp mpu6050_test root@192.168.66.3:/tmp/
ssh root@192.168.66.3 'chmod +x /tmp/mpu6050_test && /tmp/mpu6050_test'
```

### DS18B20

主程序集成映射为 `/dev/gpiochip1 line 0`。测试时建议显式指定：

```sh
make ds18b20_test
scp ds18b20_test root@192.168.66.3:/tmp/
ssh root@192.168.66.3 'chmod +x /tmp/ds18b20_test && /tmp/ds18b20_test /dev/gpiochip1 0'
```

## 演示视频

百度网盘：https://pan.baidu.com/s/1vZ-lrMg2C2wFyYgRmKEnDg?pwd=1234

提取码：1234

## 技术文档

详见 `docs/` 目录。
