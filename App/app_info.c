#include "app_info.h"
#include "ota_metadata.h"
#include "crc32.h"
#include "stm32f1xx_hal.h"
#include <cstdint>
#include <stdint.h>
#include <string.h>
#include <stdio.h>

/* 校验单页元数据记录是否完整有效 */
static bool Meta_IsValid(const Ota_Record_t *rec)
{
    if (rec->magic != OTA_META_MAGIC) return false;
    if (rec->format_ver != OTA_META_FORMAT_VER) return false;
    if (rec->commit_flag != OTA_META_COMMIT_FLAG) return false;

    uint32_t calc = CRC32_Calculate((const uint8_t *)rec, offsetof(Ota_Record_t, record_crc32));

    return (calc == rec->record_crc32);
} 

/* 读取 A/B 两页中 generation 最大的合法记录，返回 0 表示无有效记录 */
static uint32_t Meta_ReadLatest(Ota_Record_t *out_rec)
{
    const Ota_Record_t *rec_a = (const Ota_Record_t *)OTA_META_PAGE_A_ADDR;
    const Ota_Record_t *rec_b = (const Ota_Record_t *)OTA_META_PAGE_B_ADDR;

    bool valid_a = Meta_IsValid(rec_a);
    bool valid_b = Meta_IsValid(rec_b);

    if (valid_a && valid_b)
    {
        if(rec_a->generation >= rec_b->generation)
        {
            *out_rec = *rec_a;
            return OTA_META_PAGE_A_ADDR;
        }
        else
        {
            *out_rec = *rec_b;
            return OTA_META_PAGE_B_ADDR;
        }
    }
    else if (valid_a)
    {
        *out_rec = *rec_a;
        return OTA_META_PAGE_A_ADDR;
    }
    else if (valid_b)
    {
        *out_rec = *rec_b;
        return OTA_META_PAGE_B_ADDR;
    }
    
    return 0;
    
}


/* 向另一块备用元数据页写入新记录（两阶段提交防断电） */
static bool Meta_WriteNext(uint32_t current_addr, Ota_Record_t *new_rec)
{
    uint32_t target_addr = (current_addr == OTA_META_PAGE_A_ADDR) ? OTA_META_PAGE_B_ADDR : OTA_META_PAGE_A_ADDR;

    new_rec->generation += 1;
    new_rec->record_crc32 = CRC32_Calculate((const uint8_t *)new_rec, offsetof(Ota_Record_t, record_crc32));

    new_rec->commit_flag = OTA_META_COMMIT_FLAG;

    HAL_FLASH_Unlock();

    /* 1. 擦除目标页 */
    FLASH_EraseInitTypeDef erase = {0};
    uint32_t page_error = 0;
    erase.TypeErase = FLASH_TYPEERASE_PAGES;
    erase.PageAddress = target_addr;
    erase.NbPages = 1;
    if (HAL_FLASHEx_Erase(&erase, &page_error) != HAL_OK)
    {
        HAL_FLASH_Lock();
        return false; 
    }

    /* 2. 先写入除 commit_flag 之外的前面所有半字 */
    const uint16_t *src = (const uint16_t *)new_rec;
    uint32_t words_before_flag = offsetof(Ota_Record_t, commit_flag) / 2;
    for (uint32_t i = 0; i < words_before_flag; i++)
    {
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, target_addr + i * 2, src[i]) != HAL_OK)
        {
            HAL_FLASH_Lock();
            return false;
        }
    }

    /* 3. 最后原子写入尾标 commit_flag (0x5AA5) */
    if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD,
                          target_addr + offsetof(Ota_Record_t, commit_flag),
                          new_rec->commit_flag) != HAL_OK)
    {
        HAL_FLASH_Lock();
        return false;
    }
    HAL_FLASH_Lock();

    /* 4. 读回全结构一致性校验 */
    return (memcmp((const void *)target_addr, new_rec, sizeof(Ota_Record_t)) == 0);
}

void App_ConfirmBootIfNeeded(void)
{
    Ota_Record_t rec;
    uint32_t cur_addr = Meta_ReadLatest(&rec);

    if(cur_addr != 0 && rec.state == OTA_STATE_TRIAL)
    {
        rec.state = OTA_STATE_CONFIRMED;
        if(Meta_WriteNext(cur_addr, &rec))
        {
            printf("[OTA] New firmware v%u.%u.%u CONFIRMED!\r\n",
                   (unsigned)((APP_FW_VERSION >> 16) & 0xFF),
                   (unsigned)((APP_FW_VERSION >> 8) & 0xFF),
                   (unsigned)(APP_FW_VERSION & 0xFF));
        }
        else
        {
            printf("[OTA] Confirm write FAILED!\r\n");
        }
    }
}

uint8_t App_IsBootConfirmed(void)
{
    Ota_Record_t rec;
    uint32_t cur_addr = Meta_ReadLatest(&rec);
    if (cur_addr != 0 && rec.state == OTA_STATE_CONFIRMED)
    {
        return 1;
    }

    return 0;
}