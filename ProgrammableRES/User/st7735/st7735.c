/**
 * @file    st7735.c
 * @brief   ST7735S (160x80) IPS 显示驱动与 16-bit SPI DMA 双缓冲传输实现
 */
#include "st7735.h"
#include <stddef.h>
#include <string.h>

#define DELAY 0x80

// based on Adafruit ST7735 library for Arduino
static const uint8_t
  init_cmds1[] = {            // Init for 7735R, part 1 (red or green tab)
    15,                       // 15 commands in list:
    ST7735_SWRESET,   DELAY,  //  1: Software reset, 0 args, w/delay
      150,                    //     150 ms delay
    ST7735_SLPOUT ,   DELAY,  //  2: Out of sleep mode, 0 args, w/delay
      255,                    //     500 ms delay
    ST7735_FRMCTR1, 3      ,  //  3: Frame rate ctrl - normal mode, 3 args:
      0x01, 0x2C, 0x2D,       //     Rate = fosc/(1x2+40) * (LINE+2C+2D)
    ST7735_FRMCTR2, 3      ,  //  4: Frame rate control - idle mode, 3 args:
      0x01, 0x2C, 0x2D,       //     Rate = fosc/(1x2+40) * (LINE+2C+2D)
    ST7735_FRMCTR3, 6      ,  //  5: Frame rate ctrl - partial mode, 6 args:
      0x01, 0x2C, 0x2D,       //     Dot inversion mode
      0x01, 0x2C, 0x2D,       //     Line inversion mode
    ST7735_INVCTR , 1      ,  //  6: Display inversion ctrl, 1 arg, no delay:
      0x07,                   //     No inversion
    ST7735_PWCTR1 , 3      ,  //  7: Power control, 3 args, no delay:
      0xA2,
      0x02,                   //     -4.6V
      0x84,                   //     AUTO mode
    ST7735_PWCTR2 , 1      ,  //  8: Power control, 1 arg, no delay:
      0xC5,                   //     VGH25 = 2.4C VGSEL = -10 VGH = 3 * AVDD
    ST7735_PWCTR3 , 2      ,  //  9: Power control, 2 args, no delay:
      0x0A,                   //     Opamp current small
      0x00,                   //     Boost frequency
    ST7735_PWCTR4 , 2      ,  // 10: Power control, 2 args, no delay:
      0x8A,                   //     BCLK/2, Opamp current small & Medium low
      0x2A,
    ST7735_PWCTR5 , 2      ,  // 11: Power control, 2 args, no delay:
      0x8A, 0xEE,
    ST7735_VMCTR1 , 1      ,  // 12: Power control, 1 arg, no delay:
      0x0E,
    ST7735_INVOFF , 0      ,  // 13: Don't invert display, no args, no delay
    ST7735_MADCTL , 1      ,  // 14: Memory access control (directions), 1 arg:
      ST7735_ROTATION,        //     row addr/col addr, bottom to top refresh
    ST7735_COLMOD , 1      ,  // 15: set color mode, 1 arg, no delay:
      0x05 },                 //     16-bit color

#if (defined(ST7735_IS_128X128) || defined(ST7735_IS_160X128))
  init_cmds2[] = {            // Init for 7735R, part 2 (1.44" / 1.8" display)
    2,                        //  2 commands in list:
    ST7735_CASET  , 4      ,  //  1: Column addr set, 4 args, no delay:
      0x00, 0x00,             //     XSTART = 0
      0x00, 0x7F,             //     XEND = 127
    ST7735_RASET  , 4      ,  //  2: Row addr set, 4 args, no delay:
      0x00, 0x00,             //     YSTART = 0
      0x00, 0x7F },           //     YEND = 127
#endif // ST7735_IS_128X128 || ST7735_IS_160X128

