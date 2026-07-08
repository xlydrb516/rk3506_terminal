/*
 * RK3506 智能交互终端主程序。
 * 整合所有外设驱动，实现安全监测、自动报警、Web 控制和事件日志。
 */

#include "ds18b20.h"
#include "hcsr04.h"
#include "mpu6050.h"
#include "oled_ssd1306.h"
#include "servo.h"
#include "xl9535.h"
#include "web.h"

#include <arpa/inet.h>
#include <net/if.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static volatile int running = 1;

static void handle_signal(int sig)
{
    (void)sig;
    running = 0;
}

static void beep_for(struct xl9535 *io, useconds_t duration_us)
{
    xl9535_buzzer_set(io, 1);
    usleep(duration_us);
    xl9535_buzzer_set(io, 0);
}

static void web_beep(struct xl9535 *io)
{
    beep_for(io, 300000);
}

static unsigned long now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (unsigned long)tv.tv_sec * 1000UL + (unsigned long)tv.tv_usec / 1000UL;
}

static double absd(double value)
{
    return value < 0.0 ? -value : value;
}

static int env_int(const char *name, int fallback)
{
    const char *value = getenv(name);
    return value && value[0] ? (int)strtol(value, NULL, 0) : fallback;
}

static void restore_outputs(struct xl9535 *io, const struct app_state *state)
{
    xl9535_buzzer_set(io, 0);
    for (int i = 0; i < 3; ++i)
        xl9535_led_set(io, i, state->led[i]);
}

static void trigger_alarm(struct xl9535 *io, struct app_state *state)
{
    (void)io;
    state->alarm_active = 1;
    if (!state->alarm_started_at)
        state->alarm_started_at = (long)time(NULL);
}

/*
 * 安全状态判断逻辑。
 * 根据传感器数据判断安全状态，并在自动模式下触发或清除报警。
 */
static void update_safety_logic(struct xl9535 *io, struct app_state *state)
{
    const char *reason = "normal";
    const char *status = "NORMAL";
    int fault = 0;
    int critical = 0;
    int reason_changed;

    /*
     * 安全规则优先级（从高到低）：
     * 1. 距离 < 8cm：DANGER，近物威胁
     * 2. 温度 >= 40°C：DANGER，高温危险
     * 3. 温度 >= 35°C：WARN，温度预警
     * 4. 设备倾斜：WARN，姿态异常
     * 5. 异常运动：WARN，运动异常
     * 6. 手动报警：ALARM
     */
    if (state->distance_valid && state->distance_cm < 8.0) {
        fault = 1;
        critical = 1;
        reason = "near_object";
    } else if (state->env_temp_valid && state->env_temp_c >= 40.0) {
        fault = 1;
        critical = 1;
        reason = "high_temperature";
    } else if (state->env_temp_valid && state->env_temp_c >= 35.0) {
        fault = 1;
        reason = "temperature_warning";
    } else if (state->mpu_valid && state->tilt_alert) {
        fault = 1;
        reason = "device_tilt";
    } else if (state->mpu_valid && state->motion_alert) {
        fault = 1;
        reason = "abnormal_motion";
    } else if (state->alarm_active) {
        status = "ALARM";
        reason = "manual_alarm";
    }

    if (fault)
        status = critical ? "DANGER" : "WARN";

    reason_changed = strcmp(state->safety_reason, reason) != 0 ||
                     strcmp(state->safety_status, status) != 0;

    snprintf(state->safety_status, sizeof(state->safety_status), "%s", status);
    snprintf(state->safety_reason, sizeof(state->safety_reason), "%s", reason);
    state->safety_fault_active = fault;

    if (reason_changed)
        app_log(state, "safety %s %s", status, reason);

    /* 自动模式下故障触发：报警 + 舵机转到 180 度 */
    if (state->auto_mode && fault && !state->auto_alarm_active) {
        trigger_alarm(io, state);
        state->auto_alarm_active = 1;
        if (state->servo_online) {
            state->servo_target_angle = 180;
            state->servo_move_pending = 1;
        }
        app_log(state, "auto protection %s", reason);
    }
    /* 自动模式下故障清除：停止报警 + 舵机回到 90 度 */
    else if (state->auto_mode && !fault && state->auto_alarm_active) {
        state->auto_alarm_active = 0;
        state->alarm_active = 0;
        state->alarm_phase = 0;
        state->alarm_started_at = 0;
        restore_outputs(io, state);
        if (state->servo_online) {
            state->servo_target_angle = 90;
            state->servo_move_pending = 1;
        }
        app_log(state, "auto protection recovered");
    }
}

