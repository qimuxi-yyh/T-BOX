# 车载/工业级 T-Box（远程通信终端）与云端遥测系统实现指南

> **适用环境**：Keil MDK-ARM (`stm32f103` 工程模板) + ESP-IDF / PlatformIO (ESP32-C5) + Docker (阿里云轻量应用服务器)  
> **目标受众**：嵌入式软件开发 / Antigravity AI 辅助编程工作流

---

## 1. 系统整体架构与硬件连线规范

### 1.1 系统数据流向图
```text
[CAN总线 / 模拟信号源] 
       │ (CAN_H / CAN_L 或 内部模拟任务)
       ▼
┌──────────────────────────────────────────────────────────┐
│                 STM32F103C8T6 (实时控制中枢)              │
│  ┌─────────────┐   ┌──────────────┐   ┌───────────────┐  │
│  │ CAN采集任务  │──▶│ FreeRTOS队列 │──▶│ 协议打包任务  │  │
│  └─────────────┘   └──────────────┘   └───────┬───────┘  │
│  ┌─────────────┐                              │          │
│  │ OLED显示任务 │◀─ [I2C1 + DMA]               │          │
│  └─────────────┘   (PB6:SCL, PB7:SDA)         │          │
│  ┌─────────────┐                              ▼          │
│  │ FSM解析任务  │◀─ [RingBuffer] ◀─ [USART1 + 循环DMA]   │
│  └─────────────┘                    (PA9:TX, PA10:RX)    │
└───────────────────────────────────────────────┬──────────┘
                                                │ 921600 bps (二进制帧)
                                                ▼
┌──────────────────────────────────────────────────────────┐
│                   ESP32-C5 (Wi-Fi 6 无线网关)             │
│  [UART1 接收任务] ──▶ [二进制解包 & JSON封装] ──▶ [MQTT] │
└───────────────────────────────────────────────┬──────────┘
                                                │ Wi-Fi 6 / TCP
                                                ▼
┌──────────────────────────────────────────────────────────┐
│                 阿里云轻量应用服务器 (Docker)              │
│   [EMQX Broker] ──▶ [Telegraf / Python脚本] ──▶ [InfluxDB] │
│                                                    │     │
│                                              [Grafana看板]│
└──────────────────────────────────────────────────────────┘
```

### 1.2 严格硬件引脚分配表（禁止冲突）

| 外设模块 | STM32F103C8T6 引脚 | 连接目标设备引脚 | 通信参数与模式 | 备注 |
| :--- | :--- | :--- | :--- | :--- |
| **SWD 调试** | `PA13` (SWDIO), `PA14` (SWCLK) | ST-Link V2 | SWD 模式 | **严禁复用** |
| **调试串口** | `PA2` (USART2_TX), `PA3` (USART2_RX) | USB-TTL (CH340) | 115200 8N1 | 用于 `printf` 日志输出 |
| **高速通信串口** | `PA9` (USART1_TX), `PA10` (USART1_RX) | ESP32-C5 RX / TX | **921600** 8N1 | **TX/RX 交叉连接**，开启循环 DMA + IDLE 中断 |
| **本地 OLED** | `PB6` (I2C1_SCL), `PB7` (I2C1_SDA) | 0.96寸 SSD1306 | 400kHz Fast Mode | 硬件 I2C1 + DMA1_Channel6 刷新 |
| **CAN 总线** | `PA11` (CAN_RX), `PA12` (CAN_TX) | TJA1050 / SN65HVD230 | 500 kbps | 初期可用环回模式 (Loopback) 测试 |
| **状态指示灯** | `PC13` | 板载 LED | GPIO Output | 低电平点亮，用于系统心跳指示 |

> **⚠️ 电源警告**：STM32、ESP32-C5、OLED、CAN 收发器必须**共地 (GND 相连)**！ESP32-C5 发射 Wi-Fi 瞬间峰值电流可达 400mA 以上，请勿直接从 ST-Link 的 3.3V 取电，建议通过 USB 转串口模块或独立 5V 转 3.3V (AMS1117-3.3) 供电。

---

## 2. STM32 工程目录规划（适配现有 Keil 模板）

