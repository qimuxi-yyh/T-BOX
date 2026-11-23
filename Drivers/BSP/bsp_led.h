#ifndef __BSP_LED_H
#define __BSP_LED_H

#include "stm32f1xx_hal.h"

/* PC13 驱动接口 */
void BSP_LED_Init(void);
void BSP_LED_On(void);
void BSP_LED_Off(void);
void BSP_LED_Toggle(void);




#endif
