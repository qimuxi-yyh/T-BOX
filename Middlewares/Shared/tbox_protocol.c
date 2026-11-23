#include "tbox_protocol.h"
#include "crc16.h"
#include "stdbool.h"
#include <stdint.h>
#include <string.h>

void TBox_Parser_Init(TBox_Parser_t *parser)
{
    memset(parser, 0 , sizeof(TBox_Parser_t));

    parser->state = FSM_STATE_SOF1;
}

void TBox_Parser_Reset(TBox_Parser_t *parser)
{
    parser->state = FSM_STATE_SOF1;
    parser->payload_idx = 0;
}

bool TBox_Parser_Feed(TBox_Parser_t *parser, uint8_t byte, TBox_Frame_t *out_frame)
{
    switch(parser->state)
    {
        case FSM_STATE_SOF1 :
            if(byte == TBOX_SOF1)
            {
                parser->state = FSM_STATE_SOF2;
            }
            break;
        
        case FSM_STATE_SOF2 :
            if(byte == TBOX_SOF2)
            {
                parser->state = FSM_STATE_VER;
            }
            else
            {
                parser->state = (byte == FSM_STATE_SOF1) ? FSM_STATE_SOF2 : FSM_STATE_SOF1;
            }
            break;
        
        case FSM_STATE_VER :
            parser->frame.ver = byte;
            parser->state = FSM_STATE_CMD;
            break;

        case FSM_STATE_CMD :
            parser->frame.cmd = byte;
            parser->state = FSM_STATE_SEQ;
            break;

        case FSM_STATE_SEQ :
            parser->frame.seq = byte;
            parser->state = FSM_STATE_LEN_L;
            break;

        case FSM_STATE_LEN_L :
            parser->frame.len = byte;
            parser->state = FSM_STATE_LEN_H;
            break;

        case FSM_STATE_LEN_H :
            parser->frame.len |= ((uint16_t)byte << 8);
            if(parser->frame.len > TBOX_MAX_PAYLOAD_LEN)
            {
                parser->len_errors++;
                TBox_Parser_Reset(parser);// 长度超标，立即复位状态机，防止内存越界
            }
            else if(parser->frame.len == 0)
            {
                parser->state = FSM_STATE_CRC_L;// 0 载荷直接进入 CRC
            }
            else
            {
                parser->payload_idx = 0;
                parser->state = FSM_STATE_PAYLOAD;
            }
            break;

        case FSM_STATE_PAYLOAD :
            parser->frame.payload[parser->payload_idx++] = byte;
            if(parser->payload_idx == parser->frame.len)
            {
                parser->state = FSM_STATE_CRC_L;
            }
            break;

        case FSM_STATE_CRC_L :
            parser->frame.crc16 = byte;
            parser->state = FSM_STATE_CRC_H;
            break;

        case FSM_STATE_CRC_H :
            parser->frame.crc16 |= ((uint16_t)byte << 8);
            /* 计算从 VER 到 PAYLOAD 末尾的 CRC16 */
            uint8_t crc_header[5];
            crc_header[0] = parser->frame.ver;
            crc_header[1] = parser->frame.cmd;
            crc_header[2] = parser->frame.seq;
            crc_header[3] = (uint8_t)(parser->frame.len & 0xFF);
            crc_header[4] = (uint8_t)((parser->frame.len >> 8) & 0xFF);

            uint16_t calc_crc = CRC16_Modbus(crc_header, 5);
            if(parser->frame.len > 0)
            {
                /* 使用暂存的当前值继续向后算 payload */
                // 这里利用 CRC 的中间性：先算头部5字节，或者组装一个临时内存算
                uint8_t temp_buf[5 + TBOX_MAX_PAYLOAD_LEN];
                memcpy(temp_buf, crc_header, 5);
                memcpy(temp_buf + 5, parser->frame.payload, parser->frame.len);
                calc_crc = CRC16_Modbus(temp_buf, 5 + parser->frame.len);
            }

            if (calc_crc == parser->frame.crc16)
            {
                parser->valid_frames++;
                if (out_frame)
                {
                    memcpy(out_frame, &parser->frame, sizeof(TBox_Frame_t));
                }
                TBox_Parser_Reset(parser);
                return true; // 成功解析出合法完整帧！
            }
            else
            {
                parser->crc_errors++;
                TBox_Parser_Reset(parser); // 校验失败，复位重连
            }
            break;
        default:
            TBox_Parser_Reset(parser);
            break;
    }

    return false;
}


uint16_t TBox_Encode(uint8_t cmd, uint8_t seq, const void *payload, uint16_t payload_len,
                     uint8_t *out_buf, uint16_t max_buf_len)
{
    if (payload_len > TBOX_MAX_PAYLOAD_LEN) return 0;
    uint16_t total_len = 2 + 1 + 1 + 1 + 2 + payload_len + 2; // SOF(2) + VER(1) + CMD(1) + SEQ(1) + LEN(2) + N + CRC(2)
    if (total_len > max_buf_len) return 0;
    out_buf[0] = TBOX_SOF1;
    out_buf[1] = TBOX_SOF2;
    out_buf[2] = TBOX_PROTOCOL_VER;
    out_buf[3] = cmd;
    out_buf[4] = seq;
    out_buf[5] = (uint8_t)(payload_len & 0xFF);
    out_buf[6] = (uint8_t)((payload_len >> 8) & 0xFF);
    if (payload_len > 0 && payload != NULL)
    {
        memcpy(&out_buf[7], payload, payload_len);
    }
    /* CRC 计算覆盖 [VER ... PAYLOAD] */
    uint16_t crc = CRC16_Modbus(&out_buf[2], 5 + payload_len);
    out_buf[7 + payload_len] = (uint8_t)(crc & 0xFF);         // 小端 CRC_L
    out_buf[8 + payload_len] = (uint8_t)((crc >> 8) & 0xFF);  // 小端 CRC_H
    return total_len;
}
