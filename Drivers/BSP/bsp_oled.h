#ifndef __BSP_OLED_H
#define __BSP_OLED_H
#include "stm32f1xx_hal.h"
#include <stdint.h>
#define OLED_WIDTH   128
#define OLED_HEIGHT  64


/* 初始化软件 I2C 引脚及 SSD1306 控制器 */
void BSP_OLED_Init(void);

/* 清空显存缓冲区 */
void OLED_Clear(void);

/* 将 1024 字节显存推送到屏幕 (整屏刷新) */
void OLED_Refresh(void);

void OLED_DrawPixel(uint8_t x, uint8_t y, uint8_t color);


/* 显示单个字符与字符串 (size 支持 8 或 16) */
void OLED_ShowChar(uint8_t x, uint8_t y, char ch, uint8_t size, uint8_t color);
void OLED_ShowString(uint8_t x, uint8_t y, const char *str, uint8_t size, uint8_t color);


/* 绘制进度条 (x, y, 宽度, 高度, 进度 0~100) */
void OLED_DrawProgressBar(uint8_t x, uint8_t y, uint8_t width, uint8_t height, uint8_t progress);

#endif