#ifdef ST7735_IS_160X80
  init_cmds2[] = {            // Init for 7735S, part 2 (160x80 display)
    3,                        //  3 commands in list:
    ST7735_CASET  , 4      ,  //  1: Column addr set, 4 args, no delay:
      0x00, 0x00,             //     XSTART = 0
      0x00, 0x4F,             //     XEND = 79
    ST7735_RASET  , 4      ,  //  2: Row addr set, 4 args, no delay:
      0x00, 0x00,             //     YSTART = 0
      0x00, 0x9F ,            //     YEND = 159
    ST7735_INVON, 0 },        //  3: Invert colors
#endif

  init_cmds3[] = {            // Init for 7735R, part 3 (red or green tab)
    4,                        //  4 commands in list:
    ST7735_GMCTRP1, 16      , //  1: Gamma Adjustments (pos. polarity), 16 args, no delay:
      0x02, 0x1c, 0x07, 0x12,
      0x37, 0x32, 0x29, 0x2d,
      0x29, 0x25, 0x2B, 0x39,
      0x00, 0x01, 0x03, 0x10,
    ST7735_GMCTRN1, 16      , //  2: Gamma Adjustments (neg. polarity), 16 args, no delay:
      0x03, 0x1d, 0x07, 0x06,
      0x2E, 0x2C, 0x29, 0x2D,
      0x2E, 0x2E, 0x37, 0x3F,
      0x00, 0x00, 0x02, 0x10,
    ST7735_NORON  ,    DELAY, //  3: Normal display on, no args, w/delay
      10,                     //     10 ms delay
    ST7735_DISPON ,    DELAY, //  4: Main screen turn on, no args w/delay
      100 };                  //     100 ms delay

static uint8_t st7735_line_buf[ST7735_WIDTH * 2];
static volatile uint8_t s_dma_busy = 0U;
static uint8_t s_spi_16bit = 0U;

static void ST7735_SetSpi16Bit(bool enable_16bit) {
    uint8_t target = enable_16bit ? 1U : 0U;
    if (s_spi_16bit == target) {
        return;
    }

    SPI_HandleTypeDef *hspi = &ST7735_SPI_PORT;
    /* Caller MUST keep TFT_CS HIGH (unselected) before changing SPI/DMA width */
    while (((hspi->Instance->SR & SPI_SR_FTLVL) != 0U) ||
           (__HAL_SPI_GET_FLAG(hspi, SPI_FLAG_BSY) != RESET)) {
    }
    __HAL_SPI_DISABLE(hspi);
    while ((hspi->Instance->SR & SPI_SR_FRLVL) != 0U) {
        (void)(*((__IO uint8_t *)&hspi->Instance->DR));
    }
    __HAL_SPI_CLEAR_OVRFLAG(hspi);

    if (enable_16bit) {
        MODIFY_REG(hspi->Instance->CR2, SPI_CR2_DS | SPI_CR2_FRXTH, SPI_DATASIZE_16BIT);
        hspi->Init.DataSize = SPI_DATASIZE_16BIT;
        if (hspi->hdmatx != NULL) {
            __HAL_DMA_DISABLE(hspi->hdmatx);
            MODIFY_REG(hspi->hdmatx->Instance->CCR, DMA_CCR_PSIZE | DMA_CCR_MSIZE,
                       DMA_PDATAALIGN_HALFWORD | DMA_MDATAALIGN_HALFWORD);
            hspi->hdmatx->Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
            hspi->hdmatx->Init.MemDataAlignment    = DMA_MDATAALIGN_HALFWORD;
        }
    } else {
        MODIFY_REG(hspi->Instance->CR2, SPI_CR2_DS | SPI_CR2_FRXTH,
                   SPI_DATASIZE_8BIT | SPI_RXFIFO_THRESHOLD_QF);
        hspi->Init.DataSize = SPI_DATASIZE_8BIT;
        if (hspi->hdmatx != NULL) {
            __HAL_DMA_DISABLE(hspi->hdmatx);
            MODIFY_REG(hspi->hdmatx->Instance->CCR, DMA_CCR_PSIZE | DMA_CCR_MSIZE,
                       DMA_PDATAALIGN_BYTE | DMA_MDATAALIGN_BYTE);
            hspi->hdmatx->Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
            hspi->hdmatx->Init.MemDataAlignment    = DMA_MDATAALIGN_BYTE;
        }
    }

    __HAL_SPI_ENABLE(hspi);
    s_spi_16bit = target;
}