根据你现有的 Keil 工程结构（包含 `Startup`、`User`、`Drivers/BSP`、`Drivers/SYSTEM`、`Drivers/STM32F1xx_HAL_Driver`、`FreeRTOS`），请按以下规范新增文件夹与文件：

```text
Project: stm32f103
├── Startup/
│   └── startup_stm32f103xb.s
├── User/
│   ├── main.c                  <-- 初始化外设，创建 FreeRTOS 入口任务
│   ├── stm32f1xx_it.c          <-- 放置 DMA / UART IDLE 中断服务函数
│   ├── system_stm32f1xx.c
│   └── FreeRTOSConfig.h        <-- 确保 configTOTAL_HEAP_SIZE >= 10KB (10240)
├── Drivers/
│   ├── SYSTEM/                 <-- 存放 sys / delay / usart2(调试打印)
│   ├── BSP/                    <-- 【硬件驱动层：只负责底层外设收发】
│   │   ├── bsp_uart_dma.c/.h   <-- USART1 循环 DMA 接收 + 发送封装
│   │   ├── bsp_oled_dma.c/.h   <-- I2C1 硬件驱动 + DMA 显存刷屏
│   │   └── bsp_can.c/.h        <-- CAN 过滤器配置与收发封装
│   └── STM32F1xx_HAL_Driver/   <-- 【注意】需确认已添加 stm32f1xx_hal_i2c.c 和 stm32f1xx_hal_can.c
├── Middlewares/                <-- 【新增分组：纯 C 算法与协议，不依赖硬件】
│   ├── ring_buffer.c/.h        <-- 无锁/临界区保护环形缓冲区
│   ├── crc16.c/.h              <-- CRC16-MODBUS 校验算法
│   └── tbox_protocol.c/.h      <-- 二进制通信协议定义与有限状态机(FSM)解包器
├── App/                        <-- 【新增分组：FreeRTOS 业务逻辑任务】
│   ├── app_tasks.c/.h          <-- 所有 FreeRTOS 任务创建与句柄管理
│   ├── task_comm.c/.h          <-- 串口解析任务 & 遥测上报任务
│   ├── task_can.c/.h           <-- CAN 报文采集/仿真任务
│   └── task_ui.c/.h            <-- OLED 状态机 UI 刷新任务
└── FreeRTOS/                   <-- 现有内核源码 (heap_4.c 等)
```

> **Keil 工程配置检查清单**：
> 1. 检查 `Drivers/STM32F1xx_HAL_Driver` 分组下是否已包含 `stm32f1xx_hal_i2c.c` 和 `stm32f1xx_hal_can.c`（看你截图里目前没有这两个文件，写驱动前务必从 HAL 库源码目录添加进来，并在 `stm32f1xx_hal_conf.h` 中取消 `#define HAL_I2C_MODULE_ENABLED` 和 `#define HAL_CAN_MODULE_ENABLED` 的注释）。
> 2. 在 `Options for Target -> C/C++ -> Include Paths` 中添加 `./Middlewares` 和 `./App` 路径。

---

## 3. 核心通信协议设计（STM32 ↔ ESP32-C5）

为防止 921600 波特率下发生粘包、半包或误码，双方严格遵循以下定界二进制协议：

### 3.1 帧结构定义（小端模式 Little-Endian）

| 字段 | 偏移 (Byte) | 长度 (Byte) | 值 / 说明 |
| :--- | :--- | :--- | :--- |
| **SOF (帧头)** | 0 | 2 | `0xAA`, `0x55` |
| **VER (版本)** | 2 | 1 | `0x01` |
| **CMD (命令字)** | 3 | 1 | 见下表命令字定义 |
| **SEQ (序列号)** | 4 | 1 | `0x00 ~ 0xFF` 循环递增（用于统计丢包率） |
| **LEN (载荷长度)** | 5 | 2 | `uint16_t` 载荷字节数 `N`（最大 256） |
| **PAYLOAD** | 7 | `N` | 业务数据结构体 |
| **CRC16** | `7 + N` | 2 | 对 `[VER ... PAYLOAD]` 计算 CRC16-MODBUS |

