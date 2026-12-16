#ifndef __SC_FONTS_H__
#define __SC_FONTS_H__

#include "sc_common.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Font slot IDs registered into SCGUI */
#define UI_FONT_ID_UI12   0U  /* 12px 4bpp AA: ASCII + UI Chinese + Omega */
#define UI_FONT_ID_TINY9  1U  /* 9px  4bpp AA: Compact labels / badges / relay indices */
#define UI_FONT_ID_NUM24  2U  /* 24px 4bpp AA: Bold tabular resistance readout */

LV_FONT_DECLARE(sc_font_ui12);
LV_FONT_DECLARE(sc_font_tiny9);
LV_FONT_DECLARE(sc_font_num24);

#ifdef __cplusplus
}
#endif

#endif /* __SC_FONTS_H__ */