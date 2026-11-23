#ifndef __CRC16_H
#define __CRC16_H

#include <stdint.h>
#include <stddef.h>

/**
 * @brief 计算 CRC16-MODBUS 校验码 (多项式 0xA001, 初值 0xFFFF)
 * @param data 待校验数据指针
 * @param length 数据长度(字节)
 * @return 16位校验码
 * @note  输入 "123456789" 结果必须为 0x4B37
 */
uint16_t CRC16_Modbus(const uint8_t *data, size_t length);

#endif /* __CRC16_H */
