#ifndef __APP_INFO_H
#define __APP_INFO_H

#include <stdint.h>
#include <stdbool.h>

/* 当前 App 固件版本号：0x00010000 代表 v1.0.0 (升级测试时可改成 0x00010001) */
#define APP_FW_VERSION    0x00010000UL

/* 检查并确认试运行状态（若当前为 TRIAL，则写入 CONFIRMED 并开启自检状态） */
void App_ConfirmBootIfNeeded(void);

/* 查询当前 App 是否已完成启动确认 (1:已确认, 0:未确认) */
uint8_t App_IsBootConfirmed(void);

#endif /* __APP_INFO_H */