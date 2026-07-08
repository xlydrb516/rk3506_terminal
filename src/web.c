#include "web.h"

/*
 * Web 服务器和应用状态管理。
 * 提供嵌入式 HTTP 服务、JSON API、事件日志和配置持久化。
 */

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define REQ_BUF_SIZE 1024
#define RESP_BUF_SIZE 6144
#define EVENT_LOG_PATH "/userdata/rk3506_terminal/events.log"
#define CONFIG_PATH "/userdata/rk3506_terminal/config.txt"

static const char index_html[] =
"<!doctype html><html><head><meta charset=\"utf-8\">"
"<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
"<title>RK3506 Safety Terminal</title>"
"<style>"
"*{box-sizing:border-box}body{font-family:Arial,sans-serif;margin:0;background:#eef2f5;color:#17212b;font-size:18px}"
".wrap{max-width:1080px;margin:auto;padding:22px}.top{display:flex;justify-content:space-between;gap:16px;align-items:center;margin-bottom:18px}"
"h1{font-size:30px;margin:0}.sub{color:#5b6b7c;font-size:16px;margin-top:4px}.grid{display:grid;grid-template-columns:repeat(3,1fr);gap:14px}"
".card{background:#fff;border:1px solid #d7dee8;border-radius:8px;padding:18px;min-height:150px}"
".wide{grid-column:span 2}.full{grid-column:1/-1}.title{font-size:17px;color:#5b6b7c;margin-bottom:10px}.value{font-size:38px;font-weight:700;line-height:1.1}"
".small{font-size:18px;color:#526171;margin-top:8px;line-height:1.45}.pill{display:inline-block;padding:10px 16px;border-radius:6px;font-weight:700;font-size:22px}"
".ok{background:#0f8f4f;color:#fff}.warn{background:#d98b00;color:#fff}.danger{background:#cf2434;color:#fff}.off{background:#73808f;color:#fff}"
".metric{display:grid;grid-template-columns:1fr 1fr;gap:10px;margin-top:10px}.metric div{background:#f4f7fa;border-radius:6px;padding:10px}"
"button{font-size:19px;margin:5px;padding:12px 16px;border:1px solid #8fa1b5;border-radius:6px;background:#fff;color:#17212b}"
"button.primary{background:#1666c1;color:#fff;border-color:#1666c1}button.dangerBtn{background:#cf2434;color:#fff;border-color:#cf2434}"
"pre{background:#101820;color:#d6f5d6;padding:14px;border-radius:6px;overflow:auto;font-size:15px;max-height:230px}"
"@media(max-width:760px){.grid{grid-template-columns:1fr}.wide{grid-column:auto}.top{display:block}.value{font-size:34px}}"
"</style></head><body><div class=\"wrap\">"
"<div class=\"top\"><div><h1>RK3506 Safety Terminal</h1><div class=\"sub\">Embedded safety monitoring and control console</div></div><span id=\"safety\" class=\"pill off\">BOOT</span></div>"
"<div class=\"grid\">"
"<section class=\"card wide\"><div class=\"title\">Safety State</div><div id=\"reason\" class=\"value\">initializing</div><div id=\"mode\" class=\"small\">mode --</div></section>"
"<section class=\"card\"><div class=\"title\">Environment</div><div id=\"env\" class=\"value\">--.- C</div><div id=\"cpu\" class=\"small\">cpu --.- C</div></section>"
"<section class=\"card\"><div class=\"title\">Distance Guard</div><div id=\"distance\" class=\"value\">--.- cm</div><div id=\"distanceState\" class=\"small\">offline</div></section>"
"<section class=\"card\"><div class=\"title\">Posture Monitor</div><div id=\"posture\" class=\"value\">--</div><div id=\"motion\" class=\"small\">motion --</div></section>"
"<section class=\"card\"><div class=\"title\">Actuator</div><div id=\"servoState\" class=\"value\">-- deg</div><div class=\"small\">"
"<button onclick=\"servo(0)\">0</button><button onclick=\"servo(90)\">90</button><button onclick=\"servo(180)\">180</button></div></section>"
"<section class=\"card full\"><div class=\"title\">Controls</div>"
"<button class=\"primary\" onclick=\"api('/api/mode?auto=1')\">Auto</button><button onclick=\"api('/api/mode?auto=0')\">Manual</button>"
"<button onclick=\"api('/api/buzzer')\">Buzzer</button><button class=\"dangerBtn\" onclick=\"api('/api/alarm?on=1')\">Alarm</button>"
"<button onclick=\"api('/api/alarm?on=0')\">Clear</button><button onclick=\"api('/api/demo')\">Demo</button>"
"<div class=\"metric\"><div>LED1 <button onclick=\"setLed(1,1)\">On</button><button onclick=\"setLed(1,0)\">Off</button></div>"
"<div>LED2 <button onclick=\"setLed(2,1)\">On</button><button onclick=\"setLed(2,0)\">Off</button></div>"
"<div>LED3 <button onclick=\"setLed(3,1)\">On</button><button onclick=\"setLed(3,0)\">Off</button></div>"
"<div id=\"ioState\">keys -- leds --</div></div></section>"
"<section class=\"card wide\"><div class=\"title\">Event Log</div><pre id=\"logs\">loading...</pre></section>"
"<section class=\"card\"><div class=\"title\">System</div><div id=\"uptime\" class=\"value\">-- s</div><div id=\"memory\" class=\"small\">memory -- KB</div></section>"
"<section class=\"card full\"><div class=\"title\">Raw Status</div><pre id=\"raw\">loading...</pre></section>"
"</div></div><script>"
"function by(id){return document.getElementById(id)}"
"function cls(s){return s=='NORMAL'?'ok':(s=='WARN'?'warn':(s=='DANGER'||s=='ALARM'?'danger':'off'))}"
"async function api(p){await fetch(p);refresh()}"
"async function setLed(n,on){await api('/api/led?led='+n+'&on='+on)}"
"async function servo(a){await api('/api/servo?angle='+a)}"
"function f(v,n){return Number(v).toFixed(n)}"
"async function refresh(){let j=await (await fetch('/api/status')).json();"
"by('safety').textContent=j.safety_status;by('safety').className='pill '+cls(j.safety_status);"
"by('reason').textContent=j.safety_reason;by('mode').textContent='mode '+j.mode+' / alarm '+j.alarm_level;"
"by('env').textContent=j.env_temp_valid?f(j.env_temp_c,1)+' C':'offline';by('cpu').textContent='cpu '+f(j.cpu_temp_milli_c/1000,1)+' C';"
"by('distance').textContent=j.distance_valid?f(j.distance_cm,1)+' cm':'offline';by('distanceState').textContent=j.distance_valid?(j.distance_cm<8?'near object':'guard clear'):'sensor offline';"
"by('posture').textContent=j.mpu_valid?(j.tilt_alert?'TILT':'OK'):'offline';by('motion').textContent=j.mpu_valid?('acc '+f(j.accel_x_g,2)+','+f(j.accel_y_g,2)+','+f(j.accel_z_g,2)+' / '+(j.motion_alert?'moving':'stable')):'motion --';"
"by('servoState').textContent=j.servo_online?j.servo_angle+' deg':'offline';by('ioState').textContent='keys '+j.key1+j.key2+j.key3+' / leds '+j.led1+j.led2+j.led3;"
"by('uptime').textContent=j.uptime_sec+' s';by('memory').textContent='available '+j.mem_available_kb+' KB';"
"by('logs').textContent=(j.logs||[]).slice(-10).join('\\n');by('raw').textContent=JSON.stringify(j,null,2);}"
"setInterval(refresh,700);refresh();"
"</script></body></html>";

