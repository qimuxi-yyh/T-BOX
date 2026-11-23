#ifndef __CRC32_H
#define __CRC32_H

#include <stdint.h>
#include <stddef.h>

/**
 * @brief 计算 CRC32 (ISO-HDLC / IEEE 802.3 标准)
 * @param data 待校验数据指针
 * @param length 数据字节长度
 * @return 32位校验值
 * @note  输入 "123456789" 结果必须为 0xCBF43926
 */
uint32_t CRC32_Calculate(const uint8_t *data, size_t length);

/**
 * @brief 流式增量计算 CRC32（用于分包接收固件时边收边算）
 * @param crc 上一次计算的中间 CRC 值（首次传入 0xFFFFFFFF）
 * @param data 当前数据分包
 * @param length 当前分包长度
 * @return 当前阶段的中间 CRC 值
 */
uint32_t CRC32_Update(uint32_t crc, const uint8_t *data, size_t length);

/**
 * @brief 完成流式计算，获取最终 CRC32
 */
static inline uint32_t CRC32_Final(uint32_t crc)
{
    return crc ^ 0xFFFFFFFF;
}

#endif /* __CRC32_H */