static void ST7735_Select(void) {
    HAL_GPIO_WritePin(ST7735_CS_GPIO_Port, ST7735_CS_Pin, GPIO_PIN_RESET);
}

void ST7735_Unselect(void) {
    HAL_GPIO_WritePin(ST7735_CS_GPIO_Port, ST7735_CS_Pin, GPIO_PIN_SET);
}

static void ST7735_Reset(void) {
    HAL_GPIO_WritePin(ST7735_RES_GPIO_Port, ST7735_RES_Pin, GPIO_PIN_RESET);
    HAL_Delay(5);
    HAL_GPIO_WritePin(ST7735_RES_GPIO_Port, ST7735_RES_Pin, GPIO_PIN_SET);
    HAL_Delay(5);
}

static void ST7735_WriteCommand(uint8_t cmd) {
    HAL_GPIO_WritePin(ST7735_DC_GPIO_Port, ST7735_DC_Pin, GPIO_PIN_RESET);
    HAL_SPI_Transmit(&ST7735_SPI_PORT, &cmd, sizeof(cmd), HAL_MAX_DELAY);
}

static void ST7735_WriteData(uint8_t* buff, size_t buff_size) {
    HAL_GPIO_WritePin(ST7735_DC_GPIO_Port, ST7735_DC_Pin, GPIO_PIN_SET);
    while(buff_size > 0) {
        uint16_t chunk_size = buff_size > 65535 ? 65535 : (uint16_t)buff_size;
        HAL_SPI_Transmit(&ST7735_SPI_PORT, buff, chunk_size, HAL_MAX_DELAY);
        buff += chunk_size;
        buff_size -= chunk_size;
    }
}

static void ST7735_ExecuteCommandList(const uint8_t *addr) {
    uint8_t numCommands, numArgs;
    uint16_t ms;

    numCommands = *addr++;
    while(numCommands--) {
        uint8_t cmd = *addr++;
        ST7735_WriteCommand(cmd);

        numArgs = *addr++;
        // If high bit set, delay follows args
        ms = numArgs & DELAY;
        numArgs &= ~DELAY;
        if(numArgs) {
            ST7735_WriteData((uint8_t*)addr, numArgs);
            addr += numArgs;
        }

        if(ms) {
            ms = *addr++;
            if(ms == 255) ms = 500;
            HAL_Delay(ms);
        }
    }
}

static void ST7735_SetWindowBounds(uint8_t x0, uint8_t y0, uint8_t x1, uint8_t y1) {
    // column address set
    ST7735_WriteCommand(ST7735_CASET);
    uint8_t data[] = { 0x00, (uint8_t)(x0 + ST7735_XSTART), 0x00, (uint8_t)(x1 + ST7735_XSTART) };
    ST7735_WriteData(data, sizeof(data));

    // row address set
    ST7735_WriteCommand(ST7735_RASET);
    data[1] = (uint8_t)(y0 + ST7735_YSTART);
    data[3] = (uint8_t)(y1 + ST7735_YSTART);
    ST7735_WriteData(data, sizeof(data));
}

static void ST7735_SetAddressWindow(uint8_t x0, uint8_t y0, uint8_t x1, uint8_t y1) {
    ST7735_SetWindowBounds(x0, y0, x1, y1);
    // write to RAM
    ST7735_WriteCommand(ST7735_RAMWR);
}

void ST7735_WaitDmaIdle(void) {
    uint32_t start = HAL_GetTick();
    while (s_dma_busy != 0U) {
        if ((HAL_GetTick() - start) > 100U) {
            (void)HAL_SPI_Abort(&ST7735_SPI_PORT);
            ST7735_Unselect();
            s_dma_busy = 0U;
            break;
        }
    }
}