void app_state_init(struct app_state *state)
{
    memset(state, 0, sizeof(*state));
    state->keys_p0 = 0xff;          /* 默认无按键按下 */
    state->auto_mode = 1;           /* 默认自动模式 */
    state->servo_angle = 90;        /* 默认舵机中位 */
    state->servo_target_angle = 90;
    snprintf(state->safety_status, sizeof(state->safety_status), "BOOT");
    snprintf(state->safety_reason, sizeof(state->safety_reason), "initializing");
}

void app_log(struct app_state *state, const char *fmt, ...)
{
    char msg[APP_LOG_LEN - 32];
    char line[APP_LOG_LEN];
    va_list ap;
    time_t now = time(NULL);
    struct tm tmv;

    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    if (localtime_r(&now, &tmv))
        snprintf(line, sizeof(line), "%02d:%02d:%02d %s",
                 tmv.tm_hour, tmv.tm_min, tmv.tm_sec, msg);
    else
        snprintf(line, sizeof(line), "#%u %s", state->log_seq + 1, msg);

    snprintf(state->logs[state->log_pos], APP_LOG_LEN, "%s", line);
    state->log_pos = (state->log_pos + 1) % APP_LOG_COUNT;
    if (state->log_count < APP_LOG_COUNT)
        state->log_count++;
    state->log_seq++;

    FILE *fp = fopen(EVENT_LOG_PATH, "a");
    if (fp) {
        fprintf(fp, "%s\n", line);
        fclose(fp);
    }
}

