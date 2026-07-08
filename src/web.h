#ifndef WEB_H
#define WEB_H

/*
 * Web 服务器和应用状态管理。
 * 提供 HTTP 服务、JSON API、事件日志和配置持久化。
 */

#include <stdint.h>
#include "xl9535.h"

#define APP_LOG_COUNT 16    /* 事件日志环形缓冲区大小 */
#define APP_LOG_LEN 160     /* 单条日志最大长度 */

/* 应用全局状态，所有传感器数据、控制状态和日志都在此结构中 */
struct app_state {
    int led[3];                 /* LED 状态缓存 */
    uint8_t keys_p0;            /* P0 端口状态，用于按键检测 */
    int auto_mode;              /* 自动模式标志 */
    int alarm_active;           /* 报警激活标志 */
    int alarm_phase;            /* 报警闪烁相位，0 或 1 */
    unsigned long alarm_last_ms;    /* 上次报警切换时间 */
    long alarm_started_at;      /* 报警开始时间戳 */
    int demo_active;            /* 演示模式激活标志 */
    int demo_step;              /* 演示当前步骤 */
    unsigned long demo_last_ms; /* 上次演示切换时间 */
    int env_temp_valid;         /* DS18B20 温度数据有效标志 */
    double env_temp_c;          /* 环境温度，单位摄氏度 */
    long env_temp_updated_at;   /* 温度最后更新时间戳 */
    unsigned int env_temp_errors;   /* DS18B20 读取错误计数 */
    int distance_valid;         /* HC-SR04 距离数据有效标志 */
    double distance_cm;         /* 前方距离，单位厘米 */
    unsigned int distance_errors;   /* HC-SR04 读取错误计数 */
    int mpu_valid;              /* MPU6050 数据有效标志 */
    double accel_g[3];          /* 三轴加速度，单位 g */
    double gyro_dps[3];         /* 三轴角速度，单位 deg/s */
    double imu_temp_c;          /* MPU6050 芯片温度 */
    int tilt_alert;             /* 倾斜告警标志 */
    int motion_alert;           /* 运动异常告警标志 */
    unsigned int mpu_errors;    /* MPU6050 读取错误计数 */
    int servo_online;           /* 舵机在线标志 */
    int servo_angle;            /* 舵机当前角度 */
    int servo_target_angle;     /* 舵机目标角度 */
    int servo_move_pending;     /* 舵机移动待执行标志 */
    int safety_fault_active;    /* 安全故障激活标志 */
    int auto_alarm_active;      /* 自动报警激活标志 */
    unsigned long safety_last_log_ms;   /* 上次安全状态日志时间 */
    char safety_status[16];     /* 当前安全状态：NORMAL/WARN/DANGER/ALARM */
    char safety_reason[64];     /* 状态原因：near_object/high_temperature 等 */
    unsigned int log_seq;       /* 日志序号 */
    int log_count;              /* 当前日志条数 */
    int log_pos;                /* 日志写入位置 */
    char logs[APP_LOG_COUNT][APP_LOG_LEN];  /* 日志环形缓冲区 */
};

typedef void (*web_beep_fn)(struct xl9535 *io);
typedef void (*web_alarm_fn)(struct xl9535 *io, struct app_state *state);

struct web_server {
    int fd;
    int port;
};

/* 启动 Web 服务器。成功返回 0，失败返回 -1。 */
int web_server_start(struct web_server *server, int port);

/* 关闭 Web 服务器。 */
void web_server_close(struct web_server *server);

/*
 * 轮询处理 HTTP 请求。
 * 非阻塞调用，应在主循环中频繁调用。
 */
void web_server_poll(struct web_server *server, struct xl9535 *io,
                     struct app_state *state, web_beep_fn beep,
                     web_alarm_fn alarm);

/* 初始化应用状态。 */
void app_state_init(struct app_state *state);

/* 记录事件日志，同时写入内存环形缓冲区和磁盘文件。 */
void app_log(struct app_state *state, const char *fmt, ...);

/* 从配置文件加载状态。成功返回 0，失败返回 -1。 */
int app_load_config(struct app_state *state);

/* 保存当前状态到配置文件。成功返回 0，失败返回 -1。 */
int app_save_config(struct app_state *state);

#endif
