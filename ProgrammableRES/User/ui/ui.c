/**
 * @file    ui.c
 * @brief   板载 SCGUI 工业 UI 实现（主界面、4 宫格导航、经典预设、系统设置、15 路继电器监控）
 */
/* Encoding: UTF-8 */
#include "ui.h"
#include "app_storage.h"
#include "ec11.h"
#include "main.h"
#include "prog_res.h"
#include "sc_draw.h"
#include "sc_fonts.h"
#include "sc_gui.h"
#include "sc_icons.h"
#include "st7735.h"
#include "usb_cdc_port.h"
#include "usb_proto.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

/* ==========================================================================
 * ProgrammableRES Studio 同款翡翠绿工业暗色配色 (RGB565)
 * ========================================================================== */
#define UI_COL_BG          0x10A3U /* #121518 深炭黑画布 */
#define UI_COL_HEADER      0x1904U /* #1B2026 顶栏底色 */
#define UI_COL_CARD        0x1925U /* #1F242A 卡片表面 */
#define UI_COL_CARD_SEL    0x1164U /* #162F26 选中项翡翠暗底 */
#define UI_COL_BORDER      0x2987U /* #2C333B 卡片 1px 描边 */
#define UI_COL_BORDER_EM   0x2369U /* #256D4E 翡翠暗描边 */
#define UI_COL_EMERALD     0x2E30U /* #2DC482 工业翡翠绿主色 */
#define UI_COL_EMERALD_HI  0x3F13U /* #3EE29B 亮翡翠高光 */
#define UI_COL_EMERALD_DK  0x11C5U /* #133A29 翡翠胶囊底色 */
#define UI_COL_CYAN        0x3DFFU /* #38BDF8 冰蓝数据色 */
#define UI_COL_AMBER       0xF4E1U /* #F59E0B 琥珀黄 (步进光标/锁定) */
#define UI_COL_AMBER_DK    0x3941U /* #3D2A0B 琥珀暗底 */
#define UI_COL_AMBER_BD    0x6A62U /* #6B4E16 琥珀描边 */
#define UI_COL_RED         0xEA28U /* #EF4444 故障/失败红 */
#define UI_COL_RED_DK      0x3882U /* #3E1212 失败红暗底 */
#define UI_COL_TEXT        0xEF9EU /* #EEF2F6 亮白主文字 */
#define UI_COL_MUTED       0x8CD4U /* #8C98A4 辅助灰文字 */
#define UI_COL_DIM         0x428BU /* #45505C 暗灰前导零 */
#define UI_COL_TRACK       0x2146U /* #252B33 进度/开关轨道底色 */
#define UI_COL_PILL_OFF_BD 0x3A29U /* #3A434E 释放继电器描边 */

/* 4-Tile 图标启动台梯度配色 (RGB565) */
#define UI_COL_TILE0_HI    0x2CBFU /* #2998FF 亮蓝 */
#define UI_COL_TILE0_LO    0x0AE8U /* #0C5EC4 深蓝 */
#define UI_COL_TILE1_HI    0x1DDFU /* #18B8F8 冰青蓝 */
#define UI_COL_TILE1_LO    0x0375U /* #046CA8 深青蓝 */
#define UI_COL_TILE2_HI    0x3F13U /* #3EE29B 亮翡翠 */
#define UI_COL_TILE2_LO    0x144AU /* #128B56 深翡翠 */
#define UI_COL_TILE3_HI    0xFDE4U /* #FBBF24 亮琥珀 */
#define UI_COL_TILE3_LO    0xC361U /* #C46C08 深琥珀 */
#define UI_COL_CHK_A       0x2146U /* #252B33 棋盘暗格 A */
#define UI_COL_CHK_B       0x18E4U /* #1A1F25 棋盘暗格 B */

#define UI_TOAST_DURATION_MS 1200U

typedef enum {
    UI_PAGE_MAIN = 0,
    UI_PAGE_HUB,
    UI_PAGE_MENU,
    UI_PAGE_PRESETS,
    UI_PAGE_RELAYS
} UI_Page_t;

#define UI_HUB_COUNT 4U

typedef enum {
    MENU_ITEM_PRESETS = 0,
    MENU_ITEM_SAVE_NOW,
    MENU_ITEM_BOOT_MODE,
    MENU_ITEM_RELAY_MAP,
    MENU_ITEM_INVERT,
    MENU_ITEM_RESET,
    MENU_ITEM_BACK,
    MENU_ITEM_COUNT
} UI_MenuItem_t;

/* 步进表：对应 XXX.X kΩ 从右到左的 4 个数字位 */
static const uint32_t s_step_values[4] = { 100U, 1000U, 10000U, 100000U };
static const char    *s_step_labels[4] = { "100\xCE\xA9", "1k\xCE\xA9", "10k\xCE\xA9", "100k\xCE\xA9" };

/* 快捷阻值预设表 */
typedef struct {
    const char *label;
    uint32_t    ohm; /* 0 表示返回 */
} UI_Preset_t;

static const UI_Preset_t s_presets[] = {
    { "100\xCE\xA9",   100U    },
    { "1.0k\xCE\xA9",  1000U   },
    { "10.0k\xCE\xA9", 10000U  },
    { "50.0k\xCE\xA9", 50000U  },
    { "100k\xCE\xA9",  100000U },
    { "250k\xCE\xA9",  250000U },
    { "500k\xCE\xA9",  500000U },
    { "返回",          0U      }
};
#define UI_PRESET_COUNT (sizeof(s_presets) / sizeof(s_presets[0]))

/* 运行时状态 */
static AppConfig_t s_cfg;
static UI_Page_t   s_page          = UI_PAGE_MAIN;
static uint8_t     s_hub_sel       = 0U;
static uint8_t     s_menu_sel      = 0U;
static uint8_t     s_menu_top      = 0U;
static uint8_t     s_preset_sel    = 0U;
static uint8_t     s_preset_top    = 0U;

static bool        s_panel_locked  = false;
static uint8_t     s_last_usb_st   = 0xFFU; /* 0=未连, 1=已枚举, 2=上位机就绪 */

/* 顶部状态 Toast */
static const char *s_toast_text    = NULL;
static color_t     s_toast_color   = UI_COL_EMERALD_HI;
static color_t     s_toast_bg      = UI_COL_EMERALD_DK;
static uint32_t    s_toast_until   = 0U;

