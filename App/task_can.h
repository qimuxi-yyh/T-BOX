#ifndef __TASK_CAN_H
#define __TASK_CAN_H

#include "tbox_protocol.h"

/* 获取最新的车辆遥测快照数据（线程安全） */
void Telemetry_GetSnapshot(TBox_TelemetryPayload_t *out_snapshot);
/* 20ms 周期工况仿真与采集任务 */
void Task_CanAcquire(void *pvParameters);


#endif
