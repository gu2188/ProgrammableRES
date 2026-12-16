#ifndef __FONT_CN12_H__
#define __FONT_CN12_H__

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FONT_CN12_WIDTH      12U
#define FONT_CN12_HEIGHT     12U

/* 14x18 粗体欧姆符号 (与 Font_11x18 高度、笔宽匹配) */
#define FONT_OMEGA18_WIDTH   14U
#define FONT_OMEGA18_HEIGHT  18U

typedef struct {
    uint16_t unicode;                /* Unicode BMP 码点 */
    uint16_t rows[FONT_CN12_HEIGHT]; /* 高 12 bit 有效 (bit15 为最左像素) */
} FontCN12_Glyph_t;

/**
 * @brief  按 Unicode 码点二分查找 12x12 中文点阵
 * @retval 指向 12 行点阵数组的指针；未找到返回 NULL
 */
const uint16_t *FontCN12_Find(uint16_t unicode);

/**
 * @brief  获取 14x18 粗体 Ω 点阵（每行高 14 bit 有效，bit15 为最左像素）
 */
const uint16_t *FontOmega18_Get(void);

#ifdef __cplusplus
}
#endif

#endif /* __FONT_CN12_H__ */