/* 进度条与 4-Tile 启动台梯度纹理 */
static sc_texture_t s_bar_grad;
static sc_texture_t s_hub_grad[UI_HUB_COUNT];

/* ==========================================================================
 * 底层绘图封装 (基于 SCGUI PFB 抗锯齿原语)
 * ========================================================================== */
static void ui_scgui_flush(uint16_t xs, uint16_t ys, uint16_t w, uint16_t h, color_t *color)
{
    ST7735_FlushDMA(xs, ys, w, h, color);
}

static void ui_draw_card(sc_pfb_t *pfb, int16_t x, int16_t y, uint16_t w, uint16_t h,
                         uint8_t radius, uint8_t border, color_t bd_col, color_t fill_col)
{
    rect_t r = { x, y, w, h };
    (void)sc_draw_Rounded_mask(pfb, r, radius, border, bd_col, fill_col, 255U, 0U, NULL);
}

static void ui_draw_text(sc_pfb_t *pfb, int16_t x, int16_t y, uint16_t w, uint16_t h,
                         const char *text, uint8_t font_id, color_t fg, sc_align_t align)
{
    rect_t box = { x, y, w, h };
    sc_draw_text_aligned(pfb, box, text, font_id, 0U, fg, NULL, align, 0, 255U, 0U);
}

static void ui_invalidate_header(void)
{
    (void)sc_invalidate_area((area_t){ 0, 0, SC_SCREEN_WIDTH, 15 });
}

static void ui_invalidate_body(void)
{
    (void)sc_invalidate_area((area_t){ 0, 15, SC_SCREEN_WIDTH, SC_SCREEN_HEIGHT });
}

static void ui_show_toast(const char *msg, color_t fg, color_t bg)
{
    s_toast_text  = msg;
    s_toast_color = fg;
    s_toast_bg    = bg;
    s_toast_until = HAL_GetTick() + UI_TOAST_DURATION_MS;
    ui_invalidate_header();
}

static void ui_apply_display_invert(void)
{
    /* 0.96" IPS 正常显示需 INVON=true；开启反显时切换为 INVOFF=false */
    ST7735_InvertColors(s_cfg.invert_color == 0U);
}

static uint8_t ui_get_usb_state(void)
{
    if (UsbCdc_IsReady()) {
        return 2U;
    }
    if (UsbCdc_IsConfigured()) {
        return 1U;
    }
    return 0U;
}

/* ==========================================================================
 * 公共顶栏 (y = 0..14)
 * ========================================================================== */
static void ui_draw_header(sc_pfb_t *pfb, const char *title,
                           const char *badge_text, color_t badge_fg,
                           color_t badge_bg, color_t badge_bd, bool show_dot)
{
    sc_draw_fill_rect(pfb, 0, 0, SC_SCREEN_WIDTH, 14, UI_COL_HEADER);
    sc_draw_fill_rect(pfb, 0, 14, SC_SCREEN_WIDTH, 1, UI_COL_BORDER);

    /* 左侧翡翠绿工业标识竖条 */
    ui_draw_card(pfb, 4, 3, 3, 8, 1U, 0U, UI_COL_EMERALD, UI_COL_EMERALD);

    /* 标题文字 */
    ui_draw_text(pfb, 10, 1, 88, 12, title, UI_FONT_ID_UI12, UI_COL_TEXT,
                 (sc_align_t)(ALIGN_LEFT | ALIGN_VER));

    /* 右侧 Toast 优先于常态徽章 */
    const char *r_txt = badge_text;
    color_t     r_fg  = badge_fg;
    color_t     r_bg  = badge_bg;
    color_t     r_bd  = badge_bd;
    bool        r_dot = show_dot;

    if (s_toast_text != NULL) {
        r_txt = s_toast_text;
        r_fg  = s_toast_color;
        r_bg  = s_toast_bg;
        r_bd  = s_toast_color;
        r_dot = false;
    }

    if (r_txt != NULL) {
        const lv_font_t *f = sc_get_font(UI_FONT_ID_UI12);
        uint16_t tw = 0U;
        uint16_t th = 0U;
        (void)sc_text_measure_lines(r_txt, f, 0U, &tw, &th, NULL);
        uint16_t dot_pad = r_dot ? 6U : 0U;
        uint16_t pw = (uint16_t)(tw + dot_pad + 8U);
        if (pw < 26U) {
            pw = 26U;
        }
        if (pw > 64U) {
            pw = 64U;
        }
        int16_t px = (int16_t)(SC_SCREEN_WIDTH - 3 - (int16_t)pw);
        ui_draw_card(pfb, px, 1, pw, 12, 3U, 1U, r_bd, r_bg);

        if (r_dot) {
            ui_draw_card(pfb, (int16_t)(px + 4), 5, 4, 4, 2U, 0U, r_fg, r_fg);
            ui_draw_text(pfb, (int16_t)(px + 9), 1, (uint16_t)(pw - 11U), 12,
                         r_txt, UI_FONT_ID_UI12, r_fg, ALIGN_CENTER);
        } else {
            ui_draw_text(pfb, (int16_t)(px + 1), 1, (uint16_t)(pw - 2U), 12,
                         r_txt, UI_FONT_ID_UI12, r_fg, ALIGN_CENTER);
        }
    }
}

/* ==========================================================================
 * 页面 1：主界面 (上位机同款翡翠绿仪表卡片)
 * ========================================================================== */
