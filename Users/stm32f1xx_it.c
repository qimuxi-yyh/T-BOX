#include "stm32f1xx_hal.h"
#include "stm32f1xx_it.h"
#include "FreeRTOS.h"
#include "task.h"

#include "bsp_uart_dma.h"
extern DMA_HandleTypeDef hdma_usart1_rx;
extern DMA_HandleTypeDef hdma_usart1_tx;


extern void xPortSysTickHandler(void);

void NMI_Handler(void)
{
}

void HardFault_Handler(void)
{
    for (;;) {}
}

void MemManage_Handler(void)
{
    for (;;) {}
}

void BusFault_Handler(void)
{
    for (;;) {}
}

void UsageFault_Handler(void)
{
    for (;;) {}
}

void DebugMon_Handler(void)
{
}

void SysTick_Handler(void)
{
    
    HAL_IncTick();

    
    if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED)
    {
        xPortSysTickHandler();
    }
}



/**
 * @brief USART1 全局中断服务函数（监听空闲中断 IDLE）
 */
void USART1_IRQHandler(void)
{
    /* 检查是否为空闲中断 */
    if (__HAL_UART_GET_FLAG(&huart1, UART_FLAG_IDLE) != RESET)
    {
        __HAL_UART_CLEAR_IDLEFLAG(&huart1); // 清除 IDLE 标志位
        BSP_Uart1_RxCheck_FromISR();        // 立即追赶并提取这包数据！
    }
    HAL_UART_IRQHandler(&huart1);
}

/**
 * @brief DMA1 通道 5 中断（USART1_RX 半满和全满中断）
 */
void DMA1_Channel5_IRQHandler(void)
{
    BSP_Uart1_RxCheck_FromISR();            // 回绕前及时搬走数据，防止被覆写
    HAL_DMA_IRQHandler(&hdma_usart1_rx);
}

/**
 * @brief DMA1 通道 4 中断（USART1_TX 发送完成）
 */
void DMA1_Channel4_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_usart1_tx);
    
}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart == &huart1)
    {
        BSP_Uart1_TxCpltCallback_FromISR();
    }
}
