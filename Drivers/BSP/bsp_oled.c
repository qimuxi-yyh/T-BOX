
#include "bsp_oled.h"
#include "oled_font.h"
#include "stm32f103xb.h"
#include "stm32f1xx_hal_gpio.h"
#include "stm32f1xx_hal_rcc.h"
#include <stdint.h>
#include <string.h>

/* SSD1306 默认从机写地址 */
#define OLED_SLAVE_ADDR      0x78

/* ---------------- 极速 GPIO 寄存器宏定义 ---------------- */
#define OLED_SCL_HIGH()      (GPIOB->BSRR = GPIO_PIN_6)
#define OLED_SCL_LOW()       (GPIOB->BRR  = GPIO_PIN_6)
#define OLED_SDA_HIGH()      (GPIOB->BSRR = GPIO_PIN_7)
#define OLED_SDA_LOW()       (GPIOB->BRR  = GPIO_PIN_7)
#define OLED_SDA_READ()      ((GPIOB->IDR & GPIO_PIN_7) != 0)


/* 1024 字节本地显存 (8 页, 每页 128 列) */
static uint8_t s_gram[8][128];

/* 极短延时 (72MHz 下微调时钟脉宽，保证时序稳定) */
static inline void I2C_Delay(void)
{
    for(volatile uint8_t i = 0; i < 8; i++)
    {
        __NOP();
    }
}

/* 产生 I2C 起始信号 */
static void I2C_Start(void)
{
    OLED_SDA_HIGH();
    OLED_SCL_HIGH();
    I2C_Delay();
    OLED_SDA_LOW();
    I2C_Delay();
    OLED_SCL_LOW();
}

/* 产生 I2C 停止信号 */
static void I2C_Stop(void)
{
    OLED_SDA_LOW();
    I2C_Delay();
    OLED_SCL_HIGH();
    I2C_Delay();
    OLED_SDA_HIGH();
    I2C_Delay();
}

/* 发送一个字节并等待从机 ACK */
static void I2C_WriteByte(uint8_t byte)
{
    for(uint8_t i = 0; i < 8; i++)
    {
        if(byte & 0x80)
        {
            OLED_SDA_HIGH();
        }
        else
        {
            OLED_SDA_LOW();
        }

        byte <<= 1;

        I2C_Delay();
        OLED_SCL_HIGH();
        I2C_Delay();
        OLED_SCL_LOW();

    }

    /* 第 9 个时钟释放总线，读取 ACK */
    OLED_SDA_HIGH(); // ① 单片机松开 SDA，把总线控制权让给 OLED（释放总线）
    I2C_Delay();  // ② 留出建立时间，等上拉电阻或 OLED 把 SDA 电平稳定下来
    OLED_SCL_HIGH();  // ③ 拉高第 9 个时钟：告诉 OLED “现在把你的 ACK 状态放到线上
    I2C_Delay();  // ④ 保持高电平脉宽（如果要读 ACK，就在这里读取 SDA）
    OLED_SCL_LOW();  // ⑤ 拉低第 9 个时钟：第 9 位结束，OLED 也会跟着松开 SDA，准备下一字节
}

/* 写一条控制命令到 SSD1306 */
static void OLED_WriteCmd(uint8_t cmd)
{
    I2C_Start();
    I2C_WriteByte(OLED_SLAVE_ADDR);
    I2C_WriteByte(0x00); // 0x00 代表接下来是命令
    I2C_WriteByte(cmd);
    I2C_Stop();
}


/* ---------------- 基础初始化与图形库 ---------------- */

void BSP_OLED_Init(void)
{
    /* 1. 使能 GPIOB 时钟 */
    __HAL_RCC_GPIOB_CLK_ENABLE();

    GPIO_InitTypeDef gpio = {0};

    gpio.Pin = GPIO_PIN_6 | GPIO_PIN_7;
    gpio.Mode = GPIO_MODE_OUTPUT_OD;
    gpio.Pull = GPIO_PULLUP;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;

    HAL_GPIO_Init(GPIOB, &gpio);

    OLED_SCL_HIGH();
    OLED_SDA_HIGH();
    HAL_Delay(50); // 等待屏幕上电稳定

    /* 3. SSD1306 经典上电初始化指令序列 */
    static const uint8_t init_cmds[] = {
        0xAE,       // 关闭显示
        0xD5, 0x80, // 设置显示时钟分频
        0xA8, 0x3F, // 复用率 64
        0xD3, 0x00, // 显示偏移 0
        0x40,       // 起始行 0
        0x8D, 0x14, // 开启内部电荷泵 (至关重要)
        0x20, 0x00, // 水平寻址模式 (方便 1024 字节连续快速刷屏)
        0xA1,       // 段重映射 (左右翻转正常方向)
        0xC8,       // 行扫描输出方向 (上下翻转正常方向)
        0xDA, 0x12, // COM 引脚硬件配置
        0x81, 0xCF, // 对比度调节
        0xD9, 0xF1, // 预充电周期
        0xDB, 0x40, // VCOMH 脱扣电平
        0xA4,       // 全局显示开启跟随 RAM
        0xA6,       // 正常显示 (非反相)
        0xAF        // 打开显示
    };

    for(uint8_t i = 0; i < sizeof(init_cmds); i++)
    {
        OLED_WriteCmd(init_cmds[i]);
    }

    OLED_Clear();
    OLED_Refresh();
}