static void ui_draw_page_main(sc_pfb_t *pfb)
{
    /* 1. 顶栏状态徽章 */
    if (s_panel_locked) {
        ui_draw_header(pfb, "程控电阻", "锁定", UI_COL_AMBER, UI_COL_AMBER_DK, UI_COL_AMBER, true);
    } else if (s_last_usb_st == 2U) {
        ui_draw_header(pfb, "程控电阻", "USB", UI_COL_EMERALD_HI, UI_COL_EMERALD_DK, UI_COL_EMERALD, true);
    } else if (s_last_usb_st == 1U) {
        ui_draw_header(pfb, "程控电阻", "USB", UI_COL_CYAN, UI_COL_CARD, UI_COL_BORDER, true);
    } else {
        ui_draw_header(pfb, "程控电阻", "运行", UI_COL_EMERALD_HI, UI_COL_EMERALD_DK, UI_COL_BORDER_EM, true);
    }

    /* 2. 中央阻值主卡片 (x=3, y=17, w=154, h=39) */
    ui_draw_card(pfb, 3, 17, 154, 39, 5U, 1U, UI_COL_BORDER, UI_COL_CARD);
    /* 左侧翡翠绿激活竖线 */
    ui_draw_card(pfb, 6, 22, 2, 29, 1U, 0U, UI_COL_EMERALD, UI_COL_EMERALD);

    uint32_t ohm = PRes_GetOhm();
    uint8_t d0 = (uint8_t)((ohm / 100000U) % 10U); /* 百k */
    uint8_t d1 = (uint8_t)((ohm / 10000U)  % 10U); /* 十k */
    uint8_t d2 = (uint8_t)((ohm / 1000U)   % 10U); /* 个k */
    uint8_t d3 = (uint8_t)((ohm / 100U)    % 10U); /* 0.1k */

    static const int16_t s_digit_x[4] = { 66, 44, 29, 14 }; /* 对应 step_idx 0..3 */
    const lv_font_t *f_num = sc_get_font(UI_FONT_ID_NUM24);

    color_t c0 = (s_cfg.step_idx == 3U) ? UI_COL_EMERALD_HI : ((ohm >= 100000U) ? UI_COL_TEXT : UI_COL_DIM);
    color_t c1 = (s_cfg.step_idx == 2U) ? UI_COL_EMERALD_HI : ((ohm >= 10000U)  ? UI_COL_TEXT : UI_COL_DIM);
    color_t c2 = (s_cfg.step_idx == 1U) ? UI_COL_EMERALD_HI : UI_COL_TEXT;
    color_t c3 = (s_cfg.step_idx == 0U) ? UI_COL_EMERALD_HI : UI_COL_TEXT;

    char ch_buf[2] = { 0, 0 };
    ch_buf[0] = (char)('0' + d0);
    sc_draw_str_range_opa(pfb, 14, 19, ch_buf, NULL, c0, NULL, f_num, 0U, NULL, 255U);
    ch_buf[0] = (char)('0' + d1);
    sc_draw_str_range_opa(pfb, 29, 19, ch_buf, NULL, c1, NULL, f_num, 0U, NULL, 255U);
    ch_buf[0] = (char)('0' + d2);
    sc_draw_str_range_opa(pfb, 44, 19, ch_buf, NULL, c2, NULL, f_num, 0U, NULL, 255U);
    sc_draw_str_range_opa(pfb, 59, 19, ".",    NULL, UI_COL_MUTED, NULL, f_num, 0U, NULL, 255U);
    ch_buf[0] = (char)('0' + d3);
    sc_draw_str_range_opa(pfb, 66, 19, ch_buf, NULL, c3, NULL, f_num, 0U, NULL, 255U);

    /* 翡翠绿单位 kΩ */
    sc_draw_str_range_opa(pfb, 84, 19, "k\xCE\xA9", NULL, UI_COL_EMERALD, NULL, f_num, 0U, NULL, 255U);

    /* 选中数字位下方琥珀色圆角指示条 */
    ui_draw_card(pfb, (int16_t)(s_digit_x[s_cfg.step_idx] + 1), 43, 13, 3, 1U, 0U,
                 UI_COL_AMBER, UI_COL_AMBER);

    /* 卡片底部的量程翡翠渐变进度条 (x=14, y=49, w=95, h=4) */
    uint32_t pct = ((ohm - PRES_MIN_OHM) * 100U) / (PRES_MAX_OHM - PRES_MIN_OHM);
    if (pct > 100U) {
        pct = 100U;
    }
    sc_progress_t prog = {
        .texture = &s_bar_grad,
        .fg      = UI_COL_EMERALD,
        .bg      = UI_COL_BORDER,
        .cb      = NULL,
        .value   = (uint8_t)pct,
        .opa     = 255U
    };
    sc_lcd_draw_progress(pfb, 14, 49, 95, 4, &prog);

    /* 右侧堆叠参数胶囊：上=步进档位 (琥珀), 下=吸合计数 (翡翠) */
    ui_draw_card(pfb, 114, 21, 39, 14, 3U, 1U, UI_COL_AMBER_BD, UI_COL_AMBER_DK);
    ui_draw_text(pfb, 114, 21, 39, 14, s_step_labels[s_cfg.step_idx],
                 UI_FONT_ID_TINY9, UI_COL_AMBER, ALIGN_CENTER);

    char cnt_buf[12];
    (void)snprintf(cnt_buf, sizeof(cnt_buf), "%02u/15", (unsigned)PRes_GetOnCount());
    ui_draw_card(pfb, 114, 38, 39, 14, 3U, 1U, UI_COL_BORDER_EM, UI_COL_EMERALD_DK);
    ui_draw_text(pfb, 114, 38, 39, 14, cnt_buf,
                 UI_FONT_ID_TINY9, UI_COL_EMERALD_HI, ALIGN_CENTER);

    /* 3. 底部 15 路继电器实时遥测卡片 (x=3, y=58, w=154, h=20) */
    ui_draw_card(pfb, 3, 58, 154, 20, 4U, 1U, UI_COL_BORDER, UI_COL_CARD);

    uint16_t word = PRes_GetControlWord();
    ui_draw_text(pfb, 7, 59, 64, 9, "RLY 1-15", UI_FONT_ID_TINY9, UI_COL_MUTED,
                 (sc_align_t)(ALIGN_LEFT | ALIGN_VER));

    char hex_buf[12];
    (void)snprintf(hex_buf, sizeof(hex_buf), "0x%04X", (unsigned)word);
    ui_draw_text(pfb, 104, 59, 49, 9, hex_buf, UI_FONT_ID_TINY9, UI_COL_CYAN,
                 (sc_align_t)(ALIGN_RIGHT | ALIGN_VER));

    /* 15 路圆角微型指示灯 (x=6..153, y=70, w=8, h=5) */
    for (uint8_t i = 0U; i < PRES_RELAY_COUNT; ++i) {
        int16_t rx = (int16_t)(6 + ((int16_t)i * 10));
        bool on = ((word & (uint16_t)(1U << i)) != 0U);
        if (on) {
            ui_draw_card(pfb, rx, 70, 8, 5, 1U, 0U, UI_COL_EMERALD, UI_COL_EMERALD);
        } else {
            ui_draw_card(pfb, rx, 70, 8, 5, 1U, 1U, UI_COL_PILL_OFF_BD, UI_COL_TRACK);
        }
    }
}

