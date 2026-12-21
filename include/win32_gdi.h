#pragma once
#include <stdint.h>
typedef struct { int32_t left,top,right,bottom; } LUMEN_GDI_RECT;
typedef struct { uint32_t used,screen; int32_t w,h; uint32_t *pixels; int32_t ox,oy; LUMEN_GDI_RECT clip; uint32_t text,bk,bkmode; int32_t curx,cury; int32_t pen,brush,font,bitmap; uint32_t magic; } LUMEN_GDI_DC;
#define LUMEN_GDI_DC_MAGIC 0x4C474443u
