#ifndef __TBOX_PROTOCOL_H
#define __TBOX_PROTOCOL_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>


#define TBOX_SOF1                   0xAA
#define TBOX_SOF2                   0x55
#define TBOX_PROTOCOL_VER           0x01
#define TBOX_MAX_PAYLOAD_LEN        256



/* 命令字定义 */
#define CMD_TELEMETRY               0x01 // 遥测数据 (App -> ESP32)
#define CMD_HEARTBEAT               0x02 // 链路心跳 (ESP32 -> App)
#define CMD_CONTROL                 0x10 // 远程控制 (ESP32 -> App)
#define CMD_ACK                     0x11 // 控制应答 (App -> ESP32)
#define CMD_INFO_REQ                0x12 // 查询信息 (ESP32/PC -> App)
#define CMD_INFO_RESP               0x13 // 应答信息 (App -> ESP32/PC)


#define CMD_OTA_HELLO               0x30 // OTA 问候握手
#define CMD_OTA_BEGIN               0x31 // OTA 升级开始
#define CMD_OTA_DATA                0x32 // OTA 固件分包 (128B)
#define CMD_OTA_END                 0x33 // OTA 传输结束
#define CMD_OTA_ACK                 0x3F // OTA 综合应答


/* 业务 Payload 结构体定义 (小端对齐) */
#pragma pack(push, 1)

/* 0x01: 车辆遥测数据包 (16 Bytes) */
typedef struct {
    uint32_t uptime_ms;     // 系统运行时间 (ms)
    uint16_t engine_rpm;    // 发动机转速 (rpm)
    uint8_t  vehicle_speed; // 车速 (km/h)
    int8_t   coolant_temp;  // 冷却液温度 (°C)
    uint16_t battery_mv;    // 电瓶电压 (mV)
    uint32_t can_rx_count;  // CAN 累计接收报文数
    uint16_t can_err_count; // CAN 错误计数
} TBox_TelemetryPayload_t;


/* 0x02: 网关链路心跳 (4 Bytes) */
typedef struct {
    uint8_t wifi_connected; // 0:断开, 1:已连 Wi-Fi
    uint8_t mqtt_connected; // 0:断开, 1:已连 MQTT
    int8_t  wifi_rssi;      // Wi-Fi 信号强度 (dBm)
    uint8_t gateway_status; // 网关系统状态标志
} TBox_HeartbeatPayload_t;

/* 0x10: 控制指令 (4 Bytes) */
typedef struct {
    uint8_t  target_id;     // 控制对象: 0x01 为板载 LED
    uint8_t  action;        // 0:关, 1:开
    uint16_t param;         // 附加参数
} TBox_ControlPayload_t;

/* 0x11: 控制应答 ACK (2 Bytes) */
typedef struct {
    uint8_t ack_seq;        // 对应的控制包序列号
    uint8_t result;         // 0:成功, 1:非法, 2:失败
} TBox_AckPayload_t;

/* 解包完成后的统一数据帧载体 */
typedef struct {
    uint8_t  ver;  // 版本号
    uint8_t  cmd;  // 命令字
    uint8_t  seq;  // 序列号
    uint16_t len;
    uint8_t  payload[TBOX_MAX_PAYLOAD_LEN];  // 真正的业务数据（比如车速、转速、固件分包）
    uint16_t crc16;   // 包尾的校验码
} TBox_Frame_t;

#pragma pack(pop)

/* FSM 有限状态机状态枚举 */
typedef enum {
    FSM_STATE_SOF1 = 0,     // 等待 0xAA
    FSM_STATE_SOF2,         // 等待 0x55
    FSM_STATE_VER,          // 读取版本号
    FSM_STATE_CMD,          // 读取命令字
    FSM_STATE_SEQ,          // 读取序列号
    FSM_STATE_LEN_L,        // 长度低字节
    FSM_STATE_LEN_H,        // 长度高字节
    FSM_STATE_PAYLOAD,      // 读取 Payload
    FSM_STATE_CRC_L,        // 读取 CRC 低字节
    FSM_STATE_CRC_H         // 读取 CRC 高字节并校验
} TBox_ParserState_t;



/* 解析器对象 */
typedef struct {
    TBox_ParserState_t state;
    TBox_Frame_t frame;
    uint16_t payload_idx;
    uint32_t valid_frames;  // 成功解析帧数
    uint32_t crc_errors;    // CRC 校验错误帧数
    uint32_t len_errors;    // 超长长度错误帧数
} TBox_Parser_t;

/* 接口函数 */
void TBox_Parser_Init(TBox_Parser_t *parser);
void TBox_Parser_Reset(TBox_Parser_t *parser);



/**
 * @brief 流式喂入字节，驱动 FSM 解包
 * @param parser 解析器指针
 * @param byte 输入单字节
 * @param out_frame 当返回 true 时，此指针被填充完整帧数据
 * @return true: 成功解出一帧完整合法的报文; false: 正在接收中或当前无完整帧
 */
bool TBox_Parser_Feed(TBox_Parser_t *parser, uint8_t byte, TBox_Frame_t *out_frame);


/**
 * @brief 打包一帧完整的二进制定界帧
 * @param cmd 命令字
 * @param seq 序列号
 * @param payload 业务载荷指针
 * @param payload_len 载荷长度
 * @param out_buf 输出缓冲区指针
 * @param max_buf_len 输出缓冲区最大容量
 * @return 打包完成后的总字节数 (失败返回 0)
 */
uint16_t TBox_Encode(uint8_t cmd, uint8_t seq, const void *payload, uint16_t payload_len,
                     uint8_t *out_buf, uint16_t max_buf_len);

#endif