/* ==========================================================================
 * 右侧圆角滚动条
 * ========================================================================== */
static void ui_draw_scrollbar(sc_pfb_t *pfb, uint8_t sel, uint8_t total)
{
    const int16_t  track_x = 154;
    const int16_t  track_y = 18;
    const uint16_t track_h = 58U;

    ui_draw_card(pfb, track_x, track_y, 3, track_h, 1U, 0U, UI_COL_TRACK, UI_COL_TRACK);
    if (total == 0U) {
        return;
    }
    uint16_t thumb_h = (uint16_t)((track_h * 3U) / total);
    if (thumb_h < 10U) {
        thumb_h = 10U;
    }
    if (thumb_h > track_h) {
        thumb_h = track_h;
    }
    int16_t thumb_y = track_y;
    if (total > 1U) {
        thumb_y = (int16_t)(track_y + (int16_t)(((uint32_t)(track_h - thumb_h) * sel) / (total - 1U)));
    }
    ui_draw_card(pfb, track_x, thumb_y, 3, thumb_h, 1U, 0U, UI_COL_EMERALD, UI_COL_EMERALD);
}

/* ==========================================================================
 * 页面 2：功能设置菜单 (圆角卡片列表 + SCGUI Toggle 开关)
 * ========================================================================== */
static void ui_get_menu_item_text(uint8_t idx, const char **name, const char **val)
{
    static const char *s_boot_names[3] = { "上次", "1k\xCE\xA9", "500k" };

    switch ((UI_MenuItem_t)idx) {
    case MENU_ITEM_PRESETS:
        *name = "快捷阻值";
        *val  = ">";
        break;
    case MENU_ITEM_SAVE_NOW:
        *name = "保存当前";
        *val  = "Flash";
        break;
    case MENU_ITEM_BOOT_MODE:
        *name = "开机默认";
        *val  = (s_cfg.boot_mode <= 2U) ? s_boot_names[s_cfg.boot_mode] : "上次";
        break;
    case MENU_ITEM_RELAY_MAP:
        *name = "继电器图";
        *val  = ">";
        break;
    case MENU_ITEM_INVERT:
        *name = "颜色反显";
        *val  = "";
        break;
    case MENU_ITEM_RESET:
        *name = "恢复出厂";
        *val  = ">";
        break;
    case MENU_ITEM_BACK:
    default:
        *name = "返回主页";
        *val  = "<";
        break;
    }
}

static void ui_draw_page_menu(sc_pfb_t *pfb)
{
    char idx_buf[8];
    (void)snprintf(idx_buf, sizeof(idx_buf), "%u/%u",
                   (unsigned)(s_menu_sel + 1U), (unsigned)MENU_ITEM_COUNT);
    ui_draw_header(pfb, "功能设置", idx_buf, UI_COL_MUTED, UI_COL_CARD, UI_COL_BORDER, false);

    for (uint8_t row = 0U; row < 3U; ++row) {
        uint8_t idx = (uint8_t)(s_menu_top + row);
        if (idx >= (uint8_t)MENU_ITEM_COUNT) {
            break;
        }
        const char *name = "";
        const char *val  = "";
        ui_get_menu_item_text(idx, &name, &val);

        int16_t y   = (int16_t)(17 + ((int16_t)row * 21));
        bool is_sel = (idx == s_menu_sel);

        color_t card_bg = is_sel ? UI_COL_CARD_SEL : UI_COL_CARD;
        color_t card_bd = is_sel ? UI_COL_EMERALD  : UI_COL_BORDER;
        color_t fg_col  = is_sel ? UI_COL_TEXT     : UI_COL_MUTED;

        ui_draw_card(pfb, 3, y, 148, 19, 4U, 1U, card_bd, card_bg);
        if (is_sel) {
            ui_draw_card(pfb, 5, (int16_t)(y + 4), 2, 11, 1U, 0U,
                         UI_COL_EMERALD_HI, UI_COL_EMERALD_HI);
        }

        ui_draw_text(pfb, 11, (int16_t)(y + 3), 86, 13, name, UI_FONT_ID_UI12, fg_col,
                     (sc_align_t)(ALIGN_LEFT | ALIGN_VER));

        if ((UI_MenuItem_t)idx == MENU_ITEM_INVERT) {
            /* 使用 SCGUI 原生抗锯齿拨动开关控件 */
            sc_switch_t sw = {
                .knob_color = UI_COL_TEXT,
                .track_off  = UI_COL_TRACK,
                .track_on   = UI_COL_EMERALD,
                .cb         = NULL,
                .radius     = 0U,
                .border     = 1U,
                .checked    = (s_cfg.invert_color != 0U) ? 1U : 0U
            };
            sc_lcd_draw_switch(pfb, 121, (int16_t)(y + 4), 24, 11, &sw, 1);
        } else if ((UI_MenuItem_t)idx == MENU_ITEM_BOOT_MODE) {
            ui_draw_card(pfb, 108, (int16_t)(y + 3), 38, 13, 3U, 1U,
                         is_sel ? UI_COL_EMERALD : UI_COL_BORDER,
                         is_sel ? UI_COL_EMERALD_DK : UI_COL_TRACK);
            ui_draw_text(pfb, 108, (int16_t)(y + 3), 38, 13, val, UI_FONT_ID_UI12,
                         is_sel ? UI_COL_EMERALD_HI : UI_COL_CYAN, ALIGN_CENTER);
        } else {
            color_t vf = is_sel ? UI_COL_EMERALD_HI : UI_COL_CYAN;
            ui_draw_text(pfb, 96, (int16_t)(y + 3), 50, 13, val, UI_FONT_ID_UI12, vf,
                         (sc_align_t)(ALIGN_RIGHT | ALIGN_VER));
        }
    }

    ui_draw_scrollbar(pfb, s_menu_sel, (uint8_t)MENU_ITEM_COUNT);
}

/* ==========================================================================
 * 页面 3：快捷阻值预设列表
 * ========================================================================== */