### 3.2 命令字 (`CMD`) 与 Payload 结构体定义

1. **`0x01`：遥测数据上报 (STM32 $\rightarrow$ ESP32-C5，10Hz~50Hz)**
   ```c
   #pragma pack(push, 1)
   typedef struct {
       uint32_t timestamp_ms;   // STM32 系统运行时间戳 (xTaskGetTickCount)
       uint16_t engine_rpm;     // 发动机转速 (rpm)
       uint8_t  vehicle_speed;  // 车速 (km/h)
       int8_t   coolant_temp;   // 冷却液温度 (°C)
       uint16_t battery_mv;     // 电瓶电压 (mV)
       uint32_t can_rx_count;   // 累计接收 CAN 帧数
       uint16_t can_err_count;  // CAN 错误计数
   } TelemetryPayload_t;        // 总计 16 Bytes
   #pragma pack(pop)
   ```

2. **`0x02`：心跳与链路状态同步 (双向，1Hz)**
   ```c
   #pragma pack(push, 1)
   typedef struct {
       uint8_t wifi_connected;  // 0:断开, 1:已连Wi-Fi
       uint8_t mqtt_connected;  // 0:断开, 1:已连云端Broker
       int8_t  wifi_rssi;       // Wi-Fi 信号强度 (dBm)
       uint8_t system_load;     // CPU 负载或状态标志
   } HeartbeatPayload_t;        // 总计 4 Bytes
   #pragma pack(pop)
   ```

3. **`0x10`：云端远程控制指令 (ESP32-C5 $\rightarrow$ STM32)**
   ```c
   #pragma pack(push, 1)
   typedef struct {
       uint8_t target_id;       // 0x01:板载LED, 0x02:模拟CAN故障注入, 0x03:清零统计
       uint8_t action;          // 0x00:关闭/停止, 0x01:开启/触发
       uint16_t param;          // 附加参数（如上报频率调整）
   } ControlCmdPayload_t;       // 总计 4 Bytes
   #pragma pack(pop)
   ```

4. **`0x11`：控制指令应答 ACK (STM32 $\rightarrow$ ESP32-C5)**
   ```c
   #pragma pack(push, 1)
   typedef struct {
       uint8_t ack_seq;         // 对应控制指令的 SEQ
       uint8_t result;          // 0x00:成功, 0x01:参数非法, 0x02:执行失败
   } AckPayload_t;              // 总计 2 Bytes
   #pragma pack(pop)
   ```

---

## 4. 阶段一：STM32 底层驱动与中间件开发（核心基石）

> **给 Antigravity 的开发提示**：本阶段完全不依赖 ESP32 和网络，可通过串口助手发送十六进制测试帧验证 STM32 的零丢包解析能力。

### 4.1 步骤 1：RingBuffer 与 CRC16 中间件 (`Middlewares/`)
* **实现要求**：
  * `ring_buffer.h/.c`：维护 `uint8_t *buffer`、`uint16_t head`、`uint16_t tail`、`uint16_t size`（建议大小为 `1024`，必须是 2 的幂次方以便用位与 `& (size - 1)` 加速）。
  * 提供 `RingBuffer_WriteBlock()`（供 DMA 中断调用，覆盖旧数据时递增 `overflow_count` 统计）和 `RingBuffer_ReadByte()`（供解析任务调用）。
  * `crc16.h/.c`：实现标准查表法或计算法 CRC16-MODBUS（多项式 `0xA001`，初值 `0xFFFF`）。

### 4.2 步骤 2：USART1 高速循环 DMA + 空闲中断 (`Drivers/BSP/bsp_uart_dma.c`)
* **硬件配置要点**：
  * `USART1` 波特率设为 `921600`，开启 `USART_IT_IDLE`（空闲中断）。
  * `DMA1_Channel5`（USART1_RX）配置为 **`DMA_CIRCULAR`（循环模式）**，内存地址递增，外设地址固定，缓冲区 `uint8_t s_dma_rx_buf[256]`。
  * `DMA1_Channel4`（USART1_TX）配置为 **`DMA_NORMAL`（普通模式）**，发送前需通过 FreeRTOS 二值信号量 `xTxDoneSem` 保护，防止多线程同时调用 `HAL_UART_Transmit_DMA` 导致总线忙冲突。
