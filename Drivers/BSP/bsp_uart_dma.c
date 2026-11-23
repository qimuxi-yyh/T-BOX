#include "bsp_uart_dma.h"
#include "Legacy/stm32_hal_legacy.h"
#include "stm32f103xb.h"
#include "stm32f1xx_hal_cortex.h"
#include "stm32f1xx_hal_dma.h"
#include "stm32f1xx_hal_gpio.h"
#include "stm32f1xx_hal_rcc.h"
#include "stm32f1xx_hal_uart.h"
#include <stdint.h>
#include <string.h>

UART_HandleTypeDef huart1;

DMA_HandleTypeDef hdma_usart1_rx;
DMA_HandleTypeDef hdma_usart1_tx;

/* DMA 硬件直接写入的缓冲区 */
static uint8_t s_dma_rx_buf[USART1_DMA_RX_BUF_SIZE];

/* 软件环形队列存储区（供应用层慢慢解包） */
static uint8_t s_app_rb_storage[USART1_APP_RING_BUF_SIZE];
RingBuffer_t   g_uart1_rx_rb;


/* 上一次读取 DMA 缓冲区的位置游标（双指针追赶算法） */
static volatile uint16_t s_last_rx_pos = 0;

/* 发送繁忙标志位（后续配合信号量使用） */
static volatile bool s_tx_busy = false;


void BSP_Uart1_DMA_Init(uint32_t baudrate)
{
    /* 1. 初始化供应用层使用的 RingBuffer */
    RingBuffer_Init(&g_uart1_rx_rb, s_app_rb_storage, USART1_APP_RING_BUF_SIZE);
    s_last_rx_pos = 0;
    s_tx_busy = false;

    /* 2. 开启时钟 */
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USART1_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();

    GPIO_InitTypeDef gpio = {0};

    /* 3. GPIO 引脚配置：PA9 -> TX, PA10 -> RX */
    gpio.Pin = GPIO_PIN_9;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Speed = GPIO_SPEED_HIGH;
    HAL_GPIO_Init(GPIOA, &gpio);

    gpio.Pin = GPIO_PIN_10;
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(GPIOA, &gpio);

    /* 4. 配置 USART1_RX 的 DMA1_Channel5（循环模式 Circular） */
    hdma_usart1_rx.Instance = DMA1_Channel5;
    hdma_usart1_rx.Init.Direction = DMA_PERIPH_TO_MEMORY; //外设到内存
    hdma_usart1_rx.Init.PeriphInc = DMA_PINC_DISABLE;  //外设地址不自动递增
    hdma_usart1_rx.Init.MemInc = DMA_MINC_ENABLE;    //开启内存地址递增
    hdma_usart1_rx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE; //外设数据对齐 1 字节（8bit）
    hdma_usart1_rx.Init.MemDataAlignment = DMA_MDATAALIGN_BYTE;
    hdma_usart1_rx.Init.Mode = DMA_CIRCULAR;  // 核心：循环接收，永不停机
    hdma_usart1_rx.Init.Priority = DMA_PRIORITY_VERY_HIGH;

    HAL_DMA_Init(&hdma_usart1_rx);
    __HAL_LINKDMA(&huart1, hdmarx, hdma_usart1_rx);

    /* 5. 配置 USART1_TX 的 DMA1_Channel4（普通模式 Normal） */
    hdma_usart1_tx.Instance = DMA1_Channel4;
    hdma_usart1_tx.Init.Direction = DMA_MEMORY_TO_PERIPH;  //内存到外设
    hdma_usart1_tx.Init.PeriphInc = DMA_PINC_DISABLE;
    hdma_usart1_tx.Init.MemInc = DMA_MINC_ENABLE;
    hdma_usart1_tx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    hdma_usart1_tx.Init.MemDataAlignment = DMA_MDATAALIGN_BYTE;
    hdma_usart1_tx.Init.Mode = DMA_NORMAL;   /*发完即停*/
    hdma_usart1_tx.Init.Priority = DMA_PRIORITY_MEDIUM;
    HAL_DMA_Init(&hdma_usart1_tx);
    __HAL_LINKDMA(&huart1, hdmatx, hdma_usart1_tx);


    /* 6. 配置串口基本参数 */
    huart1.Instance = USART1;
    huart1.Init.BaudRate = baudrate;
    huart1.Init.Mode = UART_MODE_TX_RX;
    huart1.Init.StopBits = UART_STOPBITS_1;
    huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    huart1.Init.WordLength = UART_WORDLENGTH_8B;
    huart1.Init.OverSampling = UART_OVERSAMPLING_16;
    huart1.Init.Parity = UART_PARITY_NONE;

    HAL_UART_Init(&huart1);

    /* 7. 中断优先级配置（在 NVIC 4位抢占模式下，设为 6，低于 FreeRTOS 最大系统调用 5） */
    HAL_NVIC_SetPriority(USART1_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(USART1_IRQn);

    HAL_NVIC_SetPriority(DMA1_Channel5_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel5_IRQn);

    HAL_NVIC_SetPriority(DMA1_Channel4_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel4_IRQn);

    /* 8. 开启空闲中断 (IDLE)，并启动 DMA 循环接收 */
    __HAL_UART_ENABLE_IT(&huart1, UART_IT_IDLE);
    HAL_UART_Receive_DMA(&huart1, s_dma_rx_buf, USART1_DMA_RX_BUF_SIZE);

}



/**
 * @brief 核心数据追赶算法：从 DMA 硬件缓冲区提取新到的数据灌入 RingBuffer
 * @note  在 USART1 空闲中断、DMA 半满中断、DMA 满中断时均调用此函数
 */
void BSP_Uart1_RxCheck_FromISR(void)
{
    /* 计算 DMA 当前写入指针位置 (总大小 - 剩余计数器) */
    uint16_t curr_pos = USART1_DMA_RX_BUF_SIZE - (uint16_t)__HAL_DMA_GET_COUNTER(&hdma_usart1_rx);

    if (curr_pos != s_last_rx_pos)
    {
        if (curr_pos > s_last_rx_pos)
        {
            /* 1. 未发生回绕：直接搬运中间新产生的这截数据 */
            RingBuffer_WriteBlock(&g_uart1_rx_rb, &s_dma_rx_buf[s_last_rx_pos], curr_pos - s_last_rx_pos);
        }
        else
        {
            /* 2. 发生了 DMA 循环回绕：先搬运前半截（到数组末尾），再搬运后半截（从开头到当前） */
            RingBuffer_WriteBlock(&g_uart1_rx_rb, &s_dma_rx_buf[s_last_rx_pos], USART1_DMA_RX_BUF_SIZE - s_last_rx_pos);
            if (curr_pos > 0)
            {
                RingBuffer_WriteBlock(&g_uart1_rx_rb, &s_dma_rx_buf[0], curr_pos);
            }
        }
        s_last_rx_pos = curr_pos; // 游标跟进
    }
}

/**
 * @brief DMA 异步发送
 */
bool BSP_Uart1_Transmit_DMA(const uint8_t *data, uint16_t length)
{
    if (s_tx_busy || length == 0)
    {
        return false;
    }

    s_tx_busy = true;

    if (HAL_UART_Transmit_DMA(&huart1, (uint8_t *)data, length) != HAL_OK)
    {
        s_tx_busy = false;
        return false;
    }

    return true;
}

/**
 * @brief DMA 发送完成回调
 */
void BSP_Uart1_TxCpltCallback_FromISR(void)
{
    s_tx_busy = false;
}