static void ui_draw_page_presets(sc_pfb_t *pfb)
{
    char idx_buf[8];
    (void)snprintf(idx_buf, sizeof(idx_buf), "%u/%u",
                   (unsigned)(s_preset_sel + 1U), (unsigned)UI_PRESET_COUNT);
    ui_draw_header(pfb, "快捷阻值", idx_buf, UI_COL_MUTED, UI_COL_CARD, UI_COL_BORDER, false);

    uint32_t cur_ohm = PRes_GetOhm();

    for (uint8_t row = 0U; row < 3U; ++row) {
        uint8_t idx = (uint8_t)(s_preset_top + row);
        if (idx >= (uint8_t)UI_PRESET_COUNT) {
            break;
        }
        int16_t y   = (int16_t)(17 + ((int16_t)row * 21));
        bool is_sel = (idx == s_preset_sel);
        bool is_cur = (s_presets[idx].ohm != 0U) && (s_presets[idx].ohm == cur_ohm);

        color_t card_bg = is_sel ? UI_COL_CARD_SEL : UI_COL_CARD;
        color_t card_bd = is_sel ? UI_COL_EMERALD  : UI_COL_BORDER;
        color_t fg_col  = is_sel ? UI_COL_TEXT     : UI_COL_MUTED;

        ui_draw_card(pfb, 3, y, 148, 19, 4U, 1U, card_bd, card_bg);
        if (is_sel) {
            ui_draw_card(pfb, 5, (int16_t)(y + 4), 2, 11, 1U, 0U,
                         UI_COL_AMBER, UI_COL_AMBER);
        }

        ui_draw_text(pfb, 11, (int16_t)(y + 3), 86, 13, s_presets[idx].label,
                     UI_FONT_ID_UI12, fg_col, (sc_align_t)(ALIGN_LEFT | ALIGN_VER));

        if (is_cur) {
            ui_draw_card(pfb, 112, (int16_t)(y + 3), 34, 13, 3U, 1U,
                         UI_COL_EMERALD, UI_COL_EMERALD_DK);
            ui_draw_text(pfb, 112, (int16_t)(y + 3), 34, 13, "当前",
                         UI_FONT_ID_UI12, UI_COL_EMERALD_HI, ALIGN_CENTER);
        } else if (s_presets[idx].ohm == 0U) {
            ui_draw_text(pfb, 120, (int16_t)(y + 3), 26, 13, "<",
                         UI_FONT_ID_UI12, UI_COL_CYAN, (sc_align_t)(ALIGN_RIGHT | ALIGN_VER));
        }
    }

    ui_draw_scrollbar(pfb, s_preset_sel, (uint8_t)UI_PRESET_COUNT);
}

/* ==========================================================================
 * 页面 4：15 路继电器实时矩阵 (旋转编码器实时调阻观察)
 * ========================================================================== */
static void ui_draw_page_relays(sc_pfb_t *pfb)
{
    ui_draw_header(pfb, "继电器图", "返回", UI_COL_MUTED, UI_COL_CARD, UI_COL_BORDER, false);

    uint16_t word = PRes_GetControlWord();
    char buf[20];

    /* 顶部两枚遥测胶囊：左=控制字 0xXXXX，右=档位 #0000 */
    ui_draw_card(pfb, 3, 17, 76, 13, 3U, 1U, UI_COL_BORDER, UI_COL_CARD);
    ui_draw_text(pfb, 6, 17, 30, 13, "HEX", UI_FONT_ID_TINY9, UI_COL_MUTED,
                 (sc_align_t)(ALIGN_LEFT | ALIGN_VER));
    (void)snprintf(buf, sizeof(buf), "0x%04X", (unsigned)word);
    ui_draw_text(pfb, 30, 17, 46, 13, buf, UI_FONT_ID_TINY9, UI_COL_CYAN,
                 (sc_align_t)(ALIGN_RIGHT | ALIGN_VER));

    ui_draw_card(pfb, 82, 17, 75, 13, 3U, 1U, UI_COL_BORDER, UI_COL_CARD);
    ui_draw_text(pfb, 86, 17, 28, 13, "CODE", UI_FONT_ID_TINY9, UI_COL_MUTED,
                 (sc_align_t)(ALIGN_LEFT | ALIGN_VER));
    (void)snprintf(buf, sizeof(buf), "%04u", (unsigned)PRes_GetCode());
    ui_draw_text(pfb, 114, 17, 39, 13, buf, UI_FONT_ID_TINY9, UI_COL_AMBER,
                 (sc_align_t)(ALIGN_RIGHT | ALIGN_VER));

    /* 15 路圆角矩阵：上行 RLY1..8 (y=33..46)，下行 RLY9..15 (y=49..62) */
    for (uint8_t i = 0U; i < PRES_RELAY_COUNT; ++i) {
        uint8_t row = (i < 8U) ? 0U : 1U;
        uint8_t col = (i < 8U) ? i  : (uint8_t)(i - 8U);
        int16_t cx  = (int16_t)(4 + ((int16_t)col * 19));
        int16_t cy  = (int16_t)(33 + ((int16_t)row * 16));
        bool on     = ((word & (uint16_t)(1U << i)) != 0U);

        color_t bg = on ? UI_COL_EMERALD_DK : UI_COL_CARD;
        color_t bd = on ? UI_COL_EMERALD    : UI_COL_BORDER;
        color_t fg = on ? UI_COL_EMERALD_HI : UI_COL_MUTED;

        ui_draw_card(pfb, cx, cy, 17, 14, 3U, 1U, bd, bg);
        (void)snprintf(buf, sizeof(buf), "%u", (unsigned)(i + 1U));
        ui_draw_text(pfb, cx, cy, 17, 14, buf, UI_FONT_ID_TINY9, fg, ALIGN_CENTER);
    }

    /* 底部图例与实时阻值 (y=65..77) */
    ui_draw_card(pfb, 4, 68, 7, 7, 2U, 1U, UI_COL_EMERALD, UI_COL_EMERALD_DK);
    ui_draw_text(pfb, 13, 66, 28, 12, "旁路", UI_FONT_ID_UI12, UI_COL_MUTED,
                 (sc_align_t)(ALIGN_LEFT | ALIGN_VER));

    ui_draw_card(pfb, 43, 68, 7, 7, 2U, 1U, UI_COL_BORDER, UI_COL_CARD);
    ui_draw_text(pfb, 52, 66, 28, 12, "串入", UI_FONT_ID_UI12, UI_COL_MUTED,
                 (sc_align_t)(ALIGN_LEFT | ALIGN_VER));

    uint32_t ohm = PRes_GetOhm();
    if (ohm < 1000U) {
        (void)snprintf(buf, sizeof(buf), "%u\xCE\xA9", (unsigned)ohm);
    } else {
        (void)snprintf(buf, sizeof(buf), "%u.%uk\xCE\xA9",
                       (unsigned)(ohm / 1000U), (unsigned)((ohm % 1000U) / 100U));
    }
    ui_draw_text(pfb, 84, 66, 72, 12, buf, UI_FONT_ID_UI12, UI_COL_EMERALD_HI,
                 (sc_align_t)(ALIGN_RIGHT | ALIGN_VER));
}