* **核心数据搬运逻辑**：
  * 在 `DMA1_Channel5_IRQHandler`（半传输 HT、传输完成 TC）以及 `USART1_IRQHandler`（检测到 IDLE 标志位清除后）中，计算 `DMA_Rx_Pos = sizeof(s_dma_rx_buf) - __HAL_DMA_GET_COUNTER(&hdma_usart1_rx)`。
  * 对比上一次位置 `s_last_pos`，处理循环回绕情况，将新收到的数据块写入 `g_uart_rx_rb`，并通过 `xTaskNotifyFromISR()` 唤醒串口解析任务。

### 4.3 步骤 3：有限状态机（FSM）协议解包器 (`Middlewares/tbox_protocol.c`)
* **状态定义**：
  ```c
  typedef enum {
      FSM_STATE_SOF1 = 0,   // 等待 0xAA
      FSM_STATE_SOF2,       // 等待 0x55
      FSM_STATE_VER,        // 读取版本号
      FSM_STATE_CMD,        // 读取命令字
      FSM_STATE_SEQ,        // 读取序列号（检查是否与 last_seq + 1 相等，不等则 lost_pkt++）
      FSM_STATE_LEN_L,      // 长度低字节
      FSM_STATE_LEN_H,      // 长度高字节（若 len > MAX_PAYLOAD_SIZE 则复位状态机）
      FSM_STATE_PAYLOAD,    // 循环接收 len 个字节
      FSM_STATE_CRC_L,      // CRC 低字节
      FSM_STATE_CRC_H       // CRC 高字节，校验通过则触发回调，失败则 crc_err++
  } ParserState_t;
  ```

### 4.4 步骤 4：硬件 I2C1 + DMA 刷新 OLED (`Drivers/BSP/bsp_oled_dma.c`)
* **为什么用 DMA 刷屏**：软件模拟 I2C 刷一次 128x64 全屏（1024 字节显存）需要阻塞 CPU 约 15~20ms，会严重影响实时性；使用硬件 `I2C1` (400kHz) + `DMA1_Channel6` 仅需后台异步传输，CPU 占用率接近 0%。
* **显存架构**：
  * 定义全局显存 `static uint8_t s_oled_gram[8][128];`（8 页，每页 128 列）。
  * 所有画点、显示字符函数只修改 `s_oled_gram` 数组，不操作 I2C 总线。
  * 刷新函数 `OLED_Refresh_DMA()` 按页依次发送页地址命令，随后调用 `HAL_I2C_Mem_Write_DMA(&hi2c1, 0x78, 0x40, I2C_MEMADD_SIZE_8BIT, s_oled_gram[page], 128)`，利用 `HAL_I2C_MemTxCpltCallback` 链式触发下一页传输，直至 8 页全部刷完。

---

## 5. 阶段二：FreeRTOS 多任务架构设计 (`App/`)

在 `App/app_tasks.c` 中创建以下 4 个核心任务（按优先级从高到低排列）：

| 任务名称 | 优先级 | 栈大小 (Words) | 触发方式 | 核心职责 |
| :--- | :--- | :--- | :--- | :--- |
| **`Task_UartParser`** | `osPriorityHigh` (4) | 256 (1KB) | 任务通知 (`ulTaskNotifyTake`) | 从 RingBuffer 取字节喂给 FSM 状态机；解析出控制指令后执行并回复 ACK |
| **`Task_CanAcquire`** | `osPriorityAboveNormal` (3) | 256 (1KB) | 队列等待 / 20ms 周期 | 读取硬件 CAN 报文（若无外部节点，则生成逼真的正弦波动车速/转速仿真数据）写入 `xTelemetryQueue` |
| **`Task_TelemetryTx`** | `osPriorityNormal` (2) | 256 (1KB) | 队列阻塞读取 (`xQueueReceive`) | 从队列取出遥测数据，封装为 `0x01` 二进制帧，计算 CRC16 后通过 USART1 DMA 发送给 ESP32-C5 |
| **`Task_OledUi`** | `osPriorityLow` (1) | 256 (1KB) | 固定周期 (`vTaskDelayUntil` 200ms) | 更新显存并触发 `OLED_Refresh_DMA()`，展示系统核心监控指标 |