/*
 * 报警闪烁服务。
 * 报警超过 10 秒后提高闪烁频率（120ms），增强异常状态提示。
 */
static void service_alarm(struct xl9535 *io, struct app_state *state)
{
    unsigned long t;

    if (!state->alarm_active)
        return;

    t = now_ms();
    long elapsed = state->alarm_started_at ? (long)time(NULL) - state->alarm_started_at : 0;
    unsigned long interval = elapsed >= 10 ? 120 : 250;

    if (state->alarm_last_ms && t - state->alarm_last_ms < interval)
        return;

    state->alarm_last_ms = t;
    state->alarm_phase = !state->alarm_phase;

    if (state->alarm_phase) {
        xl9535_all_leds(io, 1);
        xl9535_buzzer_set(io, 1);
    } else {
        xl9535_buzzer_set(io, 0);
        xl9535_all_leds(io, 0);
    }
}

/*
 * 演示自检服务。
 * 依次点亮 LED、开启蜂鸣器，用于验证外设功能。
 */
static void service_demo(struct xl9535 *io, struct app_state *state)
{
    unsigned long t;

    if (!state->demo_active)
        return;

    t = now_ms();
    if (state->demo_last_ms && t - state->demo_last_ms < 450)
        return;
    state->demo_last_ms = t;

    xl9535_buzzer_set(io, 0);
    xl9535_all_leds(io, 0);

    switch (state->demo_step) {
    case 0: xl9535_led_set(io, XL9535_LED1, 1); break;
    case 1: xl9535_led_set(io, XL9535_LED2, 1); break;
    case 2: xl9535_led_set(io, XL9535_LED3, 1); break;
    case 3: xl9535_all_leds(io, 1); xl9535_buzzer_set(io, 1); break;
    case 4: xl9535_all_leds(io, 0); break;
    case 5: xl9535_buzzer_set(io, 1); break;
    default:
        /* 演示完成，恢复用户设置状态 */
        state->demo_active = 0;
        state->demo_step = 0;
        state->demo_last_ms = 0;
        xl9535_buzzer_set(io, 0);
        for (int i = 0; i < 3; ++i)
            xl9535_led_set(io, i, state->led[i]);
        app_log(state, "demo finished");
        return;
    }

    state->demo_step++;
}

static void get_iface_ip(const char *name, char *out, size_t out_len)
{
    int fd;
    struct ifreq ifr;

    snprintf(out, out_len, "0.0.0.0");
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;

    memset(&ifr, 0, sizeof(ifr));
    snprintf(ifr.ifr_name, sizeof(ifr.ifr_name), "%s", name);
    if (ioctl(fd, SIOCGIFADDR, &ifr) == 0) {
        struct sockaddr_in *sin = (struct sockaddr_in *)&ifr.ifr_addr;
        snprintf(out, out_len, "%s", inet_ntoa(sin->sin_addr));
    }
    close(fd);
}

static const char *alarm_level_text(const struct app_state *state)
{
    long elapsed;

    if (!state->alarm_active)
        return "OFF";

    elapsed = state->alarm_started_at ? (long)time(NULL) - state->alarm_started_at : 0;
    return elapsed >= 10 ? "CRIT" : "WARN";
}