/* ==========================================================================
 * 页面 2：4 图标宫格启动台 (斜切卡片 + 底部 [OK] / 标题 / <> / 15 路迷你矩阵)
 * ========================================================================== */
static void ui_draw_page_hub(sc_pfb_t *pfb)
{
    static const uint8_t *s_hub_icons[UI_HUB_COUNT] = {
        sc_icon_resistor,
        sc_icon_sliders,
        sc_icon_gear,
        sc_icon_relay
    };
    static const char *s_hub_names[UI_HUB_COUNT] = {
        "阻值控制",
        "快捷阻值",
        "功能设置",
        "继电器图"
    };
    static const color_t s_hub_accent[UI_HUB_COUNT] = {
        UI_COL_TILE0_HI,
        UI_COL_TILE1_HI,
        UI_COL_TILE2_HI,
        UI_COL_TILE3_HI
    };

    /* 1. 上半区：4 枚斜切渐变大图标卡片 (w=37, h=44, 间距 2px, x=3/42/81/120) */
    for (uint8_t i = 0U; i < UI_HUB_COUNT; ++i) {
        int16_t tx  = (int16_t)(3 + ((int16_t)i * 39));
        int16_t ty  = 4;
        bool is_sel = (i == s_hub_sel);

        color_t bd_col = is_sel ? UI_COL_TEXT : UI_COL_BORDER;
        uint8_t opa    = is_sel ? 255U : 175U;

        rect_t tile = { tx, ty, 37U, 44U };
        (void)sc_draw_Rounded_texture(pfb, tile, 2, 1, bd_col, s_hub_accent[i],
                                      opa, &s_hub_grad[i], 0U, NULL);

        /* 左上角 6px 工业斜切倒角 */
        for (int16_t r = 0; r < 6; ++r) {
            sc_draw_fill_rect(pfb, tx, (int16_t)(ty + r), (int)(6 - r), 1, UI_COL_BG);
            sc_draw_point(pfb, tx + (6 - r), ty + r, bd_col);
        }

        /* 选中卡片左上角亮翡翠 L 形焦点角标 */
        if (is_sel) {
            sc_draw_fill_rect(pfb, (int16_t)(tx - 1), (int16_t)(ty - 1), 8, 2, UI_COL_EMERALD_HI);
            sc_draw_fill_rect(pfb, (int16_t)(tx - 1), (int16_t)(ty - 1), 2, 8, UI_COL_EMERALD_HI);
        }

        /* 28x28 4bpp 抗锯齿矢量图标 (带 1px 暗影增强层次感) */
        sc_draw_icon(pfb, tx + 5, ty + 9, (int)SC_ICON_SIZE, (int)SC_ICON_SIZE,
                     s_hub_icons[i], 4U, UI_COL_BG, NULL, NULL, is_sel ? 120U : 80U);
        sc_draw_icon(pfb, tx + 4, ty + 8, (int)SC_ICON_SIZE, (int)SC_ICON_SIZE,
                     s_hub_icons[i], 4U, is_sel ? UI_COL_TEXT : UI_COL_MUTED,
                     NULL, NULL, is_sel ? 255U : 220U);
    }

    /* 2. 中部分隔线 */
    sc_draw_fill_rect(pfb, 3, 51, 154, 1, UI_COL_BORDER);

    /* 3. 底部 Dock 栏 (y=55..74): [OK] | 当前项名称 | < | > | 5x3 实时继电器矩阵 */
    ui_draw_card(pfb, 3, 55, 26, 20, 3U, 1U, UI_COL_EMERALD, UI_COL_EMERALD_DK);
    ui_draw_text(pfb, 3, 55, 26, 20, "OK", UI_FONT_ID_UI12, UI_COL_EMERALD_HI, ALIGN_CENTER);

    ui_draw_card(pfb, 32, 55, 58, 20, 3U, 1U, s_hub_accent[s_hub_sel], UI_COL_CARD);
    ui_draw_text(pfb, 32, 55, 58, 20, s_hub_names[s_hub_sel], UI_FONT_ID_UI12, UI_COL_TEXT, ALIGN_CENTER);

    ui_draw_card(pfb, 93, 55, 13, 20, 3U, 1U, UI_COL_BORDER, UI_COL_CARD);
    ui_draw_text(pfb, 93, 55, 13, 20, "<", UI_FONT_ID_UI12, UI_COL_MUTED, ALIGN_CENTER);

    ui_draw_card(pfb, 108, 55, 13, 20, 3U, 1U, UI_COL_BORDER, UI_COL_CARD);
    ui_draw_text(pfb, 108, 55, 13, 20, ">", UI_FONT_ID_UI12, UI_COL_MUTED, ALIGN_CENTER);

    /* 右下角 5x3 迷你棋盘格 = 15 路继电器实时吸合指示 (500kΩ 全释放呈深灰棋盘，吸合即亮翡翠绿) */
    ui_draw_card(pfb, 124, 55, 33, 20, 3U, 1U, UI_COL_BORDER, UI_COL_CARD);
    uint16_t word = PRes_GetControlWord();
    for (uint8_t i = 0U; i < PRES_RELAY_COUNT; ++i) {
        uint8_t row = (uint8_t)(i / 5U);
        uint8_t col = (uint8_t)(i % 5U);
        int16_t cx  = (int16_t)(128 + ((int16_t)col * 5));
        int16_t cy  = (int16_t)(58 + ((int16_t)row * 5));
        bool on     = ((word & (uint16_t)(1U << i)) != 0U);
        color_t c;
        if (on) {
            c = (((row + col) & 1U) == 0U) ? UI_COL_EMERALD_HI : UI_COL_CYAN;
        } else {
            c = (((row + col) & 1U) == 0U) ? UI_COL_CHK_A : UI_COL_CHK_B;
        }
        sc_draw_fill_rect(pfb, cx, cy, 4, 4, c);
    }
}

/* ==========================================================================
 * SCGUI 统一帧绘制回调 (由 sc_gui_loop 按脏区切片自动调用)
 * ========================================================================== */
