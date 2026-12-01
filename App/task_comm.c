#include "task_comm.h"
#include "task_can.h"
#include "bsp_uart_dma.h"
#include "bsp_led.h"
#include "tbox_protocol.h"
#include "app_info.h"


#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include <stdio.h>

/* ACK 优先发送队列（最多排队 4 个 ACK） */
static QueueHandle_t s_ack_queue = NULL;

void Comm_SendAck(uint8_t ack_seq, uint8_t result)
{
    TBox_AckPayload_t ack = { .ack_seq = ack_seq, .result = result };
    if (s_ack_queue != NULL)
    {
        xQueueSend(s_ack_queue, &ack, 0); // 非阻塞投递
    }
}

/**
 * @brief 遥测上报任务：固定 10Hz (100ms) 周期通过 USART1 发送 0x01 数据
 */
void Task_TelemetryTx(void *pvParameters)
{
    s_ack_queue = xQueueCreate(4, sizeof(TBox_AckPayload_t));
    TickType_t xLastWakeTime = xTaskGetTickCount();
    uint8_t tx_seq = 0;

    static uint8_t tx_frame_buffer[64];
    TBox_TelemetryPayload_t snapshot;
    TBox_AckPayload_t pending_ack;

    for (;;)
    {
        /* 1. 优先检查是否有待回复的控制 ACK */
        while (xQueueReceive(s_ack_queue, &pending_ack, 0) == pdTRUE)
        {
            uint16_t ack_len = TBox_Encode(CMD_ACK, tx_seq++, &pending_ack, 
                                          sizeof(pending_ack), tx_frame_buffer, sizeof(tx_frame_buffer));
            BSP_Uart1_Transmit_DMA(tx_frame_buffer, ack_len);
            vTaskDelay(pdMS_TO_TICKS(5)); // 留 5ms 给 DMA 发送完成
        }

        /* 2. 读取最新车辆工况快照，打包 0x01 遥测帧 */
        Telemetry_GetSnapshot(&snapshot);
        uint16_t telem_len = TBox_Encode(CMD_TELEMETRY, tx_seq++, &snapshot, 
                                        sizeof(snapshot), tx_frame_buffer, sizeof(tx_frame_buffer));

        /* 3. 异步送入 USART1 DMA 发送 */
        BSP_Uart1_Transmit_DMA(tx_frame_buffer, telem_len);

        /* 精确 100ms (10Hz) 周期延时 */
        vTaskDelayUntil(&xLastWakeTime, pdMS_TO_TICKS(100));
    }
}

/**
 * @brief 串口解包任务：从 RingBuffer 获取字节并执行控制指令
 */
void Task_UartParser(void *pvParameters)
{
    static TBox_Parser_t parser;
    static TBox_Frame_t  rx_frame;
    TBox_Parser_Init(&parser);

    uint8_t byte = 0;

    App_ConfirmBootIfNeeded();

    for (;;)
    {
        /* 只要环形队列有数据，就持续喂给状态机 */
        while (RingBuffer_ReadByte(&g_uart1_rx_rb, &byte))
        {
            if (TBox_Parser_Feed(&parser, byte, &rx_frame))
            {
                /* 收到控制指令 0x10 */
                if (rx_frame.cmd == CMD_CONTROL && rx_frame.len >= sizeof(TBox_ControlPayload_t))
                {
                    TBox_ControlPayload_t *ctrl = (TBox_ControlPayload_t *)rx_frame.payload;

                    /* 目标 0x01: 板载 PC13 LED */
                    if (ctrl->target_id == 0x01)
                    {
                        if (ctrl->action == 1)
                        {
                            BSP_LED_On();   // 远程开灯
                            printf("[REMOTE] LED Turn ON (Seq=%u)\r\n", rx_frame.seq);
                        }
                        else
                        {
                            BSP_LED_Off();  // 远程关灯
                            printf("[REMOTE] LED Turn OFF (Seq=%u)\r\n", rx_frame.seq);
                        }
                        Comm_SendAck(rx_frame.seq, 0x00); // 0x00 代表执行成功
                    }
                    else
                    {
                        Comm_SendAck(rx_frame.seq, 0x01); // 目标对象非法
                    }
                }
                /* 收到版本查询 0x12 */
                else if (rx_frame.cmd == CMD_INFO_REQ)
                {
                    uint32_t ver = APP_FW_VERSION;
                    uint8_t resp_payload[7];
                    resp_payload[0] = (uint8_t)(ver & 0xFF);
                    resp_payload[1] = (uint8_t)((ver >> 8) & 0xFF);
                    resp_payload[2] = (uint8_t)((ver >> 16) & 0xFF);
                    resp_payload[3] = (uint8_t)((ver >> 24) & 0xFF);
                    resp_payload[4] = TBOX_PROTOCOL_VER;
                    resp_payload[5] = App_IsBootConfirmed();
                    resp_payload[6] = rx_frame.seq;

                    uint8_t tx_temp[32];
                    uint16_t len = TBox_Encode(CMD_INFO_RESP, 0x00, resp_payload, 7, tx_temp, sizeof(tx_temp));
                    BSP_Uart1_Transmit_DMA(tx_temp, len);
                }
            }
        }

        /* 延时 10ms，避免过度占用 CPU */
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
