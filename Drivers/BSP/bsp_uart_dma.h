#ifndef __BSP_UART_DMA_H
#define __BSP_UART_DMA_H

#include "stm32f1xx_hal.h"
#include "ring_buffer.h"
#include <stdbool.h>


#define USART1_DMA_RX_BUF_SIZE      256   // DMA 硬件循环接收缓冲区大小

#define USART1_APP_RING_BUF_SIZE    1024  // 供应用层解包消费的环形队列大小


/* 外部可访问的句柄与环形队列 */
extern UART_HandleTypeDef huart1;
extern RingBuffer_t g_uart1_rx_rb;


/* 初始化与发送接口 */
void BSP_Uart1_DMA_Init(uint32_t baudrate);
bool BSP_Uart1_Transmit_DMA(const uint8_t *data, uint16_t length);

/* 中断处理核心函数（供 stm32f1xx_it.c 调用） */
void BSP_Uart1_RxCheck_FromISR(void);
void BSP_Uart1_TxCpltCallback_FromISR(void);

#endif
