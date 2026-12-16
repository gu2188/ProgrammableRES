#ifndef SC_CONFIG_H
#define SC_CONFIG_H

/* ==========================================================================
 * SCGUI Configuration for ProgrammableRES (STM32G474CBT6 + 0.96" ST7735S)
 * ========================================================================== */

#define SC_SCREEN_WIDTH             (160)
#define SC_SCREEN_HEIGHT            (80)

/*
 * Double-buffered PFB:
 *   Total buffer = 160 * 40 * 2B = 12.8 KB RAM (out of 128 KB SRAM).
 *   Each half-buffer = 160 * 20 = 3200 pixels (exact fit for an 80x40 quadrant
 *   from sc_invalidate_all(), or 20 full-width scanlines).
 *   While SPI1 DMA1_Channel1 transmits half A, CPU renders half B in parallel.
 */
#define SC_PFB_BUF_SIZE             (SC_SCREEN_WIDTH * 40)
#define SC_LCD_DMA_2BUF             (1)
#define SC_LCD_DMA_WAP              (0) /* 16-bit SPI DMA natively sends RGB565 MSB-first */
#define SC_LCD_QSPI_ALIGN           (0)

/* Bare-draw PFB mode: full SCGUI AA primitives + 4bpp LVGL fonts + dirty rects,
 * without compiling unused touch/object-pool/keyboard frameworks. */
#define SC_USER_OBJ                 (0)
#define SC_TOUCH_ENABLE             (0)
#define SC_EXTERNAL_FONT_ENABLE     (0)
#define SC_DIRTY_FPS_DEBUG          (0)
#define SC_DIRTY_BUCKET_N           (6)
#define SC_FONT_MAX                 (4)
#define SC_MAX_TIMER_COUNT          (4)

/* Enable only the widgets whose direct draw routines we use */
#define SC_WIDGET_ROUND_RECT_ENABLE (1)
#define SC_WIDGET_PROGRESS_ENABLE   (1)
#define SC_WIDGET_SWITCH_ENABLE     (1)

#define SC_WIDGET_CONTAINER_ENABLE        (0)
#define SC_WIDGET_BUTTON_ENABLE           (0)
#define SC_WIDGET_IMAGE_ENABLE            (0)
#define SC_WIDGET_IMAGE_EX_ENABLE         (0)
#define SC_WIDGET_IMAGE_RGB888_ENABLE     (0)
#define SC_WIDGET_LABEL_ENABLE            (0)
#define SC_WIDGET_NUMBER_ENABLE           (0)
#define SC_WIDGET_TEXT_BOX_ENABLE         (0)
#define SC_WIDGET_MSGBOX_ENABLE           (0)
#define SC_WIDGET_COMPOSITE_ENABLE        (0)
#define SC_WIDGET_NUMERIC_KEYBOARD_ENABLE (0)
#define SC_WIDGET_KEYBOARD_ENABLE         (0)
#define SC_WIDGET_LINE_EDIT_ENABLE        (0)
#define SC_WIDGET_QCODE_ENABLE            (0)
#define SC_WIDGET_ARC_ENABLE              (0)
#define SC_WIDGET_LINE_ENABLE             (0)
#define SC_WIDGET_TRIANGLE_ENABLE         (0)
#define SC_WIDGET_EYE_ENABLE              (0)
#define SC_WIDGET_WAVEFORM_ENABLE         (0)
#define SC_WIDGET_TRANSFORM_ENABLE        (0)
#define SC_WIDGET_LIST_ITEMS_ENABLE       (0)
#define SC_WIDGET_DROPDOWN_ENABLE         (0)
#define SC_WIDGET_SEGMENT_SWITCH_ENABLE   (0)
#define SC_WIDGET_DROPDOWN_CARD_ENABLE    (0)

#endif /* SC_CONFIG_H */
