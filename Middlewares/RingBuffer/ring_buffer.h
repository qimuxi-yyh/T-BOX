#ifndef __RING_BUFFER_H
#define __RING_BUFFER_H


#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

typedef struct {
    uint8_t *buffer;            // 缓冲区首地址指针
    uint32_t size;          // 容量（必须是 2 的整数次幂）
    volatile uint32_t head;     // 写入指针
    volatile uint32_t tail;     // 读取指针
    volatile uint32_t overflow; // 发生溢出丢弃的字节计数
} RingBuffer_t;

/* 初始化环形缓冲区 */
void RingBuffer_Init(RingBuffer_t *rb, uint8_t *storage, uint32_t capacity);


/* 获取已存数据长度与剩余空闲空间 */
uint32_t RingBuffer_GetUsed(const RingBuffer_t *rb);
uint32_t RingBuffer_GetFree(const RingBuffer_t *rb);


/* 写入单字节与写入数据块（供 DMA 中断调用） */
bool RingBuffer_WriteByte(RingBuffer_t *rb, uint8_t byte);
uint32_t RingBuffer_WriteBlock(RingBuffer_t *rb, const uint8_t *data, uint32_t len);


/* 读取单字节与读取数据块（供协议解析任务调用） */
bool RingBuffer_ReadByte(RingBuffer_t *rb, uint8_t *byte);
uint32_t RingBuffer_ReadBlock(RingBuffer_t *rb, uint8_t *data, uint32_t len);


/* 获取并清零溢出丢弃计数 */
uint32_t RingBuffer_GetAndClearOverflow(RingBuffer_t *rb);


/* 清空缓冲区 */
void RingBuffer_Reset(RingBuffer_t *rb);







#endif
