#ifndef __TASK_COMM_H
#define __TASK_COMM_H

#include <stdint.h>

/* 发送应答 ACK 到优先队列 */
void Comm_SendAck(uint8_t ack_seq, uint8_t result);

/* 10Hz 遥测数据上报任务 */
void Task_TelemetryTx(void *pvParameters);

/* 串口 FSM 解包与控制指令执行任务 */
void Task_UartParser(void *pvParameters);

#endif /* __TASK_COMM_H */