### 5.1 OLED 仪表盘布局规划（128x64 像素，共 4 行 16x16 或 8 行 8x6 字符）
```text
+--------------------------------+
| T-BOX v1.0   WiFi:OK  MQTT:OK  |  <-- 第1行：系统标题 + 云端链路状态
|--------------------------------|
| RPM: 2450    SPD: 68 km/h      |  <-- 第2行：实时车辆核心遥测
| BAT: 13.8V   TMP: 82 C         |  <-- 第3行：电瓶电压 + 水温
|--------------------------------|
| TX:1204 RX:45 CRC:0 LOST:0     |  <-- 第4行：通信健壮性硬件统计
+--------------------------------+
```

---

## 6. 阶段三：ESP32-C5 无线网关固件开发

在 ESP32-C5（建议使用 ESP-IDF v5.x 或 Arduino-ESP32 3.x）中实现以下三个核心模块：

1. **UART 高速接收与 FSM 解析任务 (`uart_bridge_task`)**：
   * 配置 `UART_NUM_1`，波特率 `921600`，RX/TX 环形缓冲区设为 `2048` 字节。
   * 复用与 STM32 完全一致的 `tbox_protocol.c` 状态机代码，实现无缝对接。
   * 每 1 秒向 STM32 发送一次 `0x02` 心跳帧，同步当前的 Wi-Fi 连接状态、RSSI 信号强度和 MQTT 连接状态。

2. **Wi-Fi 6 连接与断线重连管理 (`wifi_manager`)**：
   * 启用 Station 模式连接路由器（支持 2.4GHz / 5GHz 双频 Wi-Fi 6）。
   * 注册事件循环，断开后采用指数退避算法（1s, 2s, 4s... 最大 30s）自动重连。

3. **MQTT 双向遥测与控制引擎 (`mqtt_client_task`)**：
   * **上行发布 Topic**：`tbox/device01/telemetry`（QoS 0，保证高吞吐低延迟）
     ```json
     {
       "ts": 1731740000,
       "rpm": 2450,
       "spd": 68,
       "temp": 82,
       "bat_mv": 13800,
       "can_rx": 1204,
       "rssi": -54
     }
     ```
   * **下行订阅 Topic**：`tbox/device01/cmd`（QoS 1，保证控制指令必达）
     ```json
     {
       "target": 1,
       "action": 1,
       "param": 0
     }
     ```
     收到 JSON 后解析字段，封装为 `0x10` 二进制帧通过 UART 发给 STM32，收到 STM32 的 `0x11` ACK 后向 `tbox/device01/ack` 发布执行结果。

---

## 7. 阶段四：阿里云轻量应用服务器云端部署

登录你的阿里云轻量应用服务器（Ubuntu/Debian），新建 `tbox-cloud` 目录并创建 `docker-compose.yml`：

在 `docker-compose.yml` 同目录创建 `.env`，填写 `INFLUXDB_ADMIN_PASSWORD`、`INFLUXDB_ADMIN_TOKEN` 和 `GRAFANA_ADMIN_PASSWORD`。