static void ui_scgui_bare_draw(sc_pfb_t *pfb)
{
    switch (s_page) {
    case UI_PAGE_MAIN:
        ui_draw_page_main(pfb);
        break;
    case UI_PAGE_HUB:
        ui_draw_page_hub(pfb);
        break;
    case UI_PAGE_MENU:
        ui_draw_page_menu(pfb);
        break;
    case UI_PAGE_PRESETS:
        ui_draw_page_presets(pfb);
        break;
    case UI_PAGE_RELAYS:
        ui_draw_page_relays(pfb);
        break;
    default:
        ui_draw_page_main(pfb);
        break;
    }
}

/* ==========================================================================
 * 页面切换与交互逻辑
 * ========================================================================== */
static void ui_enter_page(UI_Page_t page)
{
    s_page = page;
    sc_invalidate_all();
}

static void ui_scroll_list(int32_t delta, uint8_t count, uint8_t *sel, uint8_t *top)
{
    int32_t next = (int32_t)(*sel) + delta;
    if (next < 0) {
        next = 0;
    } else if (next >= (int32_t)count) {
        next = (int32_t)(count - 1U);
    }
    if ((uint8_t)next != *sel) {
        *sel = (uint8_t)next;
        if (*sel < *top) {
            *top = *sel;
        } else if (*sel >= (uint8_t)(*top + 3U)) {
            *top = (uint8_t)(*sel - 2U);
        }
        sc_invalidate_all();
    }
}

static void ui_handle_menu_select(void)
{
    switch ((UI_MenuItem_t)s_menu_sel) {
    case MENU_ITEM_PRESETS:
        s_preset_sel = 0U;
        s_preset_top = 0U;
        ui_enter_page(UI_PAGE_PRESETS);
        break;

    case MENU_ITEM_SAVE_NOW:
        s_cfg.saved_ohm = PRes_GetOhm();
        if (AppStorage_Save(&s_cfg)) {
            HAL_GPIO_TogglePin(LED_GPIO_Port, LED_Pin);
            ui_show_toast("保存成功", UI_COL_EMERALD_HI, UI_COL_EMERALD_DK);
        } else {
            ui_show_toast("保存失败", UI_COL_RED, UI_COL_RED_DK);
        }
        break;

    case MENU_ITEM_BOOT_MODE:
        s_cfg.boot_mode = (uint8_t)((s_cfg.boot_mode + 1U) % 3U);
        (void)AppStorage_Save(&s_cfg);
        ui_invalidate_body();
        break;

    case MENU_ITEM_RELAY_MAP:
        ui_enter_page(UI_PAGE_RELAYS);
        break;

    case MENU_ITEM_INVERT:
        s_cfg.invert_color = (s_cfg.invert_color == 0U) ? 1U : 0U;
        ui_apply_display_invert();
        (void)AppStorage_Save(&s_cfg);
        ui_invalidate_body();
        break;

    case MENU_ITEM_RESET:
        AppStorage_GetDefault(&s_cfg);
        ui_apply_display_invert();
        (void)PRes_SetOhm(s_cfg.saved_ohm);
        UsbProto_NotifyResChanged(USB_PROTO_SRC_PANEL);
        if (AppStorage_Save(&s_cfg)) {
            ui_show_toast("已恢复", UI_COL_EMERALD_HI, UI_COL_EMERALD_DK);
        } else {
            ui_show_toast("保存失败", UI_COL_RED, UI_COL_RED_DK);
        }
        ui_invalidate_body();
        break;

    case MENU_ITEM_BACK:
    default:
        ui_enter_page(UI_PAGE_MAIN);
        break;
    }
}

/* ==========================================================================
 * 对外公共接口 (与既有协议/Shell/主循环 100% 兼容)
 * ========================================================================== */
void UI_Init(void)
{
    bool loaded = AppStorage_Load(&s_cfg);

    uint32_t boot_ohm = s_cfg.saved_ohm;
    if (s_cfg.boot_mode == (uint8_t)APP_BOOT_1K_OHM) {
        boot_ohm = 1000U;
    } else if (s_cfg.boot_mode == (uint8_t)APP_BOOT_500K_OHM) {
        boot_ohm = PRES_MAX_OHM;
    }

    PRes_Init(boot_ohm);
    EC11_Init();
    ST7735_Init();
    ui_apply_display_invert();

    /* 初始化 SCGUI 引擎并注册 3 套 4bpp 抗锯齿字体 */
    sc_gui_init(ui_scgui_flush, &sc_font_ui12, UI_COL_BG);
    (void)sc_gui_add_font(UI_FONT_ID_UI12,  &sc_font_ui12,  SC_FONT_INTERNAL);
    (void)sc_gui_add_font(UI_FONT_ID_TINY9, &sc_font_tiny9, SC_FONT_INTERNAL);
    (void)sc_gui_add_font(UI_FONT_ID_NUM24, &sc_font_num24, SC_FONT_INTERNAL);
    g_gui->bare_draw = ui_scgui_bare_draw;

    /* 预初始化量程条与 4-Tile 图标卡片的渐变纹理 */
    sc_texture_init_custom(&s_bar_grad, SC_GRAD_HOR, 95U, 4U,
                           UI_COL_EMERALD, UI_COL_EMERALD_HI, NULL);
    sc_texture_init_custom(&s_hub_grad[0], SC_GRAD_DIAG_DOWN, 37U, 44U,
                           UI_COL_TILE0_HI, UI_COL_TILE0_LO, NULL);
    sc_texture_init_custom(&s_hub_grad[1], SC_GRAD_DIAG_DOWN, 37U, 44U,
                           UI_COL_TILE1_HI, UI_COL_TILE1_LO, NULL);
    sc_texture_init_custom(&s_hub_grad[2], SC_GRAD_DIAG_DOWN, 37U, 44U,
                           UI_COL_TILE2_HI, UI_COL_TILE2_LO, NULL);
    sc_texture_init_custom(&s_hub_grad[3], SC_GRAD_DIAG_DOWN, 37U, 44U,
                           UI_COL_TILE3_HI, UI_COL_TILE3_LO, NULL);

    s_page        = UI_PAGE_MAIN;
    s_hub_sel     = 0U;
    s_menu_sel    = 0U;
    s_menu_top    = 0U;
    s_last_usb_st = ui_get_usb_state();

    if (loaded) {
        ui_show_toast("已载入", UI_COL_CYAN, UI_COL_CARD);
    }

    sc_invalidate_all();
    sc_gui_loop();
}