int app_load_config(struct app_state *state)
{
    FILE *fp = fopen(CONFIG_PATH, "r");
    char key[64];
    int value;

    if (!fp)
        return -1;

    while (fscanf(fp, "%63[^=]=%d\n", key, &value) == 2) {
        if (strcmp(key, "auto_mode") == 0)
            state->auto_mode = value ? 1 : 0;
        else if (strcmp(key, "led1") == 0)
            state->led[0] = value ? 1 : 0;
        else if (strcmp(key, "led2") == 0)
            state->led[1] = value ? 1 : 0;
        else if (strcmp(key, "led3") == 0)
            state->led[2] = value ? 1 : 0;
    }

    fclose(fp);
    return 0;
}

int app_save_config(struct app_state *state)
{
    FILE *fp = fopen(CONFIG_PATH, "w");

    if (!fp)
        return -1;

    fprintf(fp, "auto_mode=%d\n", state->auto_mode);
    fprintf(fp, "led1=%d\n", state->led[0]);
    fprintf(fp, "led2=%d\n", state->led[1]);
    fprintf(fp, "led3=%d\n", state->led[2]);
    fclose(fp);
    return 0;
}

static void write_all(int fd, const char *buf, size_t len)
{
    while (len > 0) {
        ssize_t n = write(fd, buf, len);
        if (n <= 0)
            return;
        buf += n;
        len -= (size_t)n;
    }
}

static void set_nonblock(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0)
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static void send_http(int client, const char *type, const char *body)
{
    char header[256];
    int body_len = (int)strlen(body);
    int header_len = snprintf(header, sizeof(header),
                              "HTTP/1.1 200 OK\r\n"
                              "Content-Type: %s\r\n"
                              "Content-Length: %d\r\n"
                              "Connection: close\r\n\r\n",
                              type, body_len);

    if (header_len > 0)
        write_all(client, header, (size_t)header_len);
    write_all(client, body, (size_t)body_len);
}

static void send_not_found(int client)
{
    const char body[] = "not found\n";
    send_http(client, "text/plain", body);
}

static int query_int(const char *path, const char *name, int fallback)
{
    const char *query = strchr(path, '?');
    size_t name_len = strlen(name);

    if (!query)
        return fallback;

    query++;
    while (*query) {
        const char *next = strchr(query, '&');
        size_t part_len = next ? (size_t)(next - query) : strlen(query);

        if (part_len > name_len + 1 &&
            strncmp(query, name, name_len) == 0 &&
            query[name_len] == '=') {
            return atoi(query + name_len + 1);
        }

        if (!next)
            break;
        query = next + 1;
    }

    return fallback;
}

static int query_string(const char *path, const char *name, char *out, size_t out_len)
{
    const char *query = strchr(path, '?');
    size_t name_len = strlen(name);

    if (!query || out_len == 0)
        return -1;

    query++;
    while (*query) {
        const char *next = strchr(query, '&');
        size_t part_len = next ? (size_t)(next - query) : strlen(query);

        if (part_len > name_len + 1 &&
            strncmp(query, name, name_len) == 0 &&
            query[name_len] == '=') {
            size_t value_len = part_len - name_len - 1;
            if (value_len >= out_len)
                value_len = out_len - 1;
            memcpy(out, query + name_len + 1, value_len);
            out[value_len] = '\0';
            return 0;
        }

        if (!next)
            break;
        query = next + 1;
    }

    return -1;
}

static void set_led_state(struct xl9535 *io, struct app_state *state, int led, int on)
{
    if (led < 1 || led > 3)
        return;

    state->led[led - 1] = on ? 1 : 0;
    if (!state->alarm_active)
        xl9535_led_set(io, led - 1, state->led[led - 1]);
    app_save_config(state);
    app_log(state, "LED%d %s", led, on ? "on" : "off");
}

