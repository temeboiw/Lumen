/* Lumen native x64 GDI32 compatibility shim.
 * The kernel currently has no Win32 window manager or GDI drawing backend.
 * Export common entry points so PE imports can be diagnosed cleanly; every
 * drawing/DC operation fails explicitly instead of fabricating handles.
 */
#include <stdint.h>
#define EXPORT __declspec(dllexport)
static void gdi_set_last_error(uint32_t e) {
    uint64_t teb = 0;
    __asm__ volatile("movq %%gs:0x30,%0" : "=r"(teb));
    if (teb) *(volatile uint32_t *)(uintptr_t)(teb + 0x68u) = e;
}
#define GDI_FAIL(name) EXPORT intptr_t name(void) { gdi_set_last_error(50u); return 0; }
#define GDI_FAIL_INVALID(name) EXPORT intptr_t name(void) { gdi_set_last_error(50u); return (intptr_t)-1; }
GDI_FAIL(GetDC)
GDI_FAIL(ReleaseDC)
GDI_FAIL(CreateCompatibleDC)
GDI_FAIL(DeleteDC)
GDI_FAIL(CreateCompatibleBitmap)
GDI_FAIL(CreateDIBSection)
GDI_FAIL(SelectObject)
GDI_FAIL(DeleteObject)
GDI_FAIL(BitBlt)
GDI_FAIL(StretchBlt)
GDI_FAIL(PatBlt)
GDI_FAIL_INVALID(SetPixel)
GDI_FAIL_INVALID(GetPixel)
GDI_FAIL(SetBkMode)
GDI_FAIL_INVALID(SetTextColor)
GDI_FAIL_INVALID(SetBkColor)
GDI_FAIL(GetDeviceCaps)
GDI_FAIL(CreateFontIndirectW)
GDI_FAIL(GetTextExtentPoint32W)
GDI_FAIL(GetTextMetricsW)
GDI_FAIL(TextOutW)
GDI_FAIL(ExtTextOutW)
GDI_FAIL(Rectangle)
GDI_FAIL(Ellipse)
GDI_FAIL(MoveToEx)
GDI_FAIL(LineTo)
GDI_FAIL(FillRect)
GDI_FAIL(DrawTextW)
GDI_FAIL(GetStockObject)
GDI_FAIL(GetObjectW)
GDI_FAIL(CreateSolidBrush)
GDI_FAIL(CreatePen)
GDI_FAIL(SetBrushOrgEx)
GDI_FAIL(SaveDC)
GDI_FAIL(RestoreDC)
GDI_FAIL(GetClipBox)
GDI_FAIL(IntersectClipRect)
GDI_FAIL(SetMapMode)
GDI_FAIL(SetViewportOrgEx)
GDI_FAIL(SetWindowOrgEx)
GDI_FAIL(GetDIBits)
GDI_FAIL(SetDIBits)