void OLED_Clear(void)
{
    memset(s_gram, 0 , sizeof(s_gram));
}

void OLED_Refresh(void)
{
    /* 1. 设置列地址范围 0~127 */
    OLED_WriteCmd(0x21);
     OLED_WriteCmd(0);
    OLED_WriteCmd(127);

    /* 2. 设置页地址范围 0~7 */
    OLED_WriteCmd(0x22);
    OLED_WriteCmd(0);
    OLED_WriteCmd(7);

    /* 3. 一次性连续发送 1024 字节数据流 */
    I2C_Start();
    I2C_WriteByte(OLED_SLAVE_ADDR);
    I2C_WriteByte(0x40); // 0x40 代表接下来全部是显存数据

    for (uint8_t page = 0; page < 8; page++)
    {
        for (uint8_t col = 0; col < 128; col++)
        {
            I2C_WriteByte(s_gram[page][col]);
        }
    }
    I2C_Stop();
}

void OLED_DrawPixel(uint8_t x, uint8_t y, uint8_t color)
{
    if (x >= OLED_WIDTH || y >= OLED_HEIGHT) return;
    if (color)
    {
        s_gram[y / 8][x] |= (1 << (y % 8));
    }
    else
    {
        s_gram[y / 8][x] &= ~(1 << (y % 8));
    }
}


void OLED_ShowChar(uint8_t x, uint8_t y, char ch, uint8_t size, uint8_t color)
{
    if (ch < ' ' || ch > '~') ch = ' ';
    uint8_t c_idx = ch - ' ';

    for (uint8_t i = 0; i < 6; i++)
    {
        uint8_t line = g_oled_font_6x8[c_idx][i];
        for (uint8_t m = 0; m < 8; m++)
        {
            uint8_t pixel = (line & (1 << m)) ? color : !color;
            if (size == 16)
            {
                /* 2 倍放大渲染为 12x16 大字符 */
                OLED_DrawPixel(x + i * 2,     y + m * 2,     pixel);
                OLED_DrawPixel(x + i * 2 + 1, y + m * 2,     pixel);
                OLED_DrawPixel(x + i * 2,     y + m * 2 + 1, pixel);
                OLED_DrawPixel(x + i * 2 + 1, y + m * 2 + 1, pixel);
            }
            else
            {
                OLED_DrawPixel(x + i, y + m, pixel);
            }
        }
    }
}

void OLED_ShowString(uint8_t x, uint8_t y, const char *str, uint8_t size, uint8_t color)
{
    uint8_t dx = (size == 16) ? 12 : 6;
    while (*str)
    {
        if (x + dx > OLED_WIDTH)
        {
            x = 0;
            y += (size == 16) ? 16 : 8;
            if (y >= OLED_HEIGHT) break;
        }
        OLED_ShowChar(x, y, *str++, size, color);
        x += dx;
    }
}

void OLED_DrawProgressBar(uint8_t x, uint8_t y, uint8_t width, uint8_t height, uint8_t progress)
{
    if (progress > 100) progress = 100;
    // 绘制外边框
    for (uint8_t i = 0; i < width; i++)
    {
        OLED_DrawPixel(x + i, y, 1);
        OLED_DrawPixel(x + i, y + height - 1, 1);
    }
    for (uint8_t j = 0; j < height; j++)
    {
        OLED_DrawPixel(x, y + j, 1);
        OLED_DrawPixel(x + width - 1, y + j, 1);
    }
    // 填充内部进度实心条
    uint8_t fill_w = (uint8_t)((uint32_t)(width - 4) * progress / 100);
    for (uint8_t i = 0; i < width - 4; i++)
    {
        for (uint8_t j = 0; j < height - 4; j++)
        {
            OLED_DrawPixel(x + 2 + i, y + 2 + j, (i < fill_w) ? 1 : 0);
        }
    }
}