void ST7735_FlushDMA(uint16_t xs, uint16_t ys, uint16_t w, uint16_t h, uint16_t *color) {
    if ((color == NULL) || (w == 0U) || (h == 0U) ||
        (xs >= ST7735_WIDTH) || (ys >= ST7735_HEIGHT)) {
        return;
    }

    uint32_t pixel_cnt = (uint32_t)w * (uint32_t)h;
    if (pixel_cnt > 65535U) {
        return;
    }

    /* 1. Wait DMA idle (CS is HIGH), switch SPI1 to 8-bit while CS is HIGH */
    ST7735_WaitDmaIdle();
    ST7735_SetSpi16Bit(false);

    /* 2. Set CASET/RASET window in 8-bit mode, then deassert CS */
    ST7735_Select();
    ST7735_SetWindowBounds((uint8_t)xs, (uint8_t)ys,
                           (uint8_t)(xs + w - 1U), (uint8_t)(ys + h - 1U));
    ST7735_Unselect();

    /* 3. Switch SPI1 + DMA1_Channel1 to 16-bit while CS is HIGH (zero SCK glitch to LCD) */
    ST7735_SetSpi16Bit(true);

    /* 4. Assert CS, send 16-bit (0x00=NOP, 0x2C=RAMWR) with DC=LOW, then burst RGB565 via 16-bit DMA */
    ST7735_Select();
    uint16_t cmd_ramwr = (uint16_t)ST7735_RAMWR;
    HAL_GPIO_WritePin(ST7735_DC_GPIO_Port, ST7735_DC_Pin, GPIO_PIN_RESET);
    (void)HAL_SPI_Transmit(&ST7735_SPI_PORT, (uint8_t *)&cmd_ramwr, 1U, HAL_MAX_DELAY);
    HAL_GPIO_WritePin(ST7735_DC_GPIO_Port, ST7735_DC_Pin, GPIO_PIN_SET);

    s_dma_busy = 1U;
    if (HAL_SPI_Transmit_DMA(&ST7735_SPI_PORT, (uint8_t *)color, (uint16_t)pixel_cnt) != HAL_OK) {
        s_dma_busy = 0U;
        (void)HAL_SPI_Transmit(&ST7735_SPI_PORT, (uint8_t *)color, (uint16_t)pixel_cnt, HAL_MAX_DELAY);
        ST7735_Unselect();
    }
}

void HAL_SPI_TxCpltCallback(SPI_HandleTypeDef *hspi) {
    if (hspi == &ST7735_SPI_PORT) {
        ST7735_Unselect();
        s_dma_busy = 0U;
    }
}

void HAL_SPI_ErrorCallback(SPI_HandleTypeDef *hspi) {
    if (hspi == &ST7735_SPI_PORT) {
        ST7735_Unselect();
        s_dma_busy = 0U;
    }
}

void ST7735_Init(void) {
    ST7735_WaitDmaIdle();
    ST7735_SetSpi16Bit(false);
    ST7735_Select();
    ST7735_Reset();
    ST7735_ExecuteCommandList(init_cmds1);
    ST7735_ExecuteCommandList(init_cmds2);
    ST7735_ExecuteCommandList(init_cmds3);
    ST7735_Unselect();
}

void ST7735_DrawPixel(uint16_t x, uint16_t y, uint16_t color) {
    if((x >= ST7735_WIDTH) || (y >= ST7735_HEIGHT))
        return;

    ST7735_WaitDmaIdle();
    ST7735_SetSpi16Bit(false);
    ST7735_Select();

    ST7735_SetAddressWindow((uint8_t)x, (uint8_t)y, (uint8_t)x, (uint8_t)y);
    uint8_t data[] = { (uint8_t)(color >> 8), (uint8_t)(color & 0xFF) };
    ST7735_WriteData(data, sizeof(data));

    ST7735_Unselect();
}

void ST7735_FillRectangle(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color) {
    ST7735_FillRectangleFast(x, y, w, h, color);
}

