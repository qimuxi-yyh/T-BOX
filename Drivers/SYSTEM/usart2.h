#ifndef __USART2_H
#define __USART2_H

#include "stm32f1xx_hal.h"
#include <stdio.h>



/* USART2 初始化函数：配置 PA2(TX)、PA3(RX)，波特率 115200 8N1 */
void USART2_Init(uint32_t baudrate);


#endif 
