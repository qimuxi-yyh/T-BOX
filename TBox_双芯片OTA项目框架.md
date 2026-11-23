# T-Box 遥测、远程控制与双芯片 OTA 项目框架

这份文档是开发基线，沿用 [t_box.md](t_box.md) 中的 T-Box 功能。初始串口速率、任务间数据流、上报时间戳和升级流程以本框架为准。目录和代码按第 7 节逐个建立。

## 1. 第一版要实现的功能

| 链路 | 演示结果 |
| --- | --- |
| 遥测 | STM32 生成模拟车速、转速、水温和电压，OLED 显示当前数据，Grafana 显示实时和历史曲线。后续可接入真实 CAN 数据。 |
| 远程控制 | 云端发一条点灯命令，STM32 执行并返回对应的 ACK。演示控制对象限定为板载 LED。 |
| STM32 OTA | ESP32 下载并缓存 STM32 固件，经串口交给 STM32 Bootloader 安装。升级中断后，网关可重新连接 Bootloader，从头传输固件。 |
| ESP32 OTA | ESP32 下载自己的固件，写入备用应用分区。新版本启动后自检，自检失败时回到已确认的旧版本。 |

~~~mermaid
flowchart LR
    CAN["CAN / 模拟数据"] --> App["STM32 App<br/>FreeRTOS / 采集 / 控制"]
    App --> OLED["OLED"]
    App <-->|"USART1 正常协议"| ESP["ESP32-C5<br/>串口网关 / Wi-Fi / OTA"]
    ESP <-->|"USART1 升级协议"| Boot["STM32 Bootloader<br/>写入 / 校验 / 启动"]
    Boot --> App
    ESP <-->|"MQTT 遥测 / 控制 / 升级状态"| EMQX["EMQX"]
    ESP -->|"HTTPS 下载固件"| FW["固件仓库"]
    EMQX --> Telegraf --> InfluxDB --> Grafana
~~~

STM32 App 和 Bootloader 分时使用同一个 USART1。云端通过 MQTT 管理升级任务，通过 HTTPS 提供固件。Grafana 展示遥测，联调阶段用授权的 MQTT 客户端下发控制和升级任务。

## 2. 工程目录与硬件分配

~~~text
STM32F103C8T6_Template/
├── Users/                         # 现有 main、HAL 配置、中断和 FreeRTOS 配置
├── Drivers/
│   ├── SYSTEM/                    # 时钟初始化、USART2 调试日志
│   └── BSP/                       # LED、USART1、CAN、OLED、Flash 驱动
├── Middlewares/
│   ├── FreeRTOS/                  # 现有内核
│   ├── RingBuffer/                # STM32 App 的串口接收队列
│   └── Shared/                    # 共用的纯 C 协议、CRC16、CRC32
├── App/                           # 采集、串口业务、OLED、版本与升级确认
├── Bootloader/                    # 独立入口、串口 IAP、升级记录、App 启动
├── Projects/MDK-ARM/
│   ├── stm32f103.uvprojx          # 从现有 Template 演进为 TBox_App
│   └── tbox_bootloader.uvprojx    # 独立 TBox_Bootloader 工程
├── Gateway/                       # ESP32-C5 ESP-IDF 工程
│   ├── main/                      # 初始化与模块组装
│   ├── components/               # uart_bridge、wifi_manager、mqtt_bridge、ota_manager
│   └── partitions.csv             # ESP32 OTA 分区和 STM32 固件缓存区
├── Cloud/                         # Compose、Telegraf、Grafana、固件与发布清单
└── Tools/                         # PC 串口联调、STM32 IAP、固件清单生成
~~~

STM32 App、Bootloader 和 ESP32 编译同一份 Shared 源码。共享代码只依赖标准 C 类型，HAL、FreeRTOS 和 ESP-IDF 调用各自放在平台层。

