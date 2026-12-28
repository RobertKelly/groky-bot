#pragma once

#include <stdint.h>

#if defined(__has_include)
#if __has_include("bsp/display.h")
#include "bsp/display.h"
#endif
#endif

#ifndef GROKY_PANEL_PX
#ifdef BSP_LCD_H_RES
#define GROKY_PANEL_PX BSP_LCD_H_RES
#else
#define GROKY_PANEL_PX 720
#endif
#endif

#define GROKY_PANEL_DESIGN_PX 720
#define GROKY_PANEL_CENTER (GROKY_PANEL_PX / 2)
#define GROKY_PX(n) (((n) * GROKY_PANEL_PX + (GROKY_PANEL_DESIGN_PX / 2)) / GROKY_PANEL_DESIGN_PX)
#define GROKY_FACE_PANEL_SCALE ((float)GROKY_PANEL_PX / (float)GROKY_PANEL_DESIGN_PX)
