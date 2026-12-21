/* Lumen GDI32: framebuffer and software-memory GDI implementation. */
/* Required marker for MSVC-compatible floating-point object files. */
int _fltused = 0;
#include <stdint.h>
#include "../include/win32_gdi.h"
#include <stddef.h>
#if defined(__i386__)
#define API __declspec(dllexport) __attribute__((stdcall))
#else
#define API __declspec(dllexport)
#endif
typedef uint8_t BYTE; typedef uint16_t WORD; typedef uint32_t DWORD; typedef uint32_t UINT; typedef int32_t LONG; typedef int BOOL; typedef uintptr_t UPTR; typedef void *HANDLE; typedef void *HDC; typedef void *HGDIOBJ; typedef void *HBITMAP; typedef void *HBRUSH; typedef void *HPEN; typedef void *HFONT;
#define TRUE 1
#define FALSE 0
#define NULL ((void*)0)
#define BI_RGB 0
#define DIB_RGB_COLORS 0
#define SRCCOPY 0x00CC0020u
#define SRCAND 0x008800C6u
#define SRCPAINT 0x00EE0086u
#define SRCINVERT 0x00660046u
#define BLACKNESS 0x00000042u
#define WHITENESS 0x00FF0062u
#define PATCOPY 0x00F00021u
#define TRANSPARENT 1
#define OPAQUE 2
#define PS_SOLID 0
#define PS_DASH 1
#define PS_DOT 2
#define PS_NULL 5
#define NULL_BRUSH 5
#define NULL_PEN 8
#define BLACK_BRUSH 4
#define WHITE_BRUSH 0
#define LTGRAY_BRUSH 1
#define GRAY_BRUSH 2
#define DKGRAY_BRUSH 3
#define BLACK_PEN 7
#define WHITE_PEN 6
#define DEFAULT_GUI_FONT 17
#define SYSTEM_FONT 13
#define ANSI_FIXED_FONT 11
#define ANSI_VAR_FONT 12
#define HORZRES 8
#define VERTRES 10
#define BITSPIXEL 12
#define PLANES 14
#define LOGPIXELSX 88
#define LOGPIXELSY 90
#define CLR_INVALID 0xFFFFFFFFu
typedef LUMEN_GDI_RECT RECT;
typedef struct { LONG x,y; } POINT;
typedef struct { LONG bmType,bmWidth,bmHeight,bmWidthBytes; WORD bmPlanes,bmBitsPixel; void *bmBits; } BITMAP;
typedef struct { DWORD biSize; LONG biWidth,biHeight; WORD biPlanes,biBitCount; DWORD biCompression,biSizeImage; LONG biXPelsPerMeter,biYPelsPerMeter; DWORD biClrUsed,biClrImportant; } BITMAPINFOHEADER;
typedef struct { BYTE b,g,r,a; } RGBQUAD;
typedef struct { BITMAPINFOHEADER bmiHeader; RGBQUAD bmiColors[1]; } BITMAPINFO;
typedef struct { LONG lfHeight,lfWidth,lfEscapement,lfOrientation,lfWeight; BYTE lfItalic,lfUnderline,lfStrikeOut,lfCharSet,lfOutPrecision,lfClipPrecision,lfQuality,lfPitchAndFamily; uint16_t lfFaceName[32]; } LOGFONTW;
typedef struct { LONG x,y; DWORD rgb; } TRIVERTEX;
typedef struct { LONG cx,cy; } SIZE;
typedef struct { uint64_t addr; uint32_t width,height,pitch,format; } FBINFO;
static void *g_memset(void*d,int v,size_t n){BYTE*p=d;while(n--)*p++=(BYTE)v;return d;}
static void *g_memcpy(void*d,const void*s,size_t n){BYTE*a=d;const BYTE*b=s;while(n--)*a++=*b++;return d;}
static int g_abs(int x){return x<0?-x:x;}
static int g_min(int a,int b){return a<b?a:b;}
static int g_max(int a,int b){return a>b?a:b;}
static uint32_t g_rgb(uint32_t c){return c&0x00FFFFFFu;}
static uint64_t g_syscall(uint64_t n,uint64_t a,uint64_t b,uint64_t c){
#if defined(__i386__)
 uint32_t r; __asm__ volatile("int $0x80":"=a"(r):"a"((uint32_t)n),"b"((uint32_t)a),"c"((uint32_t)b),"d"((uint32_t)c):"memory"); return (int32_t)r;
#else
 uint64_t r; __asm__ volatile("syscall":"=a"(r):"a"(n),"D"(a),"S"(b),"d"(c):"rcx","r11","memory"); return r;
#endif
}
#define SYS_MAPFB 12
#define OBJ_MAX 128
#define DC_MAX 32
#define BMP_MAX 16
#define BMP_BYTES (1024u*1024u)
typedef struct { uint32_t type,used; uint32_t color,style; int width,height; BYTE *bits; } GOBJ;
typedef LUMEN_GDI_DC GDC;
static GOBJ objs[OBJ_MAX]; static GDC dcs[DC_MAX]; static HGDIOBJ stock_objs[18]; static BYTE bmpdata[BMP_MAX][BMP_BYTES]; static uint32_t bmpused[BMP_MAX];
static uint32_t *screen; static uint32_t sw,sh,spitch,sformat;
static int init_screen(void){ if(screen)return 1; FBINFO f; g_memset(&f,0,sizeof f); if((int64_t)g_syscall(SYS_MAPFB,(uintptr_t)&f,0,0)!=0)return 0; screen=(uint32_t*)(uintptr_t)f.addr; sw=f.width;sh=f.height;spitch=f.pitch;sformat=f.format;return screen&&sw&&sh&&spitch>=sw*4; }
static GOBJ *obj(HGDIOBJ h){UPTR n=(UPTR)h,base=(UPTR)&objs[0];if(n<base||n>=base+sizeof(objs)||((n-base)%sizeof(GOBJ)))return 0;GOBJ*p=(GOBJ*)n;return p->used?p:0;}
static HGDIOBJ obj_new(uint32_t t,uint32_t c,uint32_t st,int w,int h,BYTE*bits){for(int i=0;i<OBJ_MAX;i++)if(!objs[i].used){GOBJ*p=&objs[i];g_memset(p,0,sizeof(*p));p->used=1;p->type=t;p->color=c;p->style=st;p->width=w;p->height=h;p->bits=bits;return p;}return 0;}
static HGDIOBJ stock_obj(int i){if(i<0||i>=18)return 0;if(stock_objs[i])return stock_objs[i];switch(i){case WHITE_BRUSH:case LTGRAY_BRUSH:case GRAY_BRUSH:case DKGRAY_BRUSH:case BLACK_BRUSH:stock_objs[i]=obj_new(2,i==WHITE_BRUSH?0xffffff:i==LTGRAY_BRUSH?0xc0c0c0:i==GRAY_BRUSH?0x808080:i==DKGRAY_BRUSH?0x404040:0,0,0,0,0);break;case BLACK_PEN:case WHITE_PEN:stock_objs[i]=obj_new(1,i==BLACK_PEN?0:0xffffff,PS_SOLID,1,0,0);break;case NULL_BRUSH:stock_objs[i]=obj_new(2,0,PS_NULL,0,0,0);break;case NULL_PEN:stock_objs[i]=obj_new(1,0,PS_NULL,0,0,0);break;default:stock_objs[i]=obj_new(3,0,400,8,12,0);break;}return stock_objs[i];}
static GDC *dc(HDC h){UPTR n=(UPTR)h,base=(UPTR)&dcs[0];if(n>=base&&n<base+sizeof(dcs)&&((n-base)%sizeof(GDC))==0){GDC*p=(GDC*)n;return p->used?p:0;}
#if defined(__i386__)
if(n>=0x62000000u&&n<0x62100000u){
#else
if(n>=0x180400000ULL&&n<0x180500000ULL){
#endif
GDC*p=(GDC*)n;if(p->used==1&&p->magic==LUMEN_GDI_DC_MAGIC){if(p->pen<0)p->pen=(int)((GOBJ*)stock_obj(BLACK_PEN)-objs);if(p->brush<0)p->brush=(int)((GOBJ*)stock_obj(WHITE_BRUSH)-objs);if(p->font<0)p->font=(int)((GOBJ*)stock_obj(DEFAULT_GUI_FONT)-objs);return p;}}return 0;}
static HDC dc_new(int screen_dc,int w,int h){for(int i=0;i<DC_MAX;i++)if(!dcs[i].used){GDC*p=&dcs[i];g_memset(p,0,sizeof(*p));p->used=1;p->magic=LUMEN_GDI_DC_MAGIC;p->screen=screen_dc;p->w=w;p->h=h;p->pixels=screen_dc?(init_screen()?screen:0):0;p->clip=(RECT){0,0,w,h};p->text=0;p->bk=0xFFFFFF;p->bkmode=OPAQUE;p->pen=(int)((GOBJ*)stock_obj(BLACK_PEN)-objs);p->brush=(int)((GOBJ*)stock_obj(WHITE_BRUSH)-objs);p->font=(int)((GOBJ*)stock_obj(DEFAULT_GUI_FONT)-objs);p->bitmap=-1;if(screen_dc&&!p->pixels){p->used=0;return 0;}return p;}return 0;}
static uint32_t *pixel(GDC*d,int x,int y){if(!d||!d->pixels||x<0||y<0||x>=d->w||y>=d->h||x<d->clip.left||y<d->clip.top||x>=d->clip.right||y>=d->clip.bottom)return 0;if(d->screen){int px=x+d->ox,py=y+d->oy;if(px<0||py<0||px>=(int)sw||py>=(int)sh)return 0;return (uint32_t*)((BYTE*)d->pixels+(uint64_t)py*spitch)+px;}return d->pixels+(uint64_t)y*d->w+x;}
static void put(GDC*d,int x,int y,uint32_t c){uint32_t*p=pixel(d,x,y);if(p){c&=0xffffff;if(d->screen){uint32_t r=c&255,g=(c>>8)&255,b=(c>>16)&255;*p=sformat==1?(r<<16)|(g<<8)|b:(b<<16)|(g<<8)|r;}else *p=c;}}
static uint32_t get(GDC*d,int x,int y){uint32_t*p=pixel(d,x,y);if(!p)return 0;uint32_t c=*p;if(d->screen){uint32_t r,g,b;if(sformat==1){r=(c>>16)&255;g=(c>>8)&255;b=c&255;}else{b=(c>>16)&255;g=(c>>8)&255;r=c&255;}return (b<<16)|(g<<8)|r;}return c;}
static int inside(GDC*d,int x,int y){return d&&d->pixels&&x>=0&&y>=0&&x<d->w&&y<d->h&&x>=d->clip.left&&y>=d->clip.top&&x<d->clip.right&&y<d->clip.bottom;}
static void fill(GDC*d,int l,int t,int r,int b,uint32_t c){if(!d)return;l=g_max(l,d->clip.left);t=g_max(t,d->clip.top);r=g_min(r,d->clip.right);b=g_min(b,d->clip.bottom);l=g_max(l,0);t=g_max(t,0);r=g_min(r,d->w);b=g_min(b,d->h);for(int y=t;y<b;y++)for(int x=l;x<r;x++)put(d,x,y,c);}
static uint32_t pen_color(GDC*d){if(d->pen>=0&&d->pen<OBJ_MAX&&objs[d->pen].used)return objs[d->pen].color;return 0;}
static uint32_t brush_color(GDC*d){if(d->brush>=0&&d->brush<OBJ_MAX&&objs[d->brush].used)return objs[d->brush].color;return 0xFFFFFF;}
static void line(GDC*d,int x0,int y0,int x1,int y1,uint32_t c){int dx=g_abs(x1-x0),sx=x0<x1?1:-1,dy=-g_abs(y1-y0),sy=y0<y1?1:-1,err=dx+dy;for(;;){put(d,x0,y0,c);if(x0==x1&&y0==y1)break;int e=2*err;if(e>=dy){err+=dy;x0+=sx;}if(e<=dx){err+=dx;y0+=sy;}}}
static const BYTE font5x7[36][5]={
{0x3e,0x51,0x49,0x45,0x3e},{0x00,0x42,0x7f,0x40,0x00},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4b,0x31},{0x18,0x14,0x12,0x7f,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3c,0x4a,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},{0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1e},
{0x7e,0x11,0x11,0x11,0x7e},{0x7f,0x49,0x49,0x49,0x36},{0x3e,0x41,0x41,0x41,0x22},{0x7f,0x41,0x41,0x22,0x1c},{0x7f,0x49,0x49,0x49,0x41},{0x7f,0x09,0x09,0x09,0x01},{0x3e,0x41,0x49,0x49,0x7a},{0x7f,0x08,0x08,0x08,0x7f},{0x00,0x41,0x7f,0x41,0x00},{0x20,0x40,0x41,0x3f,0x01},{0x7f,0x08,0x14,0x22,0x41},{0x7f,0x40,0x40,0x40,0x40},{0x7f,0x02,0x0c,0x02,0x7f},{0x7f,0x04,0x08,0x10,0x7f},{0x3e,0x41,0x41,0x41,0x3e},{0x7f,0x09,0x09,0x09,0x06},{0x3e,0x41,0x51,0x21,0x5e},{0x7f,0x09,0x19,0x29,0x46},{0x46,0x49,0x49,0x49,0x31},{0x01,0x01,0x7f,0x01,0x01},{0x3f,0x40,0x40,0x40,0x3f},{0x1f,0x20,0x40,0x20,0x1f},{0x7f,0x20,0x18,0x20,0x7f},{0x63,0x14,0x08,0x14,0x63},{0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43}};
static void glyph(GDC*d,int x,int y,uint16_t ch){if(ch==' '||ch<33)return;int ix=-1;if(ch>='a'&&ch<='z')ch-=32;if(ch>='0'&&ch<='9')ix=ch-'0';else if(ch>='A'&&ch<='Z')ix=10+ch-'A';if(ix<0){if(ch=='.')put(d,x,y+6,d->text);else if(ch=='-')fill(d,x+1,y+3,x+5,y+4,d->text);else if(ch==':'){put(d,x+2,y+2,d->text);put(d,x+2,y+5,d->text);}return;}for(int cx=0;cx<5;cx++)for(int cy=0;cy<7;cy++)if(font5x7[ix][cx]&(1<<cy))put(d,x+cx,y+cy,d->text);}
API HDC CreateDCA(const char*driver,const char*device,const char*port,const void*dm){(void)driver;(void)device;(void)port;(void)dm;return dc_new(1,init_screen()?sw:0,init_screen()?sh:0);}
API HDC CreateDCW(const uint16_t*a,const uint16_t*b,const uint16_t*c,const void*d){(void)a;(void)b;(void)c;(void)d;return CreateDCA(0,0,0,0);}
API HDC CreateICW(const uint16_t*a,const uint16_t*b,const uint16_t*c,const void*d){return CreateDCW(a,b,c,d);}
API HDC CreateCompatibleDC(HDC h){GDC*s=dc(h);return dc_new(0,s?s->w:(init_screen()?sw:640),s?s->h:(init_screen()?sh:480));}
API BOOL DeleteDC(HDC h){GDC*d=dc(h);if(!d)return 0;d->used=0;return 1;}
static GDC saved_dcs[DC_MAX][8]; static int save_depth[DC_MAX];
static int dc_local_index(GDC*d){UPTR n=(UPTR)d,b=(UPTR)&dcs[0];return n>=b&&n<b+sizeof(dcs)&&((n-b)%sizeof(GDC))==0?(int)((n-b)/sizeof(GDC)):-1;}
API int SaveDC(HDC h){GDC*d=dc(h);if(!d)return 0;int i=dc_local_index(d);if(i<0||save_depth[i]>=8)return 0;saved_dcs[i][save_depth[i]++]=*d;return save_depth[i];}
API BOOL RestoreDC(HDC h,int n){GDC*d=dc(h);if(!d)return 0;int i=dc_local_index(d);if(i<0)return 0;int k=n<0?save_depth[i]+n:n-1;if(k<0||k>=save_depth[i])return 0;*d=saved_dcs[i][k];save_depth[i]=k;return 1;}
API int GetDeviceCaps(HDC h,int i){GDC*d=dc(h);if(!d)return 0;switch(i){case HORZRES:return d->w;case VERTRES:return d->h;case BITSPIXEL:return 32;case PLANES:return 1;case LOGPIXELSX:case LOGPIXELSY:return 96;default:return 0;}}
API HGDIOBJ GetStockObject(int i){return stock_obj(i);}
API HGDIOBJ SelectObject(HDC h,HGDIOBJ o){GDC*d=dc(h);GOBJ*p=obj(o);if(!d||!p)return 0;int idx=(int)(((UPTR)p-(UPTR)objs)/sizeof(GOBJ));int *slot=p->type==1?&d->pen:p->type==2?&d->brush:p->type==3?&d->font:p->type==4?&d->bitmap:0;if(!slot)return 0;int old=*slot;*slot=idx;if(p->type==4){d->pixels=(uint32_t*)p->bits;d->w=p->width;d->h=p->height;d->clip=(RECT){0,0,d->w,d->h};d->screen=0;}return old>=0?(HGDIOBJ)&objs[old]:0;}
API BOOL DeleteObject(HGDIOBJ h){GOBJ*p=obj(h);if(!p)return 0;for(int i=0;i<18;i++)if(stock_objs[i]==h)return 0;for(int i=0;i<DC_MAX;i++)if(dcs[i].used&&(dcs[i].pen==p-objs||dcs[i].brush==p-objs||dcs[i].font==p-objs||dcs[i].bitmap==p-objs))return 0;if(p->type==4)for(int i=0;i<BMP_MAX;i++)if(p->bits==bmpdata[i])bmpused[i]=0;p->used=0;return 1;}
API HBRUSH CreateSolidBrush(DWORD c){return obj_new(2,g_rgb(c),0,0,0,0);}
API HBRUSH CreateBrushIndirect(const void*b){if(!b)return 0;const DWORD*p=b;if(p[0]!=0)return 0;return CreateSolidBrush(p[1]);}
API HPEN CreatePen(int style,int width,DWORD c){return obj_new(1,g_rgb(c),(uint32_t)style,width>0?width:1,0,0);}
API HPEN ExtCreatePen(DWORD style,DWORD width,const void*b,DWORD n,const DWORD*d){(void)n;(void)d;if(!b)return 0;const DWORD*p=b;if(p[0])return 0;return CreatePen(style&15,(int)width,p[1]);}
API HFONT CreateFontIndirectW(const void*f){if(!f)return 0;const int32_t*p=f;int h=g_abs(p[0]);return obj_new(3,0,(uint32_t)p[4],p[1]?p[1]:8,h?h:12,0);}
API HFONT CreateFontW(int h,int w,int e,int o,int weight,DWORD italic,DWORD underline,DWORD strike,DWORD charset,DWORD outp,DWORD clip,DWORD quality,DWORD pitch,const uint16_t*face){(void)e;(void)o;(void)italic;(void)underline;(void)strike;(void)charset;(void)outp;(void)clip;(void)quality;(void)pitch;(void)face;return obj_new(3,0,weight,w?w:8,g_abs(h)?g_abs(h):12,0);}
API int SetBkMode(HDC h,int m){GDC*d=dc(h);if(!d)return 0;int o=d->bkmode;d->bkmode=m;return o;}
API DWORD SetBkColor(HDC h,DWORD c){GDC*d=dc(h);if(!d)return CLR_INVALID;DWORD o=d->bk;d->bk=g_rgb(c);return o;}
API DWORD SetTextColor(HDC h,DWORD c){GDC*d=dc(h);if(!d)return CLR_INVALID;DWORD o=d->text;d->text=g_rgb(c);return o;}
API DWORD GetBkColor(HDC h){GDC*d=dc(h);return d?d->bk:CLR_INVALID;}
API DWORD GetTextColor(HDC h){GDC*d=dc(h);return d?d->text:CLR_INVALID;}
API BOOL MoveToEx(HDC h,int x,int y,POINT*old){GDC*d=dc(h);if(!d)return 0;if(old){old->x=d->curx;old->y=d->cury;}d->curx=x;d->cury=y;return 1;}
API BOOL LineTo(HDC h,int x,int y){GDC*d=dc(h);if(!d)return 0;line(d,d->curx,d->cury,x,y,pen_color(d));d->curx=x;d->cury=y;return 1;}
API BOOL Rectangle(HDC h,int l,int t,int r,int b){GDC*d=dc(h);if(!d)return 0;if(d->brush>=0&&objs[d->brush].style!=PS_NULL)fill(d,l+1,t+1,r-1,b-1,brush_color(d));if(d->pen>=0&&objs[d->pen].style!=PS_NULL){uint32_t c=pen_color(d);line(d,l,t,r-1,t,c);line(d,r-1,t,r-1,b-1,c);line(d,r-1,b-1,l,b-1,c);line(d,l,b-1,l,t,c);}return 1;}
API BOOL FillRect(HDC h,const RECT*r,HBRUSH b){GDC*d=dc(h);GOBJ*p=obj(b);if(!d||!r||!p)return 0;fill(d,r->left,r->top,r->right,r->bottom,p->color);return 1;}
API BOOL FrameRect(HDC h,const RECT*r,HBRUSH b){GDC*d=dc(h);GOBJ*p=obj(b);if(!d||!r||!p)return 0;fill(d,r->left,r->top,r->right,r->top+1,p->color);fill(d,r->left,r->bottom-1,r->right,r->bottom,p->color);fill(d,r->left,r->top,r->left+1,r->bottom,p->color);fill(d,r->right-1,r->top,r->right,r->bottom,p->color);return 1;}
API BOOL InvertRect(HDC h,const RECT*r){GDC*d=dc(h);if(!d||!r)return 0;for(int y=r->top;y<r->bottom;y++)for(int x=r->left;x<r->right;x++){uint32_t*p=pixel(d,x,y);if(p)*p^=0xffffff;}return 1;}
API BOOL Ellipse(HDC h,int l,int t,int r,int b){GDC*d=dc(h);if(!d)return 0;int rx=(r-l)/2,ry=(b-t)/2,cx=(l+r)/2,cy=(t+b)/2;if(rx<=0||ry<=0)return 1;for(int y=t;y<b;y++)for(int x=l;x<r;x++){int64_t dx=x-cx,dy=y-cy;int64_t q=dx*dx*ry*ry+dy*dy*rx*rx,lim=(int64_t)rx*rx*ry*ry;if(q<=lim&&d->brush>=0&&objs[d->brush].style!=PS_NULL)put(d,x,y,brush_color(d));if(q<=lim&&q>lim-(rx+ry)*g_max(rx,ry)&&d->pen>=0&&objs[d->pen].style!=PS_NULL)put(d,x,y,pen_color(d));}return 1;}
API BOOL Polyline(HDC h,const POINT*p,int n){GDC*d=dc(h);if(!d||!p||n<2)return 0;for(int i=1;i<n;i++)line(d,p[i-1].x,p[i-1].y,p[i].x,p[i].y,pen_color(d));return 1;}
API BOOL Polygon(HDC h,const POINT*p,int n){GDC*d=dc(h);if(!d||!p||n<3||n>4096)return 0;int ymin=p[0].y,ymax=p[0].y;for(int i=1;i<n;i++){ymin=g_min(ymin,p[i].y);ymax=g_max(ymax,p[i].y);}for(int y=ymin;y<=ymax;y++){int xs[256],cnt=0;for(int i=0,j=n-1;i<n;j=i++){if((p[i].y<=y&&p[j].y>y)||(p[j].y<=y&&p[i].y>y)){if(cnt<256)xs[cnt++]=p[i].x+(int)(((int64_t)(y-p[i].y)*(p[j].x-p[i].x))/(p[j].y-p[i].y));}}for(int i=0;i<cnt;i++)for(int j=i+1;j<cnt;j++)if(xs[j]<xs[i]){int z=xs[i];xs[i]=xs[j];xs[j]=z;}for(int i=0;i+1<cnt;i+=2)fill(d,xs[i],y,xs[i+1]+1,y+1,brush_color(d));}for(int i=0;i<n;i++)line(d,p[i].x,p[i].y,p[(i+1)%n].x,p[(i+1)%n].y,pen_color(d));return 1;}
API BOOL PatBlt(HDC h,int x,int y,int w,int z,DWORD rop){GDC*d=dc(h);if(!d)return 0;uint32_t c=brush_color(d);if(rop==BLACKNESS)c=0;else if(rop==WHITENESS)c=0xffffff;else if(rop!=PATCOPY)return 0;fill(d,x,y,x+w,y+z,c);return 1;}
API BOOL BitBlt(HDC hd,int x,int y,int w,int h,HDC hs,int sx,int sy,DWORD rop){GDC*d=dc(hd),*s=dc(hs);if(!d||!s||w<0||h<0||w>16384||h>16384)return 0;for(int yy=0;yy<h;yy++)for(int xx=0;xx<w;xx++){uint32_t a=get(d,x+xx,y+yy),b=get(s,sx+xx,sy+yy),v;if(rop==SRCCOPY)v=b;else if(rop==SRCAND)v=a&b;else if(rop==SRCPAINT)v=a|b;else if(rop==SRCINVERT)v=a^b;else if(rop==BLACKNESS)v=0;else if(rop==WHITENESS)v=0xffffff;else if(rop==PATCOPY)v=brush_color(d);else return 0;put(d,x+xx,y+yy,v);}return 1;}
API BOOL StretchBlt(HDC hd,int x,int y,int w,int h,HDC hs,int sx,int sy,int swidth,int sheight,DWORD rop){GDC*d=dc(hd),*s=dc(hs);if(!d||!s||!w||!h||!swidth||!sheight)return 0;for(int yy=0;yy<g_abs(h);yy++)for(int xx=0;xx<g_abs(w);xx++){int tx=x+(w>0?xx:-xx),ty=y+(h>0?yy:-yy),ux=sx+(int)((int64_t)xx*swidth/g_abs(w)),uy=sy+(int)((int64_t)yy*sheight/g_abs(h));uint32_t v=get(s,ux,uy);if(rop==SRCCOPY)put(d,tx,ty,v);else if(rop==SRCAND)put(d,tx,ty,get(d,tx,ty)&v);else if(rop==SRCINVERT)put(d,tx,ty,get(d,tx,ty)^v);else return 0;}return 1;}
API int SetStretchBltMode(HDC h,int m){(void)m;return dc(h)?1:0;}
API BOOL SetBrushOrgEx(HDC h,int x,int y,POINT*p){GDC*d=dc(h);if(!d)return 0;if(p){p->x=0;p->y=0;}d->ox=x;d->oy=y;return 1;}
API int SetROP2(HDC h,int m){(void)m;return dc(h)?13:0;}
API BOOL TextOutW(HDC h,int x,int y,const uint16_t*s,int n){GDC*d=dc(h);if(!d||!d->pixels||!s||n<0)return 0;int cw=8,ch=12;if(d->font>=0){cw=objs[d->font].width?objs[d->font].width:8;ch=objs[d->font].height?objs[d->font].height:12;}for(int i=0;i<n;i++){if(d->bkmode==OPAQUE)fill(d,x+i*cw,y,x+(i+1)*cw,y+ch,d->bk);glyph(d,x+i*cw,y,s[i]);}d->curx=x+n*cw;d->cury=y;return 1;}
API BOOL ExtTextOutW(HDC h,int x,int y,UINT options,const RECT*r,const uint16_t*s,UINT n,const int*dx){(void)options;GDC*d=dc(h);if(!d||!d->pixels||(!s&&n))return 0;if(r&&d->bkmode==OPAQUE)fill(d,r->left,r->top,r->right,r->bottom,d->bk);int cx=x;for(UINT i=0;i<n;i++){glyph(d,cx,y,s[i]);cx+=dx?dx[i]:8;}return 1;}
API BOOL GetTextExtentPoint32W(HDC h,const uint16_t*s,int n,SIZE*z){GDC*d=dc(h);if(!d||!z||n<0)return 0;z->cx=n*(d->font>=0?objs[d->font].width:8);z->cy=d->font>=0?objs[d->font].height:12;return 1;}
API BOOL GetTextMetricsW(HDC h,void*m){GDC*d=dc(h);if(!d||!m)return 0;g_memset(m,0,64);((int*)m)[0]=12;((int*)m)[1]=9;((int*)m)[2]=3;((int*)m)[4]=8;return 1;}
API int IntersectClipRect(HDC h,int l,int t,int r,int b){GDC*d=dc(h);if(!d)return 0;d->clip.left=g_max(d->clip.left,l);d->clip.top=g_max(d->clip.top,t);d->clip.right=g_min(d->clip.right,r);d->clip.bottom=g_min(d->clip.bottom,b);return d->clip.right<=d->clip.left||d->clip.bottom<=d->clip.top?1:2;}
API int ExcludeClipRect(HDC h,int l,int t,int r,int b){GDC*d=dc(h);if(!d)return 0;if(r<=d->clip.left||l>=d->clip.right||b<=d->clip.top||t>=d->clip.bottom)return 2;if(l<=d->clip.left&&t<=d->clip.top&&r>=d->clip.right&&b>=d->clip.bottom){d->clip=(RECT){0,0,0,0};return 1;}return 0;}
API int SelectClipRgn(HDC h,void*r){GDC*d=dc(h);if(!d)return 0;if(r)return 0;d->clip=(RECT){0,0,d->w,d->h};return 1;}
API BOOL GetClipBox(HDC h,RECT*r){GDC*d=dc(h);if(!d||!r)return 0;*r=d->clip;return 1;}
API BOOL LPtoDP(HDC h,POINT*p,int n){return dc(h)&&p&&n>=0;}
API BOOL DPtoLP(HDC h,POINT*p,int n){return dc(h)&&p&&n>=0;}
API int SetMapMode(HDC h,int m){return dc(h)&&m==1?1:0;}
API int SetTextAlign(HDC h,int m){(void)m;return dc(h)?0:0;}
API int GetObjectW(HGDIOBJ h,int n,void*out){GOBJ*p=obj(h);if(!p||!out)return 0;if(p->type==4&&n>=sizeof(BITMAP)){BITMAP b={0,p->width,p->height,p->width*4,1,32,p->bits};g_memcpy(out,&b,sizeof b);return sizeof b;}return 0;}
API HBITMAP CreateBitmap(int w,int h,UINT planes,UINT bpp,const void*bits){if(w<=0||h<=0||w>2048||h>2048||planes!=1||(bpp!=1&&bpp!=4&&bpp!=8&&bpp!=16&&bpp!=24&&bpp!=32))return 0;uint64_t sz=(uint64_t)w*h*4;if(sz>BMP_BYTES)return 0;for(int i=0;i<BMP_MAX;i++)if(!bmpused[i]){bmpused[i]=1;BYTE*p=bmpdata[i];g_memset(p,0,(size_t)sz);HBITMAP b=obj_new(4,0,0,w,h,p);if(!b){bmpused[i]=0;return 0;}if(bits&&bpp==32)g_memcpy(p,bits,(size_t)sz);return b;}return 0;}
API HBITMAP CreateCompatibleBitmap(HDC h,int w,int z){(void)h;return CreateBitmap(w,z,1,32,0);}
API HBITMAP CreateDIBSection(HDC h,const BITMAPINFO*i,UINT usage,void**bits,HANDLE sec,DWORD off){(void)h;(void)usage;(void)sec;(void)off;if(!i||i->bmiHeader.biWidth<=0||!i->bmiHeader.biHeight||i->bmiHeader.biCompression!=BI_RGB)return 0;int w=i->bmiHeader.biWidth,hh=g_abs(i->bmiHeader.biHeight);HBITMAP b=CreateBitmap(w,hh,1,32,0);GOBJ*p=obj(b);if(p&&bits)*bits=p->bits;return b;}
API HBITMAP CreateDIBitmap(HDC h,const BITMAPINFOHEADER*hdr,DWORD init,const void*bits,const BITMAPINFO*info,UINT usage){(void)h;(void)info;(void)usage;if(!hdr||hdr->biWidth<=0||!hdr->biHeight||hdr->biCompression!=BI_RGB)return 0;int w=hdr->biWidth,hh=g_abs(hdr->biHeight);HBITMAP b=CreateBitmap(w,hh,1,32,0);GOBJ*p=obj(b);if(!p||!(init&4)||!bits)return b;int bpp=hdr->biBitCount;if(bpp!=24&&bpp!=32)return b;int stride=((w*bpp+31)/32)*4;const BYTE*s=bits;for(int y=0;y<hh;y++)for(int x=0;x<w;x++){const BYTE*q=s+(uint64_t)y*stride+x*(bpp/8);((uint32_t*)p->bits)[(hh-1-y)*w+x]=q[2]|q[1]<<8|q[0]<<16;}return b;}
API int GetDIBits(HDC h,HBITMAP b,UINT start,UINT lines,void*bits,BITMAPINFO*info,UINT usage){(void)h;(void)usage;GOBJ*p=obj(b);if(!p||p->type!=4||!info)return 0;int w=p->width,hh=p->height,bpp=info->bmiHeader.biBitCount;if(!bits)return hh;if(bpp!=24&&bpp!=32)return 0;int stride=((w*bpp+31)/32)*4;BYTE*out=bits;for(UINT y=0;y<lines&&start+y<(UINT)hh;y++)for(int x=0;x<w;x++){uint32_t c=((uint32_t*)p->bits)[(hh-1-(start+y))*w+x];BYTE*q=out+(uint64_t)y*stride+x*(bpp/8);q[0]=c;q[1]=c>>8;q[2]=c>>16;if(bpp==32)q[3]=0;}return (int)lines;}
API int SetDIBits(HDC h,HBITMAP b,UINT start,UINT lines,const void*bits,const BITMAPINFO*info,UINT usage){(void)h;(void)usage;GOBJ*p=obj(b);if(!p||p->type!=4||!bits||!info)return 0;int w=p->width,hh=p->height,bpp=info->bmiHeader.biBitCount;if(bpp!=24&&bpp!=32)return 0;int stride=((w*bpp+31)/32)*4;const BYTE*in=bits;for(UINT y=0;y<lines&&start+y<(UINT)hh;y++)for(int x=0;x<w;x++){const BYTE*q=in+(uint64_t)y*stride+x*(bpp/8);((uint32_t*)p->bits)[(hh-1-(start+y))*w+x]=q[2]|q[1]<<8|q[0]<<16;}return (int)lines;}
API LONG GetBitmapBits(HBITMAP b,LONG n,void*out){GOBJ*p=obj(b);if(!p||p->type!=4||!out||n<0)return 0;int z=p->width*p->height*4;if(n<z)z=n;g_memcpy(out,p->bits,z);return z;}
API LONG SetBitmapBits(HBITMAP b,DWORD n,const void*in){GOBJ*p=obj(b);if(!p||p->type!=4||!in)return 0;int z=p->width*p->height*4;if(n<(DWORD)z)z=n;g_memcpy(p->bits,in,z);return z;}
API BOOL GdiFlush(void){return 1;}
API BOOL GdiSetBatchLimit(UINT n){return (BOOL)n;}
API UINT GdiGetBatchLimit(void){return 1;}
API DWORD GetNearestColor(HDC h,DWORD c){return dc(h)?g_rgb(c):CLR_INVALID;}
API DWORD GetPixel(HDC h,int x,int y){GDC*d=dc(h);return d?get(d,x,y):CLR_INVALID;}
API DWORD SetPixel(HDC h,int x,int y,DWORD c){GDC*d=dc(h);if(!d||!inside(d,x,y))return CLR_INVALID;uint32_t old=get(d,x,y);put(d,x,y,c);return old;}
API BOOL SetPixelV(HDC h,int x,int y,DWORD c){return SetPixel(h,x,y,c)!=CLR_INVALID;}
API BOOL GetCurrentPositionEx(HDC h,POINT*p){GDC*d=dc(h);if(!d||!p)return 0;p->x=d->curx;p->y=d->cury;return 1;}
API BOOL GetBrushOrgEx(HDC h,POINT*p){if(!dc(h)||!p)return 0;p->x=p->y=0;return 1;}
API BOOL GetViewportOrgEx(HDC h,POINT*p){if(!dc(h)||!p)return 0;p->x=p->y=0;return 1;}
API BOOL SetViewportOrgEx(HDC h,int x,int y,POINT*p){GDC*d=dc(h);if(!d)return 0;if(p){p->x=d->ox;p->y=d->oy;}d->ox=x;d->oy=y;return 1;}
API BOOL SetWindowOrgEx(HDC h,int x,int y,POINT*p){return SetViewportOrgEx(h,x,y,p);}
API BOOL GetWindowOrgEx(HDC h,POINT*p){GDC*d=dc(h);if(!d||!p)return 0;p->x=d->ox;p->y=d->oy;return 1;}
API int GetObjectA(HGDIOBJ h,int n,void*p){return GetObjectW(h,n,p);}
API HDC ResetDCA(HDC h,const void*p){(void)p;return dc(h)?h:0;}
API HDC ResetDCW(HDC h,const void*p){return ResetDCA(h,p);}
API BOOL DeleteEnhMetaFile(HANDLE h){(void)h;return 0;}
API HANDLE CopyEnhMetaFileW(HANDLE h,const uint16_t*n){(void)h;(void)n;return 0;}
API BOOL PlayEnhMetaFile(HDC h,HANDLE m,const RECT*r){(void)h;(void)m;(void)r;return 0;}
API int GetSystemPaletteEntries(HDC h,UINT a,UINT n,void*p){(void)h;(void)a;(void)n;(void)p;return 0;}
API BOOL UnrealizeObject(HGDIOBJ h){return obj(h)!=0;}
API BOOL GetWorldTransform(HDC h,void*x){(void)x;(void)h;return 0;}
API BOOL SetWorldTransform(HDC h,const void*x){(void)h;(void)x;return 0;}
API BOOL ModifyWorldTransform(HDC h,const void*x,DWORD m){(void)h;(void)x;(void)m;return 0;}
API BOOL GetCharWidth32W(HDC h,UINT a,UINT b,int*out){GDC*d=dc(h);if(!d||!out||b<a||b-a>4096)return 0;for(UINT i=a;i<=b;i++)out[i-a]=d->font>=0?objs[d->font].width:8;return 1;}
API BOOL GetTextExtentExPointW(HDC h,const uint16_t*s,int n,int max,int*fit,int*dx,SIZE*z){if(!dc(h)||!s||!z)return 0;int cw=8;if(dx)for(int i=0;i<n;i++)dx[i]=(i+1)*cw;if(fit)*fit=max/cw<n?max/cw:n;z->cx=n*cw;z->cy=12;return 1;}
API BOOL GetCharABCWidthsW(HDC h,UINT a,UINT b,void*out){if(!dc(h)||!out||b<a||b-a>4096)return 0;int*p=out;for(UINT i=a;i<=b;i++){p[(i-a)*3]=0;p[(i-a)*3+1]=8;p[(i-a)*3+2]=0;}return 1;}
API DWORD GetFontData(HDC h,DWORD t,DWORD o,void*p,DWORD n){(void)h;(void)t;(void)o;(void)p;(void)n;return 0xFFFFFFFFu;}
API DWORD GetGlyphOutlineW(HDC h,UINT c,UINT f,void*m,DWORD n,void*b,const void*t){(void)h;(void)c;(void)f;(void)m;(void)n;(void)b;(void)t;return 0xFFFFFFFFu;}
API BOOL GetPath(HDC h,POINT*p,BYTE*t,int n){(void)h;(void)p;(void)t;(void)n;return 0;}
API int AbortPath(HDC h){(void)h;return 0;}
API BOOL BeginPath(HDC h){(void)h;return 0;}
API BOOL EndPath(HDC h){(void)h;return 0;}
API BOOL StrokePath(HDC h){(void)h;return 0;}
API BOOL FillPath(HDC h){(void)h;return 0;}
API BOOL StrokeAndFillPath(HDC h){(void)h;return 0;}
API BOOL FlattenPath(HDC h){(void)h;return 0;}
API BOOL WidenPath(HDC h){(void)h;return 0;}
API BOOL PolyBezier(HDC h,const POINT*p,DWORD n){GDC*d=dc(h);if(!d||!p||n<4)return 0;for(DWORD i=0;i+3<n;i+=3){POINT a=p[i],b=p[i+1],c=p[i+2],e=p[i+3],last=a;for(int t=1;t<=32;t++){int u=32-t;POINT q={(u*u*u*a.x+3*u*u*t*b.x+3*u*t*t*c.x+t*t*t*e.x)/32768,(u*u*u*a.y+3*u*u*t*b.y+3*u*t*t*c.y+t*t*t*e.y)/32768};line(d,last.x,last.y,q.x,q.y,pen_color(d));last=q;}}return 1;}
API BOOL PolyBezierTo(HDC h,const POINT*p,DWORD n){GDC*d=dc(h);if(!d||!p||n<3)return 0;POINT q[4]={{d->curx,d->cury},p[0],p[1],p[2]};BOOL r=PolyBezier(h,q,4);d->curx=p[2].x;d->cury=p[2].y;return r;}
API BOOL FloodFill(HDC h,int x,int y,DWORD c){GDC*d=dc(h);if(!d||!inside(d,x,y))return 0;uint32_t target=get(d,x,y);if(target==c)return 1;int l=x,r=x;while(l>0&&get(d,l-1,y)==target)l--;while(r+1<d->w&&get(d,r+1,y)==target)r++;for(int xx=l;xx<=r;xx++)put(d,xx,y,c);return 1;}
API BOOL ExtFloodFill(HDC h,int x,int y,DWORD c,UINT type){(void)type;return FloodFill(h,x,y,c);}
API BOOL GetDCOrgEx(HDC h,POINT*p){if(!dc(h)||!p)return 0;p->x=p->y=0;return 1;}
API BOOL GetViewportExtEx(HDC h,SIZE*p){GDC*d=dc(h);if(!d||!p)return 0;p->cx=d->w;p->cy=d->h;return 1;}
API BOOL SetViewportExtEx(HDC h,int x,int y,SIZE*p){GDC*d=dc(h);if(!d||x<=0||y<=0)return 0;if(p){p->cx=d->w;p->cy=d->h;}d->w=x;d->h=y;return 1;}
API BOOL GetWindowExtEx(HDC h,SIZE*p){return GetViewportExtEx(h,p);}
API BOOL SetWindowExtEx(HDC h,int x,int y,SIZE*p){return SetViewportExtEx(h,x,y,p);}
API int GetGraphicsMode(HDC h){return dc(h)?1:0;}
API int SetGraphicsMode(HDC h,int m){(void)m;return dc(h)?1:0;}
API BOOL GetMiterLimit(HDC h,float*p){if(!dc(h)||!p)return 0;*p=10.0f;return 1;}
API BOOL SetMiterLimit(HDC h,float v,float*p){union{float f;uint32_t u;}value;value.f=v;uint32_t magnitude=value.u&0x7fffffffu;if(!dc(h)||(value.u&0x80000000u)||!magnitude||(magnitude&0x7f800000u)==0x7f800000u)return 0;if(p)*p=10.0f;return 1;}
API DWORD GetDCPenColor(HDC h){GDC*d=dc(h);return d&&d->pen>=0?objs[d->pen].color:CLR_INVALID;}
API DWORD SetDCPenColor(HDC h,DWORD c){GDC*d=dc(h);if(!d||d->pen<0)return CLR_INVALID;DWORD o=objs[d->pen].color;objs[d->pen].color=g_rgb(c);return o;}
API DWORD GetDCBrushColor(HDC h){GDC*d=dc(h);return d&&d->brush>=0?objs[d->brush].color:CLR_INVALID;}
API DWORD SetDCBrushColor(HDC h,DWORD c){GDC*d=dc(h);if(!d||d->brush<0)return CLR_INVALID;DWORD o=objs[d->brush].color;objs[d->brush].color=g_rgb(c);return o;}