static void set_all_leds_state(struct xl9535 *io, struct app_state *state, int on)
{
    state->led[0] = on ? 1 : 0;
    state->led[1] = on ? 1 : 0;
    state->led[2] = on ? 1 : 0;
    if (!state->alarm_active)
        xl9535_all_leds(io, on);
    app_save_config(state);
    app_log(state, "all LEDs %s", on ? "on" : "off");
}

static void set_alarm_state(struct xl9535 *io, struct app_state *state, int on)
{
    /* 手动报警时关闭演示模式 */
    if (on)
        state->demo_active = 0;

    state->alarm_active = on ? 1 : 0;
    state->alarm_phase = 0;
    state->alarm_last_ms = 0;
    state->alarm_started_at = state->alarm_active ? (long)time(NULL) : 0;

    /* 清除报警时恢复 LED 和蜂鸣器到用户设置状态 */
    if (!state->alarm_active) {
        state->auto_alarm_active = 0;
        xl9535_buzzer_set(io, 0);
        for (int i = 0; i < 3; ++i)
            xl9535_led_set(io, i, state->led[i]);
    }
    app_log(state, "alarm %s", on ? "triggered" : "cleared");
}

static long read_uptime_sec(void)
{
    FILE *fp = fopen("/proc/uptime", "r");
    double up = 0;
    if (!fp)
        return -1;
    fscanf(fp, "%lf", &up);
    fclose(fp);
    return (long)up;
}

static long read_meminfo_kb(const char *name)
{
    FILE *fp = fopen("/proc/meminfo", "r");
    char key[64];
    long value = -1;
    char unit[16];

    if (!fp)
        return -1;

    while (fscanf(fp, "%63s %ld %15s\n", key, &value, unit) == 3) {
        key[strcspn(key, ":")] = '\0';
        if (strcmp(key, name) == 0) {
            fclose(fp);
            return value;
        }
    }

    fclose(fp);
    return -1;
}

static long read_cpu_temp_milli_c(void)
{
    const char *paths[] = {
        "/sys/class/thermal/thermal_zone0/temp",
        "/sys/class/thermal/thermal_zone1/temp",
        NULL,
    };

    for (int i = 0; paths[i]; ++i) {
        FILE *fp = fopen(paths[i], "r");
        long temp = -1;
        if (!fp)
            continue;
        if (fscanf(fp, "%ld", &temp) == 1) {
            fclose(fp);
            return temp;
        }
        fclose(fp);
    }

    return -1;
}

/*
 * 生成并发送 JSON 状态响应。
 * 包含所有传感器数据、控制状态、系统信息和事件日志。
 */
