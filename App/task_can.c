#include "task_can.h"
#include "FreeRTOS.h"
#include "portmacro.h"
#include "stddef.h"
#include "task.h"
#include "semphr.h"
#include <math.h>

/* 全局车辆遥测数据快照 */
static TBox_TelemetryPayload_t latest_telemetry = {
    .uptime_ms = 0,
    .engine_rpm = 800,
    .vehicle_speed = 0,
    .coolant_temp = 85,
    .battery_mv = 12600,
    .can_rx_count = 0,
    .can_err_count = 0
};


/* 互斥锁保护共享数据 */
static  SemaphoreHandle_t telemetry_mutex = NULL;

void Telemetry_GetSnapshot(TBox_TelemetryPayload_t *out_snapshot)
{
    if (out_snapshot == NULL) return;

    if(telemetry_mutex != NULL)
    {
        /*获取🔒*/
        xSemaphoreTake(telemetry_mutex, portMAX_DELAY);
        *out_snapshot = latest_telemetry;
        xSemaphoreGive(telemetry_mutex);
    }
    else
    {
        /* 锁尚未就绪时的保底拷贝 */
        *out_snapshot = latest_telemetry;
    }
}


/**
 * @brief 20ms 周期执行：模拟生成逼真的车辆加速、减速正弦波曲线
 */
void Task_CanAcquire(void *pvParameters)
{
    /*创建🔒*/
    telemetry_mutex = xSemaphoreCreateMutex();
    TickType_t xLastWakeTime = xTaskGetTickCount();

    float phase = 0.0f;

    for(;;)
    {
        /* 1. 模拟车速与转速的动态正弦波波动 */
        phase += 0.02f;
        if (phase > 6.283185f) phase -= 6.283185f;
         // 车速在 30 ~ 90 km/h 之间波动
        uint8_t sim_spd = (uint8_t)(60.0f + 30.0f * sinf(phase));
        // 转速在 1500 ~ 3500 RPM 之间波动
        uint16_t sim_rpm = (uint16_t)(2500.0f + 1000.0f * sinf(phase));

        /* 2. 更新最新数据快照 */
        xSemaphoreTake(telemetry_mutex, portMAX_DELAY);
        latest_telemetry.uptime_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
        latest_telemetry.engine_rpm = sim_rpm;
        latest_telemetry.vehicle_speed = sim_spd;
        latest_telemetry.coolant_temp = 85;   // 85°C
        latest_telemetry.battery_mv = 12600;  // 12.6V
        latest_telemetry.can_rx_count += 2;   // 模拟 CAN 帧计数器递增
        xSemaphoreGive(telemetry_mutex);

        vTaskDelayUntil(&xLastWakeTime, pdMS_TO_TICKS(20));
    }
}
 
