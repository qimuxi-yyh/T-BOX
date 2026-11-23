# T-Box 双芯片 OTA 实现手册

[项目框架](TBox_双芯片OTA项目框架.md)定义模块和协议。本手册按 M00–M11 拆成操作步骤，每通过一项验收再往下走。M00 提供完整的 main.c。其余阶段给出要新建的文件、实现顺序和验证方法。

~~~text
M00 STM32 跑起来
 → M01 协议和环形缓冲
 → M02 PC 与 STM32 通过串口收发
 → M03 模拟遥测和灯控
 → M04 OLED
 → M05 PC 给 STM32 升级
 → M06 ESP32 接管串口
 → M07 遥测上云和远程灯控
 → M08 云端升级 STM32
 → M09 升级 ESP32 自身
 → M10 接入真实 CAN
 → M11 恢复 STM32 旧版本
~~~

## M00 · 给 STM32 建立可验证的基线

### 1. 打开当前目标

在 Keil 打开 [stm32f103.uvprojx](Projects/MDK-ARM/stm32f103.uvprojx)，选中 **Template**，芯片是 STM32F103C8。此时链接地址仍是 **0x08000000**，IROM1 大小 0x10000。M05 才为 Bootloader 重定位 App。

我先采用 **HSI 8 MHz**，方便在没确认晶振时验证板子。确认板上是 **8 MHz HSE 晶振**后，再把代码开头的 TBOX_USE_HSE_8MHZ 改为 1，并确认 HAL 配置中的 HSE_VALUE 为 8000000。这个分支的 HCLK、PCLK1、PCLK2 分别为 72、36、72 MHz。当前工程的 USART2 日志使用 PCLK1，后续 USART1 使用 PCLK2。以运行时日志和实测为准。[ST STM32F103x8/xB 数据手册](https://www.st.com/resource/en/datasheet/stm32f103c8.pdf)

### 2. 接线

| STM32 | 连接 | 用途 |
| --- | --- | --- |
| PA13、PA14、GND | ST-Link SWDIO、SWCLK、GND | 下载与调试。按调试器要求连接电压参考。 |
| PA2（USART2 TX） | 3.3 V USB-TTL 的 RXD | 启动日志。 |
| PA3（USART2 RX） | 3.3 V USB-TTL 的 TXD，可省略 | M00 只需读日志。 |
| GND | USB-TTL GND | 共地。 |
| PC13 | 板载 LED | 示例按低电平亮写，先核对实际板型。 |

板子由自身的正常电源供电。调试串口先用 **115200、8N1、无流控**。

### 3. 替换 Users/main.c

将下面整段复制到 [Users/main.c](Users/main.c)。沿用现成的 [SysTick_Handler](Users/stm32f1xx_it.c)，它先更新 HAL Tick，再在调度器运行时调用 FreeRTOS Tick。保留现成的 SVC 和 PendSV 映射。这份示例使用已启用的 vTaskDelay()，在目前的 [FreeRTOS 配置](Users/FreeRTOSConfig.h) 下可直接编译。

~~~c
#include "stm32f1xx_hal.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>

/* Change to 1 after confirming the board has an 8 MHz HSE crystal. */
#define TBOX_USE_HSE_8MHZ  0
#define TBOX_FW_VERSION    "0.1.0-m00"
#define LED_PORT           GPIOC
#define LED_PIN            GPIO_PIN_13

static UART_HandleTypeDef s_debug_uart;
volatile uint32_t g_m00_fault;

static void StopWithFault(uint32_t code)
{
    g_m00_fault = code;
    __disable_irq();
    for (;;) {
        __NOP();
    }
}

static HAL_StatusTypeDef BoardClock_Init(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};

    clk.ClockType = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK |
                    RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.AHBCLKDivider = RCC_SYSCLK_DIV1;
    clk.APB2CLKDivider = RCC_HCLK_DIV1;

#if TBOX_USE_HSE_8MHZ
    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    osc.HSEState = RCC_HSE_ON;
    osc.PLL.PLLState = RCC_PLL_ON;
    osc.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    osc.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
    osc.PLL.PLLMUL = RCC_PLL_MUL9;
    clk.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    clk.APB1CLKDivider = RCC_HCLK_DIV2;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        return HAL_ERROR;
    }
    return HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_2);