static void send_status(int client, struct xl9535 *io, struct app_state *state)
{
    char body[RESP_BUF_SIZE];
    char logs[1600] = "";
    size_t used = 0;
    uint8_t p0 = state->keys_p0;
    long now = (long)time(NULL);
    long alarm_elapsed = state->alarm_active && state->alarm_started_at > 0 ?
                         now - state->alarm_started_at : 0;

    /* 报警持续超过 10 秒升级为 critical，增强异常状态提示 */
    const char *alarm_level = !state->alarm_active ? "normal" :
                              (alarm_elapsed >= 10 ? "critical" : "warning");

    if (xl9535_read_p0(io, &p0) == 0)
        state->keys_p0 = p0;

    /* 构建 JSON 日志数组 */
    used += snprintf(logs + used, sizeof(logs) - used, "[");
    for (int i = 0; i < state->log_count && used < sizeof(logs); ++i) {
        int idx = (state->log_pos - state->log_count + i + APP_LOG_COUNT) % APP_LOG_COUNT;
        used += snprintf(logs + used, sizeof(logs) - used, "%s\"%s\"",
                         i ? "," : "", state->logs[idx]);
    }
    snprintf(logs + used, sizeof(logs) - used, "]");

    snprintf(body, sizeof(body),
             "{"
             "\"led1\":%d,\"led2\":%d,\"led3\":%d,"
             "\"key1\":%d,\"key2\":%d,\"key3\":%d,"
             "\"mode\":\"%s\",\"alarm_active\":%d,\"demo_active\":%d,"
             "\"alarm_elapsed_sec\":%ld,\"alarm_level\":\"%s\","
             "\"safety_status\":\"%s\",\"safety_reason\":\"%s\","
             "\"safety_fault_active\":%d,\"auto_alarm_active\":%d,"
             "\"env_temp_valid\":%d,\"env_temp_c\":%.2f,"
             "\"env_temp_updated_at\":%ld,\"env_temp_errors\":%u,"
             "\"distance_valid\":%d,\"distance_cm\":%.2f,\"distance_errors\":%u,"
             "\"mpu_valid\":%d,"
             "\"accel_x_g\":%.3f,\"accel_y_g\":%.3f,\"accel_z_g\":%.3f,"
             "\"gyro_x_dps\":%.2f,\"gyro_y_dps\":%.2f,\"gyro_z_dps\":%.2f,"
             "\"imu_temp_c\":%.2f,\"tilt_alert\":%d,\"motion_alert\":%d,\"mpu_errors\":%u,"
             "\"servo_online\":%d,\"servo_angle\":%d,\"servo_target_angle\":%d,"
             "\"uptime_sec\":%ld,\"mem_total_kb\":%ld,\"mem_available_kb\":%ld,"
             "\"cpu_temp_milli_c\":%ld,"
             "\"raw_p0\":\"0x%02x\",\"logs\":%s"
             "}\n",
             state->led[0], state->led[1], state->led[2],
             xl9535_key_pressed(p0, XL9535_KEY1),
             xl9535_key_pressed(p0, XL9535_KEY2),
             xl9535_key_pressed(p0, XL9535_KEY3),
             state->auto_mode ? "auto" : "manual",
             state->alarm_active, state->demo_active,
             alarm_elapsed, alarm_level,
             state->safety_status, state->safety_reason,
             state->safety_fault_active, state->auto_alarm_active,
             state->env_temp_valid, state->env_temp_valid ? state->env_temp_c : 0.0,
             state->env_temp_updated_at, state->env_temp_errors,
             state->distance_valid, state->distance_valid ? state->distance_cm : 0.0,
             state->distance_errors,
             state->mpu_valid,
             state->accel_g[0], state->accel_g[1], state->accel_g[2],
             state->gyro_dps[0], state->gyro_dps[1], state->gyro_dps[2],
             state->imu_temp_c, state->tilt_alert, state->motion_alert, state->mpu_errors,
             state->servo_online, state->servo_angle, state->servo_target_angle,
             read_uptime_sec(), read_meminfo_kb("MemTotal"), read_meminfo_kb("MemAvailable"),
             read_cpu_temp_milli_c(),
             p0, logs);

    send_http(client, "application/json", body);
}