```yaml
version: '3.8'

services:
  emqx:
    image: emqx/emqx:5.8.0
    container_name: tbox-emqx
    restart: always
    ports:
      - "1883:1883"     # MQTT 设备接入端口 (需在阿里云防火墙放行)
      - "18083:18083"   # EMQX Web 控制台 (默认账号 admin / public)
    environment:
      - EMQX_NAME=emqx
      - EMQX_HOST=127.0.0.1

  influxdb:
    image: influxdb:2.7
    container_name: tbox-influxdb
    restart: always
    ports:
      - "8086:8086"
    volumes:
      - ./influxdb_data:/var/lib/influxdb2
    environment:
      - DOCKER_INFLUXDB_INIT_MODE=setup
      - DOCKER_INFLUXDB_INIT_USERNAME=admin
      - DOCKER_INFLUXDB_INIT_PASSWORD=${INFLUXDB_ADMIN_PASSWORD:?set INFLUXDB_ADMIN_PASSWORD}
      - DOCKER_INFLUXDB_INIT_ORG=tbox_org
      - DOCKER_INFLUXDB_INIT_BUCKET=telemetry_bucket
      - DOCKER_INFLUXDB_INIT_ADMIN_TOKEN=${INFLUXDB_ADMIN_TOKEN:?set INFLUXDB_ADMIN_TOKEN}

  telegraf:
    image: telegraf:1.30
    container_name: tbox-telegraf
    restart: always
    depends_on:
      - emqx
      - influxdb
    volumes:
      - ./telegraf.conf:/etc/telegraf/telegraf.conf:ro
    environment:
      - INFLUXDB_ADMIN_TOKEN=${INFLUXDB_ADMIN_TOKEN:?set INFLUXDB_ADMIN_TOKEN}

  grafana:
    image: grafana/grafana:11.0.0
    container_name: tbox-grafana
    restart: always
    ports:
      - "3000:3000"     # Grafana 可视化大屏端口 (需在阿里云防火墙放行)
    depends_on:
      - influxdb
    volumes:
      - ./grafana_data:/var/lib/grafana
    environment:
      - GF_SECURITY_ADMIN_USER=admin
      - GF_SECURITY_ADMIN_PASSWORD=${GRAFANA_ADMIN_PASSWORD:?set GRAFANA_ADMIN_PASSWORD}
```

配套创建 `telegraf.conf` 实现 MQTT 到 InfluxDB 的零代码数据入库：
```toml
[[inputs.mqtt_consumer]]
  servers = ["tcp://emqx:1883"]
  topics = ["tbox/+/telemetry"]
  data_format = "json"
  json_name_key = "measurement"
  tag_keys = ["device_id"]

[[outputs.influxdb_v2]]
  urls = ["http://influxdb:8086"]
  token = "${INFLUXDB_ADMIN_TOKEN}"
  organization = "tbox_org"
  bucket = "telemetry_bucket"
```

---

## 8. Antigravity 协同开发落地执行清单（Checklist）

你可以按照以下顺序，每次让 Antigravity 帮你生成并编译验证一个模块，切忌一次性生成全部代码导致难以排错：

- [ ] **Step 1 (工程环境准备)**：在 Keil 中添加 `stm32f1xx_hal_i2c.c` 和 `stm32f1xx_hal_can.c`，开启 `stm32f1xx_hal_conf.h` 对应宏，创建 `Middlewares` 和 `App` 文件夹并加入头文件路径。
- [ ] **Step 2 (中间件与单元测试)**：让 AI 编写 `Middlewares/ring_buffer.c/.h`、`crc16.c/.h` 和 `tbox_protocol.c/.h`（纯 C 代码，零硬件依赖）。
- [ ] **Step 3 (硬件 I2C + DMA 刷屏)**：编写 `Drivers/BSP/bsp_oled_dma.c/.h`，在 `main.c` 中测试点亮屏幕并显示静态仪表盘框架。
- [ ] **Step 4 (USART1 循环 DMA 闭环测试)**：编写 `Drivers/BSP/bsp_uart_dma.c/.h`，用 USB-TTL 连接 `PA9/PA10`，通过电脑串口助手以 921600 波特率连续高速发送 `0x10` 控制帧，确认 OLED 上的 `RX` 计数狂飙且 `CRC`、`LOST` 始终为 `0`。
- [ ] **Step 5 (FreeRTOS 多任务联调)**：迁移至 `App/` 下的 4 个 FreeRTOS 任务，运行模拟 CAN 采集任务，观察 OLED 实时刷新转速、车速波形。
- [ ] **Step 6 (ESP32-C5 网关接入)**：烧录 ESP32-C5 固件，飞线连接 STM32 `USART1`，确认 OLED 第一行 `WiFi:OK` 亮起。
- [ ] **Step 7 (云端大屏上线)**：在阿里云服务器运行 `docker-compose up -d`，配置 Grafana 仪表盘，实现手机/电脑浏览器实时查看车辆遥测曲线并下发远程点灯指令。