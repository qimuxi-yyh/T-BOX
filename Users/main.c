#include "stm32f1xx_hal.h"
#include "FreeRTOS.h"
#include "task.h"

#include "usart2.h"
#include "bsp_led.h"
#include "bsp_uart_dma.h"
#include "task_can.h"
#include "task_comm.h"
#include "task_ui.h"
#include "ota_metadata.h"




void SystemClock_Config(void);


int main(void)
{
    SCB->VTOR = APP_START_ADDR;
    __DSB();

    HAL_Init();

    SystemClock_Config();

    HAL_NVIC_SetPriorityGrouping(NVIC_PRIORITYGROUP_4);

    USART2_Init(115200);
    BSP_LED_Init();

    BSP_Uart1_DMA_Init(115200);


     /* 5. 打印开机欢迎标语 */
    printf("\r\n==============================================\r\n");
    printf("   STM32F103 T-Box System Baseline (M00)\r\n");
    printf("   Build Date: %s %s\r\n", __DATE__, __TIME__);
    printf("   System Core Clock: %u MHz\r\n", (unsigned int)(SystemCoreClock / 1000000));
    printf("==============================================\r\n");

   /* ---------------- 创建 FreeRTOS 四大核心任务 ---------------- */
    // 1. 串口协议解析任务 (优先级最高: 4, 栈 256 Words)
    xTaskCreate(Task_UartParser, "UartParser", 256, NULL, 4, NULL);

    // 2. 车辆工况仿真/CAN采集任务 (优先级次高: 3, 周期 20ms, 栈 256 Words)
    xTaskCreate(Task_CanAcquire, "CanAcquire", 256, NULL, 3, NULL);

    // 3. 遥测打包上报任务 (普通优先级: 2, 周期 100ms / 10Hz, 栈 256 Words)
    xTaskCreate(Task_TelemetryTx, "TelemetryTx", 256, NULL, 2, NULL);
    
    // 4. OLED 界面显示任务 (低优先级: 1, 周期 200ms, 栈 256 Words)
    xTaskCreate(Task_OledUi, "OledUi", 256, NULL, 1, NULL);
    printf("[INFO] All 4 Tasks Created. Starting Scheduler...\r\n");



    
    vTaskStartScheduler();
    while (1){}
}


void SystemClock_Config(void)
{
    RCC_OscInitTypeDef RCC_Osc = {0};
    RCC_ClkInitTypeDef RCC_Clk = {0};

    /* 配置 HSE 与 PLL */
    RCC_Osc.OscillatorType = RCC_OSCILLATORTYPE_HSE; /*选择外部高速晶振*/
    RCC_Osc.HSEState = RCC_HSE_ON; 
    RCC_Osc.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
    RCC_Osc.HSIState = RCC_HSI_ON;  /*内部高速时钟*/

    RCC_Osc.PLL.PLLState = RCC_PLL_ON;
    RCC_Osc.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    RCC_Osc.PLL.PLLMUL = RCC_PLL_MUL9;  // 8MHz * 9 = 72MHz
    if(HAL_RCC_OscConfig(&RCC_Osc) != HAL_OK)
    {
        while(1);
    }

    /* 配置系统各总线分频系数 */
    RCC_Clk.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                                  RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    RCC_Clk.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    RCC_Clk.AHBCLKDivider = RCC_SYSCLK_DIV1; //72m
    RCC_Clk.APB1CLKDivider = RCC_HCLK_DIV2; //36m
    RCC_Clk.APB2CLKDivider = RCC_HCLK_DIV1; //72m

    if(HAL_RCC_ClockConfig(&RCC_Clk, FLASH_LATENCY_2) != HAL_OK)
    {
        while(1);
    }

}




/**
 * @brief 堆栈溢出钩子函数
 */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    printf("\r\n[FATAL] Stack Overflow detected in task: %s!\r\n", pcTaskName);
    taskDISABLE_INTERRUPTS();
    for (;;);
}



void vApplicationMallocFailedHook(void)
{
    printf("\r\n[FATAL] pvPortMalloc failed (Out of Memory)!\r\n");
    taskDISABLE_INTERRUPTS();
    for (;;);
}