void UI_NotifyResistanceChanged(void)
{
    ui_invalidate_body();
}

void UI_GetConfig(AppConfig_t *config)
{
    if (config != NULL) {
        *config = s_cfg;
    }
}

bool UI_ApplyConfig(const AppConfig_t *config)
{
    if ((config == NULL) ||
        (config->step_idx > 3U) ||
        (config->boot_mode > (uint8_t)APP_BOOT_500K_OHM) ||
        (config->invert_color > 1U) ||
        (config->saved_ohm < PRES_MIN_OHM) ||
        (config->saved_ohm > PRES_MAX_OHM) ||
        ((config->saved_ohm % PRES_STEP_OHM) != 0U)) {
        return false;
    }

    s_cfg = *config;
    ui_apply_display_invert();
    sc_invalidate_all();
    return true;
}

void UI_SetPanelLock(bool locked)
{
    if (s_panel_locked != locked) {
        s_panel_locked = locked;
        if (locked && (s_page != UI_PAGE_MAIN)) {
            ui_enter_page(UI_PAGE_MAIN);
        } else {
            ui_invalidate_header();
        }
    }
}

bool UI_IsPanelLocked(void)
{
    return s_panel_locked;
}

void UI_Process(void)
{
    /* 1. Toast 超时自动清除 */
    if ((s_toast_text != NULL) && ((int32_t)(HAL_GetTick() - s_toast_until) >= 0)) {
        s_toast_text = NULL;
        ui_invalidate_header();
    }

    /* 2. USB 连接状态实时同步到主页顶栏徽章 */
    uint8_t usb_st = ui_get_usb_state();
    if (usb_st != s_last_usb_st) {
        s_last_usb_st = usb_st;
        if (s_page == UI_PAGE_MAIN) {
            ui_invalidate_header();
        }
    }

    /* 3. 读取 EC11 旋钮与按键事件 */
    int32_t delta      = EC11_GetDelta();
    EC11_KeyEvent_t ev = EC11_GetKeyEvent();
    if (s_panel_locked) {
        delta = 0;
        ev    = EC11_KEY_NONE;
    }

    switch (s_page) {
    case UI_PAGE_MAIN:
        if (delta != 0) {
            uint32_t prev_ohm = PRes_GetOhm();
            int32_t step_delta = delta * (int32_t)s_step_values[s_cfg.step_idx];
            uint32_t new_ohm = PRes_StepOhm(step_delta);
            ui_invalidate_body();
            if (new_ohm != prev_ohm) {
                UsbProto_NotifyResChanged(USB_PROTO_SRC_PANEL);
            }
        }
        if (ev == EC11_KEY_SHORT_PRESS) {
            /* 短按循环切换步进位：100Ω -> 1kΩ -> 10kΩ -> 100kΩ */
            s_cfg.step_idx = (uint8_t)((s_cfg.step_idx + 1U) & 0x03U);
            ui_invalidate_body();
        } else if (ev == EC11_KEY_LONG_PRESS) {
            ui_enter_page(UI_PAGE_HUB);
        }
        break;

    case UI_PAGE_HUB:
        if (delta != 0) {
            int32_t next = ((int32_t)s_hub_sel + delta) % (int32_t)UI_HUB_COUNT;
            if (next < 0) {
                next += (int32_t)UI_HUB_COUNT;
            }
            if ((uint8_t)next != s_hub_sel) {
                s_hub_sel = (uint8_t)next;
                sc_invalidate_all();
            }
        }
        if (ev == EC11_KEY_SHORT_PRESS) {
            switch (s_hub_sel) {
            case 0U:
                ui_enter_page(UI_PAGE_MAIN);
                break;
            case 1U:
                s_preset_sel = 0U;
                s_preset_top = 0U;
                ui_enter_page(UI_PAGE_PRESETS);
                break;
            case 2U:
                ui_enter_page(UI_PAGE_MENU);
                break;
            case 3U:
            default:
                ui_enter_page(UI_PAGE_RELAYS);
                break;
            }
        } else if (ev == EC11_KEY_LONG_PRESS) {
            ui_enter_page(UI_PAGE_MAIN);
        }
        break;

    case UI_PAGE_MENU:
        if (delta != 0) {
            ui_scroll_list(delta, (uint8_t)MENU_ITEM_COUNT, &s_menu_sel, &s_menu_top);
        }
        if (ev == EC11_KEY_SHORT_PRESS) {
            ui_handle_menu_select();
        } else if (ev == EC11_KEY_LONG_PRESS) {
            ui_enter_page(UI_PAGE_HUB);
        }
        break;

    case UI_PAGE_PRESETS:
        if (delta != 0) {
            ui_scroll_list(delta, (uint8_t)UI_PRESET_COUNT, &s_preset_sel, &s_preset_top);
        }
        if (ev == EC11_KEY_SHORT_PRESS) {
            uint32_t target = s_presets[s_preset_sel].ohm;
            if (target != 0U) {
                (void)PRes_SetOhm(target);
                UsbProto_NotifyResChanged(USB_PROTO_SRC_PANEL);
                ui_show_toast("已应用", UI_COL_EMERALD_HI, UI_COL_EMERALD_DK);
                ui_enter_page(UI_PAGE_MAIN);
            } else {
                ui_enter_page(UI_PAGE_HUB);
            }
        } else if (ev == EC11_KEY_LONG_PRESS) {
            ui_enter_page(UI_PAGE_HUB);
        }
        break;

    case UI_PAGE_RELAYS:
        if (delta != 0) {
            uint32_t prev_ohm = PRes_GetOhm();
            int32_t step_delta = delta * (int32_t)s_step_values[s_cfg.step_idx];
            uint32_t new_ohm = PRes_StepOhm(step_delta);
            ui_invalidate_body();
            if (new_ohm != prev_ohm) {
                UsbProto_NotifyResChanged(USB_PROTO_SRC_PANEL);
            }
        }
        if ((ev == EC11_KEY_SHORT_PRESS) || (ev == EC11_KEY_LONG_PRESS)) {
            ui_enter_page(UI_PAGE_HUB);
        }
        break;

    default:
        ui_enter_page(UI_PAGE_MAIN);
        break;
    }

    /* 4. SCGUI 脏区切片渲染与双缓冲 DMA 刷新 */
    sc_gui_loop();
}