#else
    osc.OscillatorType = RCC_OSCILLATORTYPE_HSI;
    osc.HSIState = RCC_HSI_ON;
    osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    osc.PLL.PLLState = RCC_PLL_NONE;
    clk.SYSCLKSource = RCC_SYSCLKSOURCE_HSI;
    clk.APB1CLKDivider = RCC_HCLK_DIV1;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        return HAL_ERROR;
    }
    return HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_0);
#endif
}

static void BoardLed_Init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOC_CLK_ENABLE();
    HAL_GPIO_WritePin(LED_PORT, LED_PIN, GPIO_PIN_SET);
    gpio.Pin = LED_PIN;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(LED_PORT, &gpio);
}

static HAL_StatusTypeDef DebugUart_Init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USART2_CLK_ENABLE();

    gpio.Pin = GPIO_PIN_2;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOA, &gpio);

    gpio.Pin = GPIO_PIN_3;
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(GPIOA, &gpio);

    s_debug_uart.Instance = USART2;
    s_debug_uart.Init.BaudRate = 115200U;
    s_debug_uart.Init.WordLength = UART_WORDLENGTH_8B;
    s_debug_uart.Init.StopBits = UART_STOPBITS_1;
    s_debug_uart.Init.Parity = UART_PARITY_NONE;
    s_debug_uart.Init.Mode = UART_MODE_TX_RX;
    s_debug_uart.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    s_debug_uart.Init.OverSampling = UART_OVERSAMPLING_16;
    return HAL_UART_Init(&s_debug_uart);
}

static void DebugUart_LogStart(void)
{
    char line[112];
    int len;

    len = snprintf(line, sizeof(line),
                   "TBox %s, HCLK=%lu Hz, PCLK1=%lu Hz, PCLK2=%lu Hz\r\n",
                   TBOX_FW_VERSION,
                   (unsigned long)HAL_RCC_GetHCLKFreq(),
                   (unsigned long)HAL_RCC_GetPCLK1Freq(),
                   (unsigned long)HAL_RCC_GetPCLK2Freq());
    if ((len <= 0) || ((size_t)len >= sizeof(line))) {
        StopWithFault(3U);
    }
    if (HAL_UART_Transmit(&s_debug_uart, (uint8_t *)line,
                          (uint16_t)len, 100U) != HAL_OK) {
        StopWithFault(3U);
    }
}

static void HeartbeatTask(void *argument)
{
    (void)argument;
    for (;;) {
        HAL_GPIO_TogglePin(LED_PORT, LED_PIN);
        vTaskDelay(pdMS_TO_TICKS(1000U));
    }
}

void vApplicationMallocFailedHook(void)
{
    StopWithFault(4U);
}

void vApplicationStackOverflowHook(TaskHandle_t task, char *task_name)
{
    (void)task;
    (void)task_name;
    StopWithFault(5U);
}

int main(void)
{
    SystemCoreClockUpdate();
    HAL_Init();
    HAL_NVIC_SetPriorityGrouping(NVIC_PRIORITYGROUP_4);

    if (BoardClock_Init() != HAL_OK) {
        StopWithFault(1U);
    }
    BoardLed_Init();
    if (DebugUart_Init() != HAL_OK) {
        StopWithFault(2U);
    }
    DebugUart_LogStart();

    if (xTaskCreate(HeartbeatTask, "heartbeat", 128U, NULL,
                    tskIDLE_PRIORITY + 1U, NULL) != pdPASS) {
        StopWithFault(4U);
    }
    vTaskStartScheduler();
    StopWithFault(6U);
    return 0;
}
~~~

