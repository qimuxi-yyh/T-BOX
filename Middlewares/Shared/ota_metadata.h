#ifndef __OTA_METADATA_H
#define __OTA_METADATA_H
  
#include <stdint.h>

/* ---------------- Flash 物理分区规划 (64KB = 64 x 1KB) ---------------- */
#define FLASH_BASE_ADDR        0x08000000UL
#define FLASH_PAGE_SIZE_BYTES  1024U

#define BOOTLOADER_START_ADDR   0x08000000UL
#define BOOTLOADER_MAX_SIZE         (12U * 1024U)   // 12 KB

#define APP_START_ADDR              0x08003000UL
#define APP_MAX_SIZE                (50U * 1024U)   // 50 KB (至 0x0800F7FF)

#define OTA_META_PAGE_A_ADDR        0x0800F800UL    // 第 62 页 (1 KB)
#define OTA_META_PAGE_B_ADDR        0x0800FC00UL    // 第 63 页 (1 KB)


/* ---------------- 固件与硬件标识 ---------------- */
#define TBOX_BOARD_ID               0x0001U         // 硬件板卡型号标识
#define OTA_META_MAGIC              0x54424F58UL    // "TBOX"
#define OTA_META_FORMAT_VER         0x0001U
#define OTA_META_COMMIT_FLAG        0x5AA5U         // 原子提交尾标
#define OTA_BOOT_PROTO_VER          0x01U

/* ---------------- 升级状态机枚举 ---------------- */
typedef enum
{
    OTA_STATE_INVALID   = 0xFFFFU, // 擦除初始态
    OTA_STATE_WRITING   = 0x0001U, // 正在擦写 App 区 (断电再上电必须停留在 Boot)
    OTA_STATE_PENDING   = 0x0002U, // 新固件已完整校验，待首次启动
    OTA_STATE_TRIAL     = 0x0003U, // 试运行中 (Boot 已移交控制权并开看门狗)
    OTA_STATE_CONFIRMED = 0x0004U  // 新版本自检成功，已转正确认
}Ota_State_t;

/* ---------------- IAP 应答错误码 (对应 0x3F CMD_OTA_ACK) ---------------- */
typedef enum {
    OTA_ACK_OK          = 0, // 成功
    OTA_ACK_ERR_PARAM   = 1, // 参数/型号/大小非法
    OTA_ACK_ERR_STATE   = 2, // 状态机或会话 ID 错误
    OTA_ACK_ERR_OFFSET  = 3, // 分包偏移量不连续或越界
    OTA_ACK_ERR_FLASH   = 4, // 内部 Flash 擦写失败
    OTA_ACK_ERR_VERIFY  = 5  // CRC32 或向量表校验失败
} Ota_AckStatus_t;

#pragma pack(push, 1)

/* A/B 页存储的升级记录快照 (共 34 字节 = 17 个半字，严格半字对齐) */
typedef struct {
    uint32_t magic;         // 魔数 0x54424F58
    uint16_t format_ver;    // 记录格式版本
    uint16_t state;         // 状态 (Ota_State_t)
    uint32_t generation;    // 递增版本号 (每次更新 +1，A/B 比大小选最新)
    uint32_t session_id;    // 升级会话 ID
    uint32_t fw_version;    // 当前记录对应的 App 版本号
    uint32_t image_size;    // App 二进制文件大小
    uint32_t image_crc32;   // App 镜像整体 CRC32/ISO-HDLC
    uint32_t record_crc32;  // 本记录前 28 字节 (magic ~ image_crc32) 的 CRC32
    uint16_t commit_flag;   // 最后写入 0x5AA5：防止写到一半断电产生脏数据！
} Ota_Record_t;

/* 0x31 CMD_OTA_BEGIN 载荷 (18 字节) */
typedef struct {
    uint32_t session_id;
    uint16_t board_id;
    uint32_t fw_version;
    uint32_t image_size;
    uint32_t image_crc32;
} Ota_BeginPayload_t;

/* 0x32 CMD_OTA_DATA 头部 (8 字节 + 紧随其后的 1~128 字节固件数据) */
typedef struct {
    uint32_t session_id;
    uint32_t offset;
} Ota_DataHeader_t;

/* 0x33 CMD_OTA_END 载荷 (4 字节) */
typedef struct {
    uint32_t session_id;
} Ota_EndPayload_t;

/* 0x3F CMD_OTA_ACK 载荷 (12 字节) */
typedef struct {
    uint8_t  req_cmd;        // 应答的是哪条命令 (0x30~0x33)
    uint8_t  req_seq;        // 对应的请求帧 SEQ
    uint8_t  status;         // Ota_AckStatus_t
    uint32_t session_id;     // 当前会话 ID
    uint32_t next_offset;    // 期望收到的下一个偏移量
    uint8_t  boot_proto_ver; // Bootloader 协议版本
} Ota_AckPayload_t;
#pragma pack(pop)



#endif
