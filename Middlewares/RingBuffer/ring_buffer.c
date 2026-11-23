#include "ring_buffer.h"
#include "stdbool.h"
#include <cstdint>
#include <stdint.h>
#include <string.h>


/*初始化环形缓冲区*/
void RingBuffer_Init(RingBuffer_t *rb, uint8_t *storage, uint32_t size)
{
    rb->buffer = storage;
    rb->head = 0;
    rb->tail = 0;
    rb->overflow = 0;
    rb->size = size;
}

/*获取已用空间*/
uint32_t RingBuffer_GetUsed(const RingBuffer_t *rb)
{
    return rb->head - rb->tail;
}

/*获取剩余空间*/
uint32_t RingBuffer_GetFree(const RingBuffer_t *rb)
{
    return  rb->size - RingBuffer_GetUsed(rb);
}

bool RingBuffer_WriteByte(RingBuffer_t *rb, uint8_t byte)
{
    if(RingBuffer_GetFree(rb) == 0)
    {
        rb->overflow++;
        return false;
    }

    rb->buffer[rb->head & (rb->size - 1)] = byte;
    rb->head++;

    return true;
}

uint32_t RingBuffer_WriteBlock(RingBuffer_t *rb, const uint8_t *data, uint32_t len)
{
    uint32_t free_space = RingBuffer_GetFree(rb);
    uint32_t to_write = (len < free_space) ? len : free_space;

    if(len > free_space)
    {
        rb->overflow += (len - free_space);
    }

    if(to_write == 0)
    {
        return 0;
    }

    uint32_t mask = rb->size -1;
    uint32_t head_offset = rb->head & mask;
    uint32_t space_to_end = rb->size - head_offset;

    if(to_write < space_to_end)
    {
        /* 情况1：不需要回绕，直接一次性拷贝 */
        memcpy(&rb->buffer[head_offset], data, to_write);
    }
    else
    {
        /* 情况2：需要回绕，分两段拷贝 */
        // 第一段：从当前位置填满到数组物理末尾
        memcpy(&rb->buffer[head_offset], data, space_to_end);
        // 第二段：剩下的字节从数组下标 0 开始继续写
        memcpy(&rb->buffer[0], data + space_to_end, to_write - space_to_end);
    }

    rb->head += to_write;

    return to_write;
}



bool RingBuffer_ReadByte(RingBuffer_t *rb, uint8_t *byte)
{
    if(RingBuffer_GetUsed(rb) == 0)
    {
        return false;
    }

    *byte = rb->buffer[rb->tail & (rb->size - 1)];
    rb->tail++;

    return true;
}

uint32_t RingBuffer_ReadBlock(RingBuffer_t *rb, uint8_t *data, uint32_t len)
{
    uint32_t used = RingBuffer_GetUsed(rb);
    uint32_t to_read = (len <= used) ? len : used;

    if(to_read == 0)
    {
        return 0;
    }

    uint32_t mask = rb->size - 1;
    uint32_t tail_offset = rb->tail & mask;
    uint32_t data_to_end = rb->size - tail_offset;

    if(to_read <= data_to_end)
    {
        /* 情况1：不需要回绕，直接一次性读出 */
        memcpy(data, &rb->buffer[tail_offset], to_read);
    }
    else
    {
        /* 情况2：需要回绕，分两段读出 */
        // 第一段：从当前位置读到数组物理末尾
        memcpy(data,&rb->buffer[tail_offset], data_to_end);
        // 第二段：剩下的数据从数组下标 0 开始继续读
        memcpy(data + data_to_end, &rb->buffer[0], to_read - data_to_end);
    }

    rb->tail += to_read;
    return to_read;
}


uint32_t RingBuffer_GetAndClearOverflow(RingBuffer_t *rb)
{
    uint32_t ovf = rb->overflow;
    rb->overflow = 0;

    return ovf;
}

void RingBuffer_Reset(RingBuffer_t *rb)
{
    rb->tail = rb->head;
    rb->overflow = 0;
}