static void refresh_oled(struct oled_ssd1306 *oled, const struct app_state *state)
{
    char line[48];
    char ip[32];
    int keys[3];

    if (oled->fd < 0)
        return;

    if (state->demo_active) {
        oled_clear(oled);
        oled_text(oled, 0, 0, "RK3506 TERMINAL");
        oled_text(oled, 0, 2, "DEMO RUNNING");
        snprintf(line, sizeof(line), "STEP %d", state->demo_step);
        oled_text(oled, 0, 4, line);
        oled_text(oled, 0, 6, "OLED LED BUZZER");
        oled_flush(oled);
        return;
    }

    keys[0] = xl9535_key_pressed(state->keys_p0, XL9535_KEY1);
    keys[1] = xl9535_key_pressed(state->keys_p0, XL9535_KEY2);
    keys[2] = xl9535_key_pressed(state->keys_p0, XL9535_KEY3);
    get_iface_ip("eth0", ip, sizeof(ip));

    oled_clear(oled);
    oled_text(oled, 0, 0, "RK3506 SAFETY");
    snprintf(line, sizeof(line), "IP %s", ip);
    oled_text(oled, 0, 2, line);
    snprintf(line, sizeof(line), "%s %s", state->auto_mode ? "AUTO" : "MANUAL",
             state->safety_status);
    oled_text(oled, 0, 3, line);
    snprintf(line, sizeof(line), "LED %d%d%d KEY %d%d%d",
             state->led[0], state->led[1], state->led[2],
             keys[0], keys[1], keys[2]);
    oled_text(oled, 0, 4, line);
    if (state->distance_valid)
        snprintf(line, sizeof(line), "DIST %.1fCM", state->distance_cm);
    else
        snprintf(line, sizeof(line), "DIST --.-CM");
    oled_text(oled, 0, 5, line);
    if (state->env_temp_valid)
        snprintf(line, sizeof(line), "ENV %.1fC MPU %s", state->env_temp_c,
                 state->mpu_valid ? (state->tilt_alert ? "TILT" : "OK") : "--");
    else
        snprintf(line, sizeof(line), "ENV --.-C MPU %s",
                 state->mpu_valid ? (state->tilt_alert ? "TILT" : "OK") : "--");
    oled_text(oled, 0, 6, line);
    snprintf(line, sizeof(line), "ALM %s SV %d", alarm_level_text(state), state->servo_angle);
    oled_text(oled, 0, 7, line);
    oled_flush(oled);
}