128 是任务栈的 **字数**，在 Cortex-M3 上对应 512 字节。示例先在 main 打印一次启动日志，再创建心跳任务。串口发送通过 HAL_UART_Transmit()，串口重定向可以留到后面做。[FreeRTOS xTaskCreate](https://www.freertos.org/Documentation/02-Kernel/04-API-references/01-Task-creation/01-xTaskCreate)

### 4. 编译和上板验证

1. 用 Keil **Rebuild**。原模板的 FreeRTOSConfig.h 和 stm32f1xx_it.c 末尾若报缺换行，在两个文件的最后各补一个换行即可。
2. 打开串口助手，然后通过 ST-Link 下载到台架板并复位。默认分支应看到一行：

   ~~~text
   TBox 0.1.0-m00, HCLK=8000000 Hz, PCLK1=8000000 Hz, PCLK2=8000000 Hz
   ~~~

3. 看 PC13 是否约每秒翻转一次，完整亮灭周期约两秒。如果能进 Debug，可在 HeartbeatTask 下断点。连续运行一分钟，再按复位，确认启动日志重新出现且心跳恢复。
4. 记录 Keil Build Output 和 MAP。Flash 看 Code + RO-data + RW-data，静态 RAM 看 RW-data + ZI-data。ZI 包含 FreeRTOS 预留的 8 KiB 堆，任务可用堆和实际栈占用还要在运行时检查。

| 症状 | 优先检查 |
| --- | --- |
| 没有日志，LED 按周期闪 | USB-TTL RX 是否接 PA2，GND 是否共地，COM 口和波特率是否正确。先打开串口助手，再复位。 |
| 日志乱码 | 先回到默认 HSI 分支，核对串口参数与时钟日志，必要时用逻辑分析仪测 TX 位宽。 |
| 有日志，LED 停住 | 看实际 LED 引脚和极性。在调试器检查 HeartbeatTask、SysTick_Handler 和 g_m00_fault。 |
| 停在 StopWithFault | g_m00_fault 为 1 时查时钟初始化、2 查 UART 初始化、3 查格式化或发送、4 查任务分配、5 查栈溢出、6 查调度器异常返回。 |

**本次编译结果**：用当前工程的 ARMCC 5.06 在临时副本完整重编译，两种时钟配置都为 0 错误。8 条警告均来自模板中上述两处文件末尾缺换行。HSI 版占用 10,280 B Flash、9,616 B 静态 RAM，HSE 版占用 10,292 B Flash、9,616 B 静态 RAM。板上的时钟、LED 和串口仍按上面的步骤实测。

## M01 · 先在电脑上验证协议和缓冲区

1. 建立 Middlewares/Shared/crc16.c/.h、crc32.c/.h、tbox_protocol.c/.h，以及 Middlewares/RingBuffer/ring_buffer.c/.h。编解码用显式的字节读写函数，对外提供 Encode、ParserFeed、ParserReset，协议层里保持纯 C。
2. 分别实现 CRC16-MODBUS 和 CRC-32/ISO-HDLC。标准测试字符串 123456789 的校验值应分别为 **0x4B37** 和 **0xCBF43926**。CRC16 按小端附到帧尾，计算区间从 VER 到 PAYLOAD。
3. 先编码，再实现流式解析。按 **AA 55 → 固定头 → 载荷 → CRC** 推进。LEN 为 0 时直接读 CRC，LEN 超过 256 时重同步。解析器用有效帧回调把数据交给上层，解析失败后能接收下一帧。
4. RingBuffer 先用 1024 字节缓冲。写端维护写索引，读端维护读索引，选定并记录区分满和空的方法。满时丢新数据并累计溢出。串口接入后，检测到溢出时同步丢弃残帧、重置解析状态。避免让两个 ISR 同时更新写索引。
5. 编写一个电脑测试入口。测试完整帧、每次一个字节、两帧连发、噪声后跟帧、坏 CRC 后跟好帧、零长度以及超长 LEN。RingBuffer 另测空读、满写、跨数组末尾和序号回绕。

下面两帧可以直接交给串口助手发送，需选择十六进制发送：

| 用途 | 帧字节 |
| --- | --- |
| M02 版本查询，SEQ=1 | AA 55 01 12 01 00 00 4D 78 |
| M03 板载 LED 打开，SEQ=2 | AA 55 01 10 02 04 00 01 01 00 00 74 14 |

**验收**：两个 CRC 标准向量正确，分段输入和连发的解析结果等同于逐帧输入，坏帧后的好帧能正常交付。

## M02 · USART1 DMA 与电脑闭环

1. 建立 Drivers/BSP/bsp_uart1.c/.h。用 USB-TTL 的 RX 接 PA9，TX 接 PA10，双方共地。PA2 的日志与 PA9 的二进制协议使用不同串口，USB-TTL 在两者间切换时注意改接线。
2. 先用轮询收发完成 0x12 版本查询。按框架里 0x13 的载荷回应，在电脑确认回包 CRC、版本和 reply_seq。M05 接入升级记录前先将 boot_confirmed 设为 0。第一层验证通过后，再改 RX DMA。
3. RX DMA 用 DMA1 Ch5 循环模式，先用 256 字节 DMA 缓冲。当前 HAL 库有 HAL_UARTEx_ReceiveToIdle_DMA()，用它启动接收。在 USART1 与 DMA 的 IRQ 中交给相应 HAL handler，再在 HAL_UARTEx_RxEventCallback() 统一处理 HT、TC 和 IDLE。Size 表示缓冲中的新位置，可能等于缓冲长度，需处理末尾回绕及同位置重复事件。两路 IRQ 用相同抢占优先级，若回调唤醒 RTOS 任务，用数值 5 或更低紧迫性的优先级。
4. 回调只搬数据至 RingBuffer、更新统计并唤醒解析任务。任务串行地从 RingBuffer 取数据交给协议解析器。USART 出现溢出或 DMA 接收异常后，由完整的重启接收流程恢复，并清掉可能截断的旧帧。
5. TX 改为 DMA1 Ch4 普通模式，走同一个发送入口。调用 HAL_UART_Transmit_DMA() 后以 TX 完成回调为释放缓冲的时机。向 Keil 目标添加新增源文件和对应 Include Paths。[ST RM0008，DMA1 请求映射](https://www.st.com/resource/en/reference_manual/cd00171190.pdf)

**验收**：版本查询和应答可重复执行。再连续发一批带序号的合法测试帧，涵盖半缓冲、整圈回绕和连续无空闲数据。以实际接收计数与预期作比较。人为压爆 RingBuffer 后，溢出计数增加，停止发送再发一条合法帧仍能恢复。

## M03 · 模拟遥测、任务拆分和板载 LED

1. 在 App/ 建立 app_tasks、task_comm、task_telemetry。先写模拟采集函数，按确定的周期变化生成转速、车速、温度、电压。第一版 CAN 帧数可从 0 开始，当前数据源明确标为模拟。
2. 创建长度为 1 的 TelemetrySnapshot 队列。采集每 20 ms 用 xQueueOverwrite() 更新，发送和 OLED 分别用 xQueuePeek() 读取。先启动采集、解析和发送三个任务，第四个 OLED 任务在 M04 加入。
3. 发送任务以 100 ms 为发布周期，编码 0x01、经 USART1 DMA 发送。需要固定周期时在 FreeRTOSConfig.h 增加 INCLUDE_xTaskDelayUntil=1，控制 ACK 使用独立队列，统一交给这个发送任务优先发出。
4. 解析任务接收 0x10，校验 target、action 和参数。只允许板载 LED，并回复 0x11。将 M00 的心跳翻转从 PC13 移走，PC13 此时由灯控模块统一写入。非法命令返回失败状态。
5. 在板上记录 uxTaskGetStackHighWaterMark()、xPortGetMinimumEverFreeHeapSize()，保留构建 MAP，待 OLED 和 CAN 加入后再复测。

**验收**：电脑收到约每秒 10 帧遥测，解析出的转速和车速按预期变化。发灯控开关时，LED 行为和 ACK 一一对应。

## M04 · OLED 显示

1. 建立 Drivers/BSP/bsp_oled.c/.h。I2C1 接 PB6/PB7，先用 100 kHz 阻塞方式发送 SSD1306 初始化、清屏和固定字符串。确认模块的 7 位地址，常见为 0x3C，传给 STM32 HAL 时左移一位。屏未点亮时，先检查电源、上拉、地址和 ACK。
2. 做一份显存，分离绘制接口和传输接口。固定内容正确后挂 I2C1 TX DMA1 Ch6，根据发送完成事件推进一页一页的传输，传输期间保持发送缓存不被改写。
3. 增加 Task_OledUi，每 200 ms 读取遥测快照。第 1 行放链路状态，其余行放车速、转速、电压、温度与通信统计。收到 ESP32 心跳前，链路显示离线。
4. 如需提到 400 kHz，确认模块和上拉能满足波形要求。显示任务进度由 DMA 完成事件推进，避免阻塞上报任务。

**验收**：持续刷屏时，电脑仍可收到遥测并执行灯控。显示的关键数值与相邻时刻的遥测一致。

## M05 · 单独实现 STM32 Bootloader，先由电脑验证

### 5.1 先固定链接布局

1. 新建独立 Keil 工程和目标 TBox_Bootloader，只加入启动文件、必要的 CMSIS/HAL、轮询 USART1、LED、Flash 驱动和协议共用源码。Bootloader 的 IROM1 起始 0x08000000、大小 0x3000。
2. 将 App 的 IROM1 改为 **0x08003000 / 0xC800**，App 的向量表放在 0x08003000，VTOR 随之调整。两个目标使用独立输出路径。检查 MAP 里 RESET 段、IROM1、生成文件的起始地址和大小。
3. 初次台架联调时通过 SWD 烧入 Bootloader。随后用 5.2 的 IAP 流程安装首个 App 并生成升级记录。软件跳转时从 App 向量表读初始 MSP、带 Thumb 位的 Reset_Handler，跳转后检查 FreeRTOS Tick 和 USART1 IRQ。

### 5.2 实现升级状态、写入和主机工具

1. 将 Flash 地址定义集中到一个布局头文件。Bootloader 和 App 共用升级记录的格式。先在两页升级记录上测试读写和提交顺序，新记录完成后才视为有效。写 bin 前先持久化 WRITING，确保断电后 Bootloader 留在恢复模式。
2. 在 Bootloader 依次实现 HELLO、BEGIN、DATA、END。BEGIN 校验 board_id、地址范围和镜像长度，准备应用区。DATA 每次只接收一个偏移对应的数据块，对齐后用半字写 Flash，读回正确再响应。END 用完整长度重算 CRC32，并核对入口向量，通过后提交 PENDING。Flash 源文件加入实际目标，编程与擦除使用 Flash/FlashEx HAL 接口。[ST USART IAP 应用笔记](https://www.st.com/resource/en/application_note/cd00161640-stm32f10x-in-application-programming-using-the-usart-stmicroelectronics.pdf) · [ST PM0075](https://www.st.com/resource/en/programming_manual/pm0075-stm32f10xxx-flash-memory-microcontrollers-stmicroelectronics.pdf)
3. 用 PC 串口工具实现停等流程。先用 Keil 的 fromelf --bin 从 App AXF 导出原始 bin，确认第 0 字节对应 0x08003000，记录大小、版本和 CRC32。让 PC 按 HELLO → BEGIN → DATA → END 发送并核对每个 ACK，只在当前块获得确认后推进。最高 50 KiB 镜像共有 400 个 128 字节块，使用 32 位 offset 计算位置，8 位 SEQ 会回绕。
4. Bootloader 读到 PENDING 时先提交 TRIAL，启动看门狗，再跳转。App 验证调度和串口运行后写 CONFIRMED，版本查询应答中标记当前镜像已确认。若试运行在确认前复位，Bootloader 等待恢复。保留通过 PB0 的 BOOT_REQ 强制进入 Bootloader 的路径，并配置自检前后的喂狗逻辑。
5. 测试台架异常。分别在擦除、写入和待试启动时断电。用独立的错误目标、超长镜像和坏 CRC 样本验证拒绝行为。模拟 DATA 已写入但 ACK 丢失，重发同一块应返回相同结果。

**验收**：电脑能从旧版本升级到新版本，复位后能查询新版本和确认标志。写入中断后重新进入 IAP 并从头传，可恢复到已确认状态。

## M06 · ESP32-C5 接管双向串口

1. 建立 Gateway/ ESP-IDF 工程，选择 esp32c5。先验证 ESP32 自己的日志、Flash 容量和 Wi-Fi。UART1 的 GPIO 按开发板实际引出选择，避开其启动配置脚和板上已占用引脚。
2. 添加 uart_bridge 组件，用 uart_driver_install()、uart_param_config()、uart_set_pin()，串口设为 115200 8N1。用 CMake 编译 STM32 的同一份 Middlewares/Shared 源码，并接收 0x01 和 0x13 帧。UART 日志与板间协议用不同的通道。[ESP-IDF UART 文档](https://docs.espressif.com/projects/esp-idf/en/stable/esp32c5/api-reference/peripherals/uart.html)
3. 改接 USART1，ESP32 的 TX 接 STM32 PA10，RX 接 PA9，并共地。让 ESP32 每秒发 0x02 心跳。STM32 更新 Wi-Fi、MQTT、RSSI，连续 3 秒无心跳显示离线。
4. ESP32 本地发送一条 INFO_REQ 和一条灯控命令，等待对应应答。确认 UART 双向收发后，再接 MQTT。断开 Wi-Fi 时，串口网关应继续工作并报告当前状态。

**验收**：ESP32 日志能解码 STM32 的遥测和版本，STM32 OLED 能反映真实的 Wi-Fi 连通状态，ESP32 下发灯控时收到匹配 ACK。

## M07 · 云端遥测与灯控验收

1. 在 Cloud/ 中建立 Compose 配置和 Telegraf 配置。先在本机或测试网跑 EMQX、Telegraf、InfluxDB、Grafana。用已授权的 MQTT 客户端向 tbox/device01/telemetry 发一条固定样本。
2. Telegraf 订阅 tbox/+/telemetry，用 JSON 输入，measurement 固定为 tbox_telemetry，将 device_id 设为 tag。uptime_ms 作为设备数据字段。由 Telegraf 产生入库时间，Grafana 用该时间画图。[Telegraf JSON 配置](https://docs.influxdata.com/telegraf/v1/data_formats/input/json/) · [Telegraf 插件通用选项](https://docs.influxdata.com/telegraf/v1/configuration/plugin-options/)
3. 逐层验证测试数据经过 Broker、Telegraf、InfluxDB 到达 Grafana，再接 ESP32 发布真实模拟数据。先绘制 rpm、spd、temp、bat_mv 四条时间序列。
4. ESP32 订阅 tbox/device01/cmd。控制 JSON 带 request_id，网关关联请求和串口 SEQ，收到 STM32 的 0x11 后发布到 /ack。超时返回失败，收到重复 request_id 时复用已有结果。

**验收**：Grafana 曲线与本地数据变化对应，且通过云端 MQTT 可以点亮、关闭 LED 并收到对应 request_id 的执行结果。

## M08 · 云端升级 STM32

1. 先固定一个台架版本作为基准。给 STM32 App 导出 bin，生成框架第 6 节定义的固件清单，填入 target、board_id、fw_version、app_base、image_size、CRC32 和 SHA-256。将清单、镜像发布到测试 HTTPS 仓库。
2. 在 ESP32 增加固件缓存分区和 ota_manager。接收 /ota/request 后按 job_id 去重，记录任务，下载镜像并验证目标、大小和哈希。验证完整后才提交缓存可用标志。接入公网前把发布签名校验、TLS 和设备授权一并验收。
3. 移植 M05 的 PC 停等流程。切换到 STM32_IAP 模式，暂停常规控制和遥测，拉低 BOOT_REQ，再控制 NRST。等 Bootloader 回 HELLO 后释放 BOOT_REQ，按顺序发送固件。
4. END 后等待 STM32 重启，再切回正常协议查版本。期望版本和 boot_confirmed 同时匹配才上报 confirmed。ACK 丢失时也先查版本及状态，区分已装好与需要重传。
5. 验证重启。ESP32 下载中重启时，残缺缓存应继续留在不可用状态。STM32 刷写中重启时，ESP32 用完整缓存重新发起会话。对同一 job_id 查询最终状态，避免重复擦写。

**验收**：从 MQTT 发一个任务，台架无需 PC 串口发送程序即可升级。日志能看到下载、校验、安装、重启、确认。模拟断网、断电和任务重复后，能恢复或明确上报失败。

## M09 · ESP32 自身 OTA

1. 按 ESP32-C5 开发板实际 Flash 大小配置分区，在原有必要数据分区之外安排 otadata、ota_0、ota_1 和 STM32 镜像缓存。用当前 ESP-IDF 构建工具验证分区布局与两个 app slot 容量。
2. 按选用的 ESP-IDF 版本启用应用回滚。目标为 esp32 的任务用 esp_https_ota 将应用写入备用分区。首次改分区表时通过调试接口烧入匹配的 Bootloader、分区表和初始应用，之后验证应用 OTA。
3. 新应用首次启动后检查本地组件初始化和 UART 业务。自检通过调用 esp_ota_mark_app_valid_cancel_rollback()。构造失败版本走回滚，读取已运行版本和应用状态后再报告云端。初始基准版本先确认成功，再测试回滚。[ESP32-C5 OTA 文档](https://docs.espressif.com/projects/esp-idf/en/v5.4.3/esp32c5/api-reference/system/ota.html) · [ESP HTTPS OTA](https://docs.espressif.com/projects/esp-idf/en/v5.4.3/esp32c5/api-reference/system/esp_https_ota.html)

**验收**：新版本上电并确认后能恢复遥测。安装自检失败的测试版本后重新启动，应回到已确认的版本。

## M10 · 用真实 CAN 替换模拟源

1. 将 HAL CAN 源文件加入 App 目标。配置 PA11/PA12，按实际 PCLK1 计算 CAN 时序。先做内部环回，收发已知标准 ID、DLC 和载荷，确认原始帧收发与计数。
2. CAN RX0 中断走当前 STM32F103 启动文件的 USB_LP_CAN1_RX0_IRQHandler。中断读取 FIFO，并交给队列。工程量换算由采集任务完成。
3. 接入电平兼容的收发器，与已知台架节点对接。核对通信速率、两端终端、电气连接和过滤器。确认每个信号的 CAN ID、起始位置、字节序、比例、偏移和超时。
4. 增加 CAN 数据源实现，并保留模拟源供日常验证。接入后检查 OLED 和 Grafana 看见的是工程量，并且节点掉线时能体现数据超时。

**验收**：发已知载荷，OLED 与 Grafana 的数值符合报文定义。断开 CAN 节点后，设备仍能联网并显示数据已超时。

## M11 · 让 STM32 能恢复旧版本

1. 先在 ESP32 保存一份 **已确认** 的 STM32 旧镜像以及当前候选，确保缓存分区同时装得下两份文件。把旧镜像身份、哈希、版本和恢复授权一起记录。
2. 新版本试运行失败时，由网关进入 Bootloader 恢复模式，重装指定的已确认镜像并再次验证。仅对这份恢复镜像开放明确的版本回退路径。
3. 如项目要求 STM32 脱离 ESP32 也能恢复，再接 SPI Flash。先验证擦写、读回和中断后的有效标志，随后由 Bootloader 直接读取候选和旧镜像。重新核对 Bootloader 尺寸与 App 预算。
4. 在擦除、传输、写入、试启动四个阶段重复断电或复位。在记录与镜像相互对应、复位后能进入预期状态后，再做整机演示。

**验收**：故意安装一个无法确认的版本，设备能恢复指定旧镜像并证明是该版本在运行。记录各断电点的恢复结果。

现在先做 **M00 的步骤 1–4**。过了板上心跳和启动日志，再从 M01 写纯 C 协议。
