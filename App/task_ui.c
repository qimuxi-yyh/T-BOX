#include "task_ui.h"
#include "task_can.h"
#include "bsp_oled.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>

/**
 * @brief 200ms 周期 UI 任务（为 M04 OLED 刷屏做准备）
 */
void Task_OledUi(void *pvParameters)
{
    /* 初始化软件 I2C 与 OLED */
    BSP_OLED_Init();


    TickType_t xLastWakeTime = xTaskGetTickCount();
    TBox_TelemetryPayload_t ui_data;
    char str_buf[24];



    for (;;)
    {
        /* 1. 获取最新车况快照 (线程安全) */
        Telemetry_GetSnapshot(&ui_data);

        /* 2. 显存清屏并重新绘制 */
        OLED_Clear();

        // 顶部标题
        OLED_ShowString(0, 0, "=== T-BOX DASH ===", 8, 1);

        // 第 2 行：实时车速
        snprintf(str_buf, sizeof(str_buf), "SPD:%3u km/h", ui_data.vehicle_speed);
        OLED_ShowString(0, 16, str_buf, 8, 1);

        // 第 3 行：发动机转速
        snprintf(str_buf, sizeof(str_buf), "RPM:%4u", ui_data.engine_rpm);
        OLED_ShowString(0, 28, str_buf, 8, 1);

        // 第 4 行：水温与电池电压
        snprintf(str_buf, sizeof(str_buf), "TMP:%2d C  BAT:%.1fV", 
                 ui_data.coolant_temp, (float)ui_data.battery_mv / 1000.0f);
        OLED_ShowString(0, 40, str_buf, 8, 1);

        // 第 5 行：动态动力/车速进度条 (车速 0~120 比例映射)
        uint8_t bar_val = (ui_data.vehicle_speed > 120) ? 100 : (ui_data.vehicle_speed * 100 / 120);
        OLED_DrawProgressBar(0, 54, 128, 8, bar_val);

        /* 3. 整屏推送到屏幕 */
        OLED_Refresh();
        
        /* 200ms 周期执行 (5Hz 刷新率，视觉非常平滑) */
        vTaskDelayUntil(&xLastWakeTime, pdMS_TO_TICKS(200));
    }
}