int main(int argc, char **argv)
{
    const char *i2c_dev = argc > 1 ? argv[1] : XL9535_DEFAULT_DEV;
    int i2c_addr = argc > 2 ? (int)strtol(argv[2], NULL, 0) : XL9535_DEFAULT_ADDR;
    const char *oled_dev = getenv("OLED_DEV");
    const char *oled_addr_env = getenv("OLED_ADDR");
    const char *ds18b20_chip = getenv("DS18B20_CHIP");
    const char *ds18b20_line_env = getenv("DS18B20_LINE");
    const char *hcsr04_trig_chip = getenv("HCSR04_TRIG_CHIP");
    const char *hcsr04_echo_chip = getenv("HCSR04_ECHO_CHIP");
    const char *mpu_dev = getenv("MPU_DEV");
    const char *mpu_addr_env = getenv("MPU_ADDR");
    const char *servo_chip = getenv("SERVO_CHIP");
    int oled_addr = oled_addr_env ? (int)strtol(oled_addr_env, NULL, 0) : OLED_DEFAULT_ADDR;
    int ds18b20_line = ds18b20_line_env ? (int)strtol(ds18b20_line_env, NULL, 0) : DS18B20_DEFAULT_LINE;
    int hcsr04_trig_line = env_int("HCSR04_TRIG_LINE", HCSR04_DEFAULT_TRIG_LINE);
    int hcsr04_echo_line = env_int("HCSR04_ECHO_LINE", HCSR04_DEFAULT_ECHO_LINE);
    int mpu_addr = mpu_addr_env ? (int)strtol(mpu_addr_env, NULL, 0) : MPU6050_DEFAULT_ADDR;
    int servo_line = env_int("SERVO_LINE", SERVO_DEFAULT_LINE);
    struct xl9535 io = {.fd = -1};
    struct oled_ssd1306 oled = {.fd = -1};
    struct ds18b20 env_sensor = {.fd = -1};
    struct hcsr04 distance_sensor = {.trig_fd = -1, .echo_fd = -1};
    struct mpu6050 mpu = {.fd = -1};
    struct servo sv = {.fd = -1};
    struct web_server web = {.fd = -1};
    struct app_state state;
    uint8_t last_p0 = 0xff;
    unsigned long last_oled_ms = 0;
    unsigned long last_env_ms = 0;
    unsigned long last_distance_ms = 0;
    unsigned long last_mpu_ms = 0;

    app_state_init(&state);
    app_load_config(&state);
    if (!oled_dev)
        oled_dev = OLED_DEFAULT_DEV;
    if (!ds18b20_chip)
        ds18b20_chip = DS18B20_DEFAULT_CHIP;
    if (!hcsr04_trig_chip)
        hcsr04_trig_chip = HCSR04_DEFAULT_TRIG_CHIP;
    if (!hcsr04_echo_chip)
        hcsr04_echo_chip = HCSR04_DEFAULT_ECHO_CHIP;
    if (!mpu_dev)
        mpu_dev = MPU6050_DEFAULT_DEV;
    if (!servo_chip)
        servo_chip = SERVO_DEFAULT_CHIP;

    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    if (xl9535_open(&io, i2c_dev, i2c_addr) < 0)
        return 1;

    if (xl9535_init_fire_board(&io) < 0) {
        perror("init xl9535");
        xl9535_close(&io);
        return 1;
    }
    for (int i = 0; i < 3; ++i)
        xl9535_led_set(&io, i, state.led[i]);

    printf("RK3506 terminal demo started\n");
    printf("I2C: %s addr=0x%02x\n", i2c_dev, i2c_addr);
    printf("KEY1: toggle mode, KEY2: beep, KEY3: toggle alarm\n");
    app_log(&state, "service started");
    if (oled_open(&oled, oled_dev, oled_addr) == 0 && oled_init(&oled) == 0) {
        printf("OLED: %s addr=0x%02x\n", oled_dev, oled_addr);
        app_log(&state, "OLED online %s 0x%02x", oled_dev, oled_addr);
        refresh_oled(&oled, &state);
    } else {
        oled_close(&oled);
        printf("OLED disabled\n");
    }
    if (web_server_start(&web, 8080) == 0)
        printf("Web: http://192.168.66.3:8080/\n");
    else
        printf("Web server disabled\n");
    if (ds18b20_open(&env_sensor, ds18b20_chip, ds18b20_line) == 0) {
        printf("DS18B20: %s line=%d\n", ds18b20_chip, ds18b20_line);
        app_log(&state, "DS18B20 online %s:%d", ds18b20_chip, ds18b20_line);
    } else {
        printf("DS18B20 disabled\n");
    }
    if (hcsr04_open(&distance_sensor, hcsr04_trig_chip, hcsr04_trig_line,
                    hcsr04_echo_chip, hcsr04_echo_line) == 0) {
        printf("HCSR04: trig=%s:%d echo=%s:%d\n",
               hcsr04_trig_chip, hcsr04_trig_line, hcsr04_echo_chip, hcsr04_echo_line);
        app_log(&state, "HCSR04 online");
    } else {
        printf("HCSR04 disabled\n");
    }
    if (mpu6050_open(&mpu, mpu_dev, mpu_addr) == 0) {
        printf("MPU6050: %s addr=0x%02x\n", mpu_dev, mpu_addr);
        app_log(&state, "MPU6050 online %s 0x%02x", mpu_dev, mpu_addr);
    } else {
        printf("MPU6050 disabled\n");
    }
    if (servo_open(&sv, servo_chip, servo_line) == 0) {
        state.servo_online = 1;
        state.servo_angle = 90;
        state.servo_target_angle = 90;
        printf("Servo: %s line=%d\n", servo_chip, servo_line);
        app_log(&state, "servo online %s:%d", servo_chip, servo_line);
        servo_move_to(&sv, 90, 500);
    } else {
        printf("Servo disabled\n");
    }

    /* 主循环：轮询所有外设和服务 */
    while (running) {
        uint8_t p0;
        if (xl9535_read_p0(&io, &p0) < 0) {
            perror("read p0");
            break;
        }
        state.keys_p0 = p0;

        /* 按键边沿检测：只在按下瞬间触发一次 */
        int key1_edge = xl9535_key_pressed(p0, XL9535_KEY1) &&
                        !xl9535_key_pressed(last_p0, XL9535_KEY1);
        int key2_edge = xl9535_key_pressed(p0, XL9535_KEY2) &&
                        !xl9535_key_pressed(last_p0, XL9535_KEY2);
        int key3_edge = xl9535_key_pressed(p0, XL9535_KEY3) &&
                        !xl9535_key_pressed(last_p0, XL9535_KEY3);

        if (key1_edge) {
            state.auto_mode = !state.auto_mode;
            app_save_config(&state);
            printf("KEY1 pressed: mode %s\n", state.auto_mode ? "auto" : "manual");
            app_log(&state, "KEY1 mode %s", state.auto_mode ? "auto" : "manual");
        }

        if (key2_edge) {
            printf("KEY2 pressed: buzzer beep\n");
            beep_for(&io, 300000);
            app_log(&state, "KEY2 buzzer");
        }

        if (key3_edge) {
            state.alarm_active = !state.alarm_active;
            state.alarm_started_at = state.alarm_active ? (long)time(NULL) : 0;
            if (!state.alarm_active)
                state.auto_alarm_active = 0;
            if (!state.alarm_active) {
                restore_outputs(&io, &state);
            }
            printf("KEY3 pressed: alarm %s\n", state.alarm_active ? "on" : "off");
            app_log(&state, "KEY3 alarm %s", state.alarm_active ? "on" : "off");
        }

        if (web.fd >= 0)
            web_server_poll(&web, &io, &state, web_beep, trigger_alarm);

        /* HC-SR04 测距：每 1 秒采样一次，过滤无效范围 */
        if (distance_sensor.trig_fd >= 0 && now_ms() - last_distance_ms >= 1000) {
            double cm = 0.0;
            if (hcsr04_measure_cm(&distance_sensor, &cm) == 0 && cm > 0.5 && cm < 450.0) {
                state.distance_valid = 1;
                state.distance_cm = cm;
            } else {
                state.distance_errors++;
            }
            last_distance_ms = now_ms();
        }

        /* MPU6050 采样：每 500ms 读取一次，计算倾斜和运动告警 */
        if (mpu.fd >= 0 && now_ms() - last_mpu_ms >= 500) {
            struct mpu6050_sample sample;
            if (mpu6050_read(&mpu, &sample) == 0) {
                state.mpu_valid = 1;
                state.accel_g[0] = sample.ax_g;
                state.accel_g[1] = sample.ay_g;
                state.accel_g[2] = sample.az_g;
                state.gyro_dps[0] = sample.gx_dps;
                state.gyro_dps[1] = sample.gy_dps;
                state.gyro_dps[2] = sample.gz_dps;
                state.imu_temp_c = sample.temp_c;

                /* 倾斜判断：|az| < 0.85 或 |ax| > 0.35 或 |ay| > 0.35 */
                state.tilt_alert = absd(sample.az_g) < 0.85 ||
                                   absd(sample.ax_g) > 0.35 ||
                                   absd(sample.ay_g) > 0.35;

                /* 运动异常：任一轴角速度绝对值 > 80 deg/s */
                state.motion_alert = absd(sample.gx_dps) > 80.0 ||
                                     absd(sample.gy_dps) > 80.0 ||
                                     absd(sample.gz_dps) > 80.0;
            } else {
                state.mpu_errors++;
            }
            last_mpu_ms = now_ms();
        }

        /* DS18B20 温度采样：每 5 秒读取一次 */
        if (env_sensor.fd >= 0 && now_ms() - last_env_ms >= 5000) {
            double temp_c = 0.0;
            if (ds18b20_read_temperature(&env_sensor, &temp_c) == 0) {
                int first_online = !state.env_temp_valid;
                state.env_temp_valid = 1;
                state.env_temp_c = temp_c;
                state.env_temp_updated_at = (long)time(NULL);
                if (first_online)
                    app_log(&state, "env temp %.1fC", temp_c);
            } else {
                state.env_temp_errors++;
            }
            last_env_ms = now_ms();
        }

        update_safety_logic(&io, &state);

        /* 舵机移动：用户态软件 PWM 需要在主循环中执行 */
        if (state.servo_online && state.servo_move_pending) {
            int target = state.servo_target_angle;
            if (servo_move_to(&sv, target, 650) == 0) {
                state.servo_angle = target;
                app_log(&state, "servo moved %d", target);
            }
            state.servo_move_pending = 0;
        }

        service_demo(&io, &state);
        if (!state.demo_active)
            service_alarm(&io, &state);

        /* OLED 刷新：每 500ms 更新一次显示 */
        if (oled.fd >= 0 && now_ms() - last_oled_ms >= 500) {
            refresh_oled(&oled, &state);
            last_oled_ms = now_ms();
        }

        last_p0 = p0;
        usleep(50000);
    }

    xl9535_all_leds(&io, 0);
    xl9535_buzzer_set(&io, 0);
    if (oled.fd >= 0) {
        oled_clear(&oled);
        oled_flush(&oled);
    }
    oled_close(&oled);
    ds18b20_close(&env_sensor);
    hcsr04_close(&distance_sensor);
    mpu6050_close(&mpu);
    servo_close(&sv);
    web_server_close(&web);
    xl9535_close(&io);
    printf("RK3506 terminal demo stopped\n");
    return 0;
}