void ST7735_FillRectangleFast(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color) {
    // clipping
    if((x >= ST7735_WIDTH) || (y >= ST7735_HEIGHT) || (w == 0) || (h == 0)) return;
    if((x + w - 1) >= ST7735_WIDTH) w = ST7735_WIDTH - x;
    if((y + h - 1) >= ST7735_HEIGHT) h = ST7735_HEIGHT - y;

    ST7735_WaitDmaIdle();
    ST7735_SetSpi16Bit(false);
    ST7735_Select();
    ST7735_SetAddressWindow((uint8_t)x, (uint8_t)y, (uint8_t)(x + w - 1), (uint8_t)(y + h - 1));

    // Prepare whole line in static buffer (no heap/malloc required)
    uint8_t hi = (uint8_t)(color >> 8);
    uint8_t lo = (uint8_t)(color & 0xFF);
    for(uint16_t i = 0; i < w; ++i) {
        st7735_line_buf[i * 2]     = hi;
        st7735_line_buf[i * 2 + 1] = lo;
    }

    HAL_GPIO_WritePin(ST7735_DC_GPIO_Port, ST7735_DC_Pin, GPIO_PIN_SET);
    for(uint16_t row = 0; row < h; ++row) {
        HAL_SPI_Transmit(&ST7735_SPI_PORT, st7735_line_buf, (uint16_t)(w * 2), HAL_MAX_DELAY);
    }

    ST7735_Unselect();
}

void ST7735_FillScreen(uint16_t color) {
    ST7735_FillRectangleFast(0, 0, ST7735_WIDTH, ST7735_HEIGHT, color);
}

void ST7735_FillScreenFast(uint16_t color) {
    ST7735_FillRectangleFast(0, 0, ST7735_WIDTH, ST7735_HEIGHT, color);
}

void ST7735_DrawImage(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const uint16_t* data) {
    if((x >= ST7735_WIDTH) || (y >= ST7735_HEIGHT) || (w == 0) || (h == 0)) return;
    if((x + w - 1) >= ST7735_WIDTH) return;
    if((y + h - 1) >= ST7735_HEIGHT) return;

    ST7735_WaitDmaIdle();
    ST7735_SetSpi16Bit(false);
    ST7735_Select();
    ST7735_SetAddressWindow((uint8_t)x, (uint8_t)y, (uint8_t)(x + w - 1), (uint8_t)(y + h - 1));
    ST7735_WriteData((uint8_t*)data, sizeof(uint16_t) * w * h);
    ST7735_Unselect();
}

void ST7735_DrawHLine(uint16_t x, uint16_t y, uint16_t w, uint16_t color) {
    ST7735_FillRectangleFast(x, y, w, 1, color);
}

void ST7735_DrawVLine(uint16_t x, uint16_t y, uint16_t h, uint16_t color) {
    ST7735_FillRectangleFast(x, y, 1, h, color);
}

void ST7735_DrawRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color) {
    if((w == 0) || (h == 0)) return;
    ST7735_DrawHLine(x, y, w, color);
    if(h > 1) ST7735_DrawHLine(x, (uint16_t)(y + h - 1), w, color);
    if(h > 2) {
        ST7735_DrawVLine(x, (uint16_t)(y + 1), (uint16_t)(h - 2), color);
        if(w > 1) ST7735_DrawVLine((uint16_t)(x + w - 1), (uint16_t)(y + 1), (uint16_t)(h - 2), color);
    }
}

void ST7735_InvertColors(bool invert) {
    ST7735_WaitDmaIdle();
    ST7735_SetSpi16Bit(false);
    ST7735_Select();
    ST7735_WriteCommand(invert ? ST7735_INVON : ST7735_INVOFF);
    ST7735_Unselect();
}

void ST7735_SetGamma(GammaDef gamma) {
    uint8_t val = (uint8_t)gamma;
    ST7735_WaitDmaIdle();
    ST7735_SetSpi16Bit(false);
    ST7735_Select();
    ST7735_WriteCommand(ST7735_GAMSET);
    ST7735_WriteData(&val, sizeof(val));
    ST7735_Unselect();
}