| 用途 | STM32 资源 | 基线 |
| --- | --- | --- |
| SWD | PA13 SWDIO、PA14 SWCLK | 保留调试口和本地恢复能力。 |
| 调试日志 | USART2 PA2 TX、PA3 RX | 115200 8N1，先用轮询，避免 USART2 RX 与 I2C1 TX 争用 DMA1 Ch6。 |
| App ↔ ESP32 | USART1 PA9 TX、PA10 RX | 115200 8N1 起步。RX 用 DMA1 Ch5 循环接收，TX 用 DMA1 Ch4 普通发送。921600 留给后续压测。 |
| Bootloader ↔ ESP32 / PC | 同一个 USART1 | 固定 115200 8N1，用轮询和逐包应答。App 若提速，ESP32 进入 IAP 时切回 115200。 |
| OLED | I2C1 PB6 SCL、PB7 SDA | 先用阻塞方式点亮 SSD1306，再接 I2C1 TX DMA1 Ch6 周期刷新。 |
| CAN | PA11 RX、PA12 TX | 先模拟和内部环回，再接 3.3 V 逻辑兼容的 CAN 收发器，目标 500 kbit/s。 |
| LED | PC13 | 先在实际板上确认低电平点亮。 |
| 强制进入自定义 Bootloader | PB0（BOOT_REQ，拟定低有效）、NRST | PB0 上拉。网关通过两路开漏输出或等效电路控制 BOOT_REQ 和 NRST。先用跳线拉低 PB0 并复位验证，BOOT0 保持正常启动电平。 |
| 外部 SPI Flash（进阶） | SPI2 可预留 PB12 CS、PB13 SCK、PB14 MISO、PB15 MOSI | 用于 STM32 脱离 ESP32 时的自主恢复。优先用轮询传输，因为 SPI2 与 USART1 共享 DMA1 Ch4/5。 |

UART 用 3.3 V 电平、TX/RX 交叉连接并共地。USB-TTL 与 ESP32 分阶段接入 USART1，避免两个 TX 同时驱动同一输入。ESP32 的 UART 和升级控制 GPIO 按实际开发板选定。[ST 数据手册](https://www.st.com/resource/en/datasheet/stm32f103c8.pdf) · [RM0008](https://www.st.com/resource/en/reference_manual/rm0008-stm32f103xx-advanced-armbased-32bit-mcus-stmicroelectronics.pdf)

当前 [Keil 工程](Projects/MDK-ARM/stm32f103.uvprojx) 目标为 STM32F103C8，Flash 64 KiB、SRAM 20 KiB。[main.c](Users/main.c) 目前是模板入口。CAN、I2C、Flash 的 HAL 源文件已在库目录，相应宏已开启，到具体模块时再把对应的 .c 加入 Keil 目标。现有 [构建日志](Output/stm32f103.build_log.htm) 约 5.42 KiB，仅用于对照模板体积。FreeRTOS 当前堆为 8 KiB，后续根据任务栈水位和最小剩余堆调整。[FreeRTOSConfig.h](Users/FreeRTOSConfig.h)

M00 需要补上当前配置启用的 vApplicationMallocFailedHook() 和 vApplicationStackOverflowHook()，并检查 xTaskCreate() 的返回值。板上验证调度和 LED 周期之后，再记录实际构建体积。

## 3. STM32 App 模块与数据流

| 模块 | 建议接口 / 输出 | 职责 |
| --- | --- | --- |
| 系统基础 | SystemClock_Config()、DebugUART_Init() | 按板上实际晶振设置时钟，确认 USART 波特率、HAL Tick 和 RTOS Tick。 |
| 环形缓冲 | RingBuffer_WriteBlock()、RingBuffer_Read()、RingBuffer_OverflowCount() | ISR 单生产者，解析任务单消费者。缓冲满时丢新数据、计数，通知解析器丢弃残帧并恢复帧同步。 |
| 数据协议 | TBox_Encode()、TBox_ParserFeed()、TBox_ParserReset() | App、Bootloader、ESP32 共用帧编解码，显式读写小端字段，可脱离硬件测试。 |
| 串口 BSP | BSP_Uart1_Init()、BSP_Uart1_TxStart() | 统一处理 RX HT、TC 和 IDLE 的新字节，将其交给 RingBuffer。TX 持有缓冲直至发送完成。 |
| 数据采集 | TelemetrySource_ReadLatest() | 先由模拟源生成完整快照，后续让 CAN 源按已知报文表更新同一数据结构。 |
| 本地显示 | BSP_Oled_Refresh() | 管理显存、刷屏和完成通知。DMA 读取期间保持发送缓冲稳定。 |
| 版本与启动确认 | App_GetInfo()、App_ConfirmBoot() | 提供构建版本、协议版本与启动确认状态。确认当前试运行版本。 |

保留四个 FreeRTOS 任务。Task_UartParser 通过通知接收数据并处理控制命令。Task_CanAcquire 每 20 ms 更新最新快照。Task_TelemetryTx 以 **10 Hz** 读取快照并独占 USART1 TX。Task_OledUi 每 200 ms 读取同一快照。采集端可用长度为 1 的队列配合 xQueueOverwrite，显示和上报用 xQueuePeek。控制 ACK 进入单独的有界队列，由发送任务优先发送。PC13 的写操作统一交给业务层，避免系统心跳覆盖远程点灯状态。

USART1 和 RX DMA 中断共用一个接收位置，先配成相同抢占优先级。调用 FreeRTOS FromISR API 的中断，在本工程 NVIC 分组下使用数值 **5–15** 的优先级。记录有效帧、CRC 错误、DMA/RingBuffer 溢出和 TX 队列满。真实 CAN 没有报文 ID、比例和字节序定义时，先验收原始帧收发。

## 4. 两块板共用的串口协议

帧格式沿用原方案。所有多字节整数使用小端。

~~~text
AA 55 | VER:u8 | CMD:u8 | SEQ:u8 | LEN:u16 | PAYLOAD:LEN | CRC16:u16
~~~

VER 固定 0x01，LEN 上限 256。CRC16-MODBUS 覆盖 VER 至 PAYLOAD，标准测试字串 123456789 的 CRC 为 0x4B37，线上为 37 4B。每个发端独立维护 8 位 SEQ，接收端在 CRC 校验通过后统计。升级重传按会话、命令和偏移判断。解析器处理粘包、半包、超长 LEN、帧接收超时和 CRC 错误，错误后恢复帧同步。

| CMD | 方向 | 约定 |
| --- | --- | --- |
| 0x01 TELEMETRY | App → ESP32 | 沿用 16 字节布局，依次为 uptime_ms:u32、rpm:u16、spd:u8、temp:i8、bat_mv:u16、can_rx:u32、can_err:u16。 |
| 0x02 HEARTBEAT | ESP32 → App | 沿用 4 字节布局，携带 Wi-Fi、MQTT、RSSI 和网关状态，每秒发送。App 连续 3 秒未收到则将链路标为离线。 |
| 0x10 CONTROL / 0x11 ACK | ESP32 → App / App → ESP32 | 沿用原控制和应答布局。第一版只开放板载 LED。ACK 按 ack_seq 对应控制请求。 |
| 0x12 INFO_REQ / 0x13 INFO | ESP32 或 PC ↔ App | 请求无载荷。应答依次为 fw_version:u32、protocol_ver:u8、boot_confirmed:u8、reply_seq:u8。 |

fw_version 使用每个目标各自递增的构建号，在发布清单中记录它对应的展示版本。MQTT 遥测包含 device_id、uptime_ms、rpm、spd、temp、bat_mv、can_rx、can_err、rssi。Grafana 先用入库时间显示曲线，设备运行时间单独保留。

## 5. STM32 Bootloader 与单应用区 IAP

以下地址按 64 KiB Flash 和 1 KiB 页设计。Bootloader 的 12 KiB、App 的 50 KiB 是设计预算，实现后用 MAP 和实际二进制验收。[ST PM0075](https://www.st.com/resource/en/programming_manual/pm0075-stm32f10xxx-flash-memory-microcontrollers-stmicroelectronics.pdf)

| 分区 | 起始地址 | 结束地址（含） | 容量 |
| --- | --- | --- | --- |
| Bootloader | 0x08000000 | 0x08002FFF | 12 KiB |
| App | 0x08003000 | 0x0800F7FF | 50 KiB |
| 升级记录 A | 0x0800F800 | 0x0800FBFF | 1 KiB |
| 升级记录 B | 0x0800FC00 | 0x0800FFFF | 1 KiB |

Keil 中 Bootloader 的 IROM1 为 0x08000000 / 0x3000，App 为 0x08003000 / 0xC800，两者使用独立输出目录。M05 开始时将 App 目标的 VTOR 指向 0x08003000，同步检查 [system_stm32f1xx.c](Drivers/CMSIS/Device/ST/STM32F1xx/Source/Templates/system_stm32f1xx.c) 的启动配置。Bootloader 检查 App 完整性、初始 MSP 和带 Thumb 位的复位向量，清理 SysTick、使用过的外设及中断后切换到 App。首次用 SWD 烧入 Bootloader，再通过台架 IAP 安装 App，生成首条升级记录。[ST AN2557](https://www.st.com/resource/en/application_note/an2557-stm32f10x-inapplication-programming-using-the-usart-stmicroelectronics.pdf)

升级记录用 A/B 两页保存状态快照。每条含格式版本、generation、状态、会话 ID、固件版本、长度、镜像 CRC32、记录 CRC 和有效标记。读取时选取完整且最新的一条。更新时擦写另一页，最后以半字写入有效标记，再读回验证。

~~~text
CONFIRMED（当前版本已确认）
    ↓ 收到合法 BEGIN，先持久化 WRITING，再擦除 App
WRITING（写入中）
    ↓ 完整接收并读回校验
PENDING（待首次启动）
    ↓ Bootloader 提交 TRIAL，启动看门狗，再跳转 App
TRIAL（试运行）
    ↓ App 本地自检通过并提交确认
CONFIRMED（新版本已确认）
~~~

BOOT_REQ 有效、记录缺失、App 无效、状态为 WRITING 或上次 TRIAL 未确认时，Bootloader 留在恢复模式。App 按已启用模块执行自检，至少检查调度和串口业务，确认后由健康监测逻辑继续管理看门狗。网关重新查询到期望版本及确认标志后才上报任务成功。中断后 ESP32 用持久缓存重新发起会话，从偏移 0 开始传输。单应用区的旧版一旦被覆盖，恢复依赖可用的固件镜像。

| CMD | 方向 | 载荷与处理 |
| --- | --- | --- |
| 0x30 OTA_HELLO | PC / ESP32 → Bootloader | 空载荷。查询 Bootloader，通过 OTA_ACK 返回协议版本、当前传输会话和已写偏移。重启后无活动传输，二者返回 0。 |
| 0x31 OTA_BEGIN | PC / ESP32 → Bootloader | session_id:u32、board_id:u16、fw_version:u32、image_size:u32、image_crc32:u32。验证目标、长度和版本策略，提交 WRITING 后准备 App 区。 |
| 0x32 OTA_DATA | PC / ESP32 → Bootloader | session_id:u32、offset:u32、data。每包 128 字节，末包为 1–128 字节。读回一致后 ACK，完全相同的已写块可再次应答，越界或跳偏移报错。 |
| 0x33 OTA_END | PC / ESP32 → Bootloader | session_id:u32。校验长度、整包 CRC32 和入口向量，提交 PENDING、发送 ACK，待串口发送完成再复位。 |
| 0x3F OTA_ACK | Bootloader → PC / ESP32 | req_cmd:u8、req_seq:u8、status:u8、session_id:u32、next_offset:u32、boot_proto_ver:u8。status 取值依次为 0 成功、1 参数非法、2 状态/会话错误、3 偏移错误、4 Flash 错误、5 校验失败。 |

发送端一次仅发一个请求，收到 ACK 或超时后再处理下一步。BEGIN 超时包含擦除耗时。仍在运行的会话收到相同 BEGIN 时返回当前偏移，避免重擦。Bootloader 重启后使用新会话重新 BEGIN。END 的 ACK 若丢失，先尝试查询 App 版本和确认状态，再判断是否需要重传。Flash 写入限制在 App 区，末包若为奇数长度，用 0xFF 补齐最后一个半字，CRC32 仍按原始字节计算。镜像 CRC 用 CRC-32/ISO-HDLC，标准测试字串 123456789 对应 0xCBF43926。

进阶方案先在 ESP32 持久空间保留上一份已确认的镜像，由网关在恢复模式下重新安装。若要求 STM32 脱离 ESP32 自主回滚，再加 SPI Flash 存放候选和旧镜像，并由 Bootloader 管理复写、状态和回滚。支持旧版本恢复时，要在版本策略中明确允许哪个已确认镜像用于恢复。

## 6. ESP32 网关与云端接口

| 模块 | 职责 |
| --- | --- |
| uart_bridge | 按 NORMAL / STM32_IAP 模式独占 USART1。切入 IAP 后暂停遥测和控制转发，退出后重新查询 STM32 版本。 |
| wifi_manager | 建立 Wi-Fi，处理掉线与重连，维护 RSSI 和连接状态。 |
| mqtt_bridge | 发布遥测、版本和任务状态。把控制请求映射到 UART SEQ，回传带 request_id 的应答。 |
| ota_manager | 同一设备一次执行一个升级任务。按 target 选择升级目标，持久记录任务状态，按 job_id 去重。 |
| Flash 分区 | ESP32 自身使用 ota_0、ota_1 和 otadata。STM32 镜像另用独立数据分区，收齐并验证后标为可用。分区大小按 ESP32 板卡容量和固件实测体积确定。 |

STM32 升级时，网关先完整缓存固件，再拉低 BOOT_REQ 并复位 STM32。收到 Bootloader 的 HELLO 应答后释放 BOOT_REQ，再传固件，确保安装后的复位能启动 App。ESP32 自身升级用 ESP-IDF 的 HTTPS OTA，写入备用分区。新版本完成本地自检后确认，启用应用回滚。两颗芯片分别升级，保留对另一端当前协议版本的支持。[ESP-IDF OTA](https://docs.espressif.com/projects/esp-idf/en/v5.4.3/esp32c5/api-reference/system/ota.html) · [ESP HTTPS OTA](https://docs.espressif.com/projects/esp-idf/en/v5.4.3/esp32c5/api-reference/system/esp_https_ota.html)

| MQTT Topic（基于 tbox/{device_id}） | 方向 | 内容 |
| --- | --- | --- |
| /telemetry | 上行，QoS 0 | 实时遥测 JSON。 |
| /cmd、/ack | 下行 / 上行，QoS 1 | 控制请求含 request_id，执行应答回传相同 ID。 |
| /info | 上行，QoS 1 | 设备型号、两颗芯片的版本和协议版本。 |
| /ota/request | 下行，QoS 1 | job_id、target（stm32 或 esp32）、manifest_url。任务消息不保留。 |
| /ota/status | 上行，QoS 1 | job_id、target、phase、progress、当前版本和 error_code。 |

固件清单包含 target、board_id、fw_version、version_name、image_size、sha256、image_url。STM32 目标另含 image_crc32 和 app_base，由工具从 App 的发布文件生成，初版台架 board_id 定为 0x0001。网关验证目标、应用地址（限 STM32）、大小和文件 SHA-256 后才交给设备安装。任务阶段为 downloading、verifying、installing、rebooting、confirmed、failed。公网联调前验证 HTTPS 证书和固件发布签名，MQTT 启用 TLS 与按设备授权。CRC 用于传输和写入校验，若需要 STM32 独立判断固件来源，签名由 Bootloader 验证，届时按验签体积复核 Flash 预算。

## 7. 开发顺序与每步验收

| 顺序 | 本次只实现 | 完成后用什么验证 |
| --- | --- | --- |
| M00 | Keil 模板基线、系统时钟、PC13 LED、USART2 日志 | 完整编译。板上每秒翻转 LED，串口打印时钟与版本，记录 MAP、Flash 和 SRAM 体积。 |
| M01 | CRC16、CRC32、协议编解码、RingBuffer | 用标准向量和电脑测试验证分段输入、粘包、错误 CRC 后恢复、跨环回绕和溢出统计。 |
| M02 | USART1 RX 循环 DMA、IDLE、TX 发送 | PC 经 USB-TTL 发 0x12 版本查询并收到 0x13 应答。覆盖短帧、跨半缓冲、跨 DMA 回绕和连续无空闲数据。 |
| M03 | 四个 RTOS 任务、模拟数据、板载 LED 控制 | PC 解码出每秒约 10 条模拟遥测。下发开关灯并收到匹配 ACK，检查队列、堆和任务栈水位。 |
| M04 | OLED 点亮、DMA 刷屏、遥测界面 | OLED 显示实时数据。持续刷新时串口仍能上报并及时响应控制。 |
| M05 | Bootloader、App 重定位、升级记录、PC 串口 IAP | 两个 Keil 目标独立编译并核对 MAP。用 PC 依次安装两个递增版本，确认 RTOS 与中断正常。测试拒绝超长、坏 CRC、错误偏移和型号。刷写时断电后可恢复并重传。 |
| M06 | ESP32 串口网关、版本查询和 Wi-Fi 状态 | ESP32 收到遥测，发心跳和点灯请求并关联应答。路由器断开并恢复后，OLED 正确反映链路变化。 |
| M07 | EMQX、Telegraf、InfluxDB、Grafana 和 MQTT 控制 | 云端曲线对应本地模拟数据。通过 MQTT 下发灯控后收到带 request_id 的应答。 |
| M08 | 云端到 STM32 的 OTA | 无需 PC 或 ST-Link，云端发布后看到新版本确认。验证下载中断、刷写断电、无效 App 的强制恢复和重复任务。 |
| M09 | ESP32 自身 OTA | 更新后遥测恢复。令测试固件自检失败，验证 ESP32 回到上一已确认版本。 |
| M10 | 真实 CAN 数据源 | 先环回，再接已知台架节点，按明确的 CAN ID、字节序和缩放规则核对工程量。 |
| M11 | STM32 旧镜像恢复 | 验证写入中断、试运行失败后可恢复指定旧版本，根据是否要求脱离网关决定是否接 SPI Flash。 |

从 **M00** 开始。在 [Users/main.c](Users/main.c) 初始化板上时钟、PC13 和 USART2，建立一个每秒翻转 LED 的 FreeRTOS 任务并启动调度器。编译通过、板上 LED 周期正确、串口日志可读之后，再进入 M01。