static void handle_path(int client, const char *path, struct xl9535 *io,
                        struct app_state *state, web_beep_fn beep,
                        web_alarm_fn alarm)
{
    if (strcmp(path, "/") == 0) {
        send_http(client, "text/html", index_html);
        return;
    }

    if (strncmp(path, "/api/status", 11) == 0) {
        send_status(client, io, state);
        return;
    }

    if (strncmp(path, "/api/led", 8) == 0) {
        int led = query_int(path, "led", 1);
        int on = query_int(path, "on", 0);
        set_led_state(io, state, led, on);
        send_status(client, io, state);
        return;
    }

    if (strncmp(path, "/api/buzzer", 11) == 0) {
        beep(io);
        app_log(state, "buzzer beep");
        send_status(client, io, state);
        return;
    }

    if (strncmp(path, "/api/alarm", 10) == 0) {
        int on = query_int(path, "on", 1);
        set_alarm_state(io, state, on);
        if (!on)
            state->auto_alarm_active = 0;
        if (on)
            alarm(io, state);
        send_status(client, io, state);
        return;
    }

    if (strncmp(path, "/api/demo", 9) == 0) {
        state->alarm_active = 0;
        state->alarm_phase = 0;
        state->alarm_started_at = 0;
        state->demo_active = 1;
        state->demo_step = 0;
        state->demo_last_ms = 0;
        xl9535_buzzer_set(io, 0);
        app_log(state, "demo started");
        send_status(client, io, state);
        return;
    }

    if (strncmp(path, "/api/servo", 10) == 0) {
        int angle = query_int(path, "angle", 90);
        if (angle < 0)
            angle = 0;
        if (angle > 180)
            angle = 180;
        state->servo_target_angle = angle;
        state->servo_move_pending = 1;
        app_log(state, "servo target %d", angle);
        send_status(client, io, state);
        return;
    }

    if (strncmp(path, "/api/mode", 9) == 0) {
        state->auto_mode = query_int(path, "auto", 1) ? 1 : 0;
        app_save_config(state);
        app_log(state, "mode %s", state->auto_mode ? "auto" : "manual");
        send_status(client, io, state);
        return;
    }

    if (strncmp(path, "/api/command", 12) == 0) {
        char name[64];
        if (query_string(path, "name", name, sizeof(name)) < 0) {
            send_not_found(client);
            return;
        }

        if (strcmp(name, "led1_on") == 0)
            set_led_state(io, state, 1, 1);
        else if (strcmp(name, "led1_off") == 0)
            set_led_state(io, state, 1, 0);
        else if (strcmp(name, "led2_on") == 0)
            set_led_state(io, state, 2, 1);
        else if (strcmp(name, "led2_off") == 0)
            set_led_state(io, state, 2, 0);
        else if (strcmp(name, "led3_on") == 0)
            set_led_state(io, state, 3, 1);
        else if (strcmp(name, "led3_off") == 0)
            set_led_state(io, state, 3, 0);
        else if (strcmp(name, "all_on") == 0)
            set_all_leds_state(io, state, 1);
        else if (strcmp(name, "all_off") == 0) {
            set_alarm_state(io, state, 0);
            set_all_leds_state(io, state, 0);
        } else if (strcmp(name, "demo") == 0) {
            state->alarm_active = 0;
            state->alarm_phase = 0;
            state->alarm_started_at = 0;
            state->demo_active = 1;
            state->demo_step = 0;
            state->demo_last_ms = 0;
            xl9535_buzzer_set(io, 0);
            app_log(state, "command demo");
        } else if (strcmp(name, "buzzer") == 0) {
            beep(io);
            app_log(state, "command buzzer");
        } else if (strcmp(name, "alarm") == 0) {
            set_alarm_state(io, state, 1);
            alarm(io, state);
        } else if (strcmp(name, "clear_alarm") == 0) {
            set_alarm_state(io, state, 0);
        } else if (strcmp(name, "servo_0") == 0) {
            state->servo_target_angle = 0;
            state->servo_move_pending = 1;
            app_log(state, "command servo 0");
        } else if (strcmp(name, "servo_90") == 0) {
            state->servo_target_angle = 90;
            state->servo_move_pending = 1;
            app_log(state, "command servo 90");
        } else if (strcmp(name, "servo_180") == 0) {
            state->servo_target_angle = 180;
            state->servo_move_pending = 1;
            app_log(state, "command servo 180");
        } else if (strcmp(name, "auto_mode") == 0) {
            state->auto_mode = 1;
            app_save_config(state);
            app_log(state, "command auto mode");
        } else if (strcmp(name, "manual_mode") == 0) {
            state->auto_mode = 0;
            app_save_config(state);
            app_log(state, "command manual mode");
        }
        else if (strcmp(name, "status") != 0) {
            send_not_found(client);
            return;
        }

        send_status(client, io, state);
        return;
    }

    send_not_found(client);
}

static void handle_client(int client, struct xl9535 *io, struct app_state *state,
                          web_beep_fn beep, web_alarm_fn alarm)
{
    char req[REQ_BUF_SIZE];
    char method[16] = {0};
    char path[512] = {0};
    ssize_t n = read(client, req, sizeof(req) - 1);

    if (n <= 0)
        return;

    req[n] = '\0';
    if (sscanf(req, "%15s %511s", method, path) != 2)
        return;

    if (strcmp(method, "GET") != 0) {
        send_not_found(client);
        return;
    }

    handle_path(client, path, io, state, beep, alarm);
}

int web_server_start(struct web_server *server, int port)
{
    struct sockaddr_in addr;
    int reuse = 1;

    server->fd = socket(AF_INET, SOCK_STREAM, 0);
    server->port = port;
    if (server->fd < 0) {
        perror("socket");
        return -1;
    }

    setsockopt(server->fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);

    if (bind(server->fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        web_server_close(server);
        return -1;
    }

    if (listen(server->fd, 4) < 0) {
        perror("listen");
        web_server_close(server);
        return -1;
    }

    set_nonblock(server->fd);
    return 0;
}

void web_server_close(struct web_server *server)
{
    if (server->fd >= 0)
        close(server->fd);
    server->fd = -1;
}

void web_server_poll(struct web_server *server, struct xl9535 *io,
                     struct app_state *state, web_beep_fn beep,
                     web_alarm_fn alarm)
{
    while (1) {
        int client = accept(server->fd, NULL, NULL);
        if (client < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK)
                perror("accept");
            return;
        }

        handle_client(client, io, state, beep, alarm);
        close(client);
    }
}
