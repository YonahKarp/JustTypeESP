/**
 * LVGL Configuration for JustType
 * For LVGL v9.x
 */

#ifndef LV_CONF_H
#define LV_CONF_H

#include <stdint.h>
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

/*====================
   DISPLAY SETTINGS
 *====================*/
#if CONFIG_LEAF_DISPLAY_ER_TFT050_9
#define LV_HOR_RES_MAX 854
#else
#define LV_HOR_RES_MAX 800
#endif
#define LV_VER_RES_MAX 480
#define LV_COLOR_DEPTH 16

/*====================
   MEMORY SETTINGS
  *====================*/
#define LV_USE_STDLIB_MALLOC LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB

/*====================
   HAL SETTINGS
  *====================*/
#define LV_DEF_REFR_PERIOD 16
#define LV_DPI_DEF 130

/*====================
   FONT USAGE
  *====================*/
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_16 1
#define LV_FONT_MONTSERRAT_18 1
#define LV_FONT_MONTSERRAT_20 1
#define LV_FONT_MONTSERRAT_22 0
#define LV_FONT_MONTSERRAT_24 1
#define LV_FONT_MONTSERRAT_26 0
#define LV_FONT_MONTSERRAT_28 1
#define LV_FONT_MONTSERRAT_30 0
#define LV_FONT_MONTSERRAT_32 0
#define LV_FONT_MONTSERRAT_36 0
#define LV_FONT_MONTSERRAT_40 0
#define LV_FONT_MONTSERRAT_48 0

#define LV_FONT_DEFAULT &lv_font_montserrat_24

/*====================
   WIDGET USAGE
  *====================*/
#define LV_USE_BUTTON 1
#define LV_USE_LABEL 1
#define LV_USE_TEXTAREA 1
#define LV_USE_LIST 1
#define LV_USE_MSGBOX 1
#define LV_USE_KEYBOARD 1
#define LV_LABEL_TEXT_SELECTION 1

/*====================
   LAYOUTS
  *====================*/
#define LV_USE_FLEX 1
#define LV_USE_GRID 0

/*====================
   THEMES
  *====================*/
#define LV_USE_THEME_DEFAULT 1

/*====================
   DRAW ENGINE
  *====================*/
#define LV_USE_DRAW_SW 1
#define LV_USE_DRAW_SW_ASM LV_DRAW_SW_ASM_NONE
#define LV_USE_DRAW_ARM2D 0
#define LV_USE_DRAW_ARM2D_SYNC 0
#define LV_USE_NATIVE_HELIUM_ASM 0

/*====================
   SDL DRIVER CONFIG
  *====================*/
#ifndef LV_USE_SDL
#define LV_USE_SDL 0
#endif

#if LV_USE_SDL
#ifndef LV_SDL_INCLUDE_PATH
#define LV_SDL_INCLUDE_PATH <SDL2/SDL.h>
#endif
#ifndef LV_SDL_BUF_COUNT
#define LV_SDL_BUF_COUNT 1
#endif
#endif

#ifndef LV_USE_LINUX_FBDEV
#define LV_USE_LINUX_FBDEV 0
#endif

#ifndef LV_USE_EVDEV
#define LV_USE_EVDEV 0
#endif

/*====================
   EXTRA LIBS
  *====================*/
#define LV_USE_QRCODE 1
#define LV_USE_FS_STDIO 1
#define LV_FS_STDIO_LETTER 'A'
#define LV_FS_STDIO_PATH ""
#define LV_USE_FONT_COMPRESSED 1

#endif
