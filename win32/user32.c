/* Lumen USER32: process-local window manager, framebuffer compositor and input/message pump. */
#include <stdint.h>
#include <stddef.h>
#include "../include/abi.h"
#include "../include/win32_gdi.h"
typedef uint16_t WCHAR; typedef uint32_t DWORD,UINT,BOOL; typedef int32_t LONG; typedef uintptr_t WPARAM; typedef intptr_t LPARAM,LRESULT; typedef void *HANDLE;
#if defined(__i386__)
#define CALLBACK __attribute__((stdcall))
#else
#define CALLBACK
#endif
typedef LRESULT (CALLBACK *WNDPROC)(void*,UINT,WPARAM,LPARAM);
#if defined(__i386__)
#define API __declspec(dllexport) __attribute__((stdcall))
#else
#define API __declspec(dllexport)
#endif
#define TRUE 1
#define FALSE 0
#define WM_CREATE 1
#define WM_NCCREATE 129
#define WM_NCDESTROY 130
#define WM_DESTROY 2
#define WM_MOVE 3
#define WM_SIZE 5
#define WM_SETFOCUS 7
#define WM_KILLFOCUS 8
#define WM_ENABLE 10
#define WM_PAINT 15
#define WM_COMMAND 0x0111
#define WM_NCHITTEST 0x0084
#define WM_TIMER 0x0113
#define BM_GETCHECK 0x00F0
#define BM_SETCHECK 0x00F1
#define BM_CLICK 0x00F5
#define VK_UP 38
#define VK_DOWN 40
#define WS_TABSTOP 0x00010000u
#define MB_OK 0
#define MB_OKCANCEL 1
#define MB_YESNO 4
#define IDCANCEL 2
#define IDNO 7
#define BS_PUSHBUTTON 0
#define BS_DEFPUSHBUTTON 1
#define ES_AUTOHSCROLL 0x0080
#define WM_CLOSE 16
#define WM_QUIT 18
#define WM_ERASEBKGND 20
#define WM_SHOWWINDOW 24
#define WM_KEYDOWN 256
#define WM_KEYUP 257
#define WM_CHAR 258
#define WM_MOUSEMOVE 512
#define WM_LBUTTONDOWN 513
#define WM_LBUTTONUP 514
#define WS_CHILD 0x40000000u
#define WS_VISIBLE 0x10000000u
#define WS_DISABLED 0x08000000u
#define WS_CAPTION 0x00C00000u
#define WS_BORDER 0x00800000u
#define WS_OVERLAPPEDWINDOW 0x00CF0000u
#define CW_USEDEFAULT ((int)0x80000000)
#define SW_HIDE 0
#define SW_SHOWNORMAL 1
#define SW_SHOWMINIMIZED 2
#define SW_SHOWMAXIMIZED 3
#define SW_SHOW 5
#define SW_MINIMIZE 6
#define SW_RESTORE 9
#define PM_NOREMOVE 0
#define PM_REMOVE 1
#define GWLP_WNDPROC (-4)
#define GWLP_USERDATA (-21)
#define GWLP_ID (-12)
#define GWL_STYLE (-16)
#define COLOR_WINDOW 5
#define COLOR_WINDOWTEXT 8
#define COLOR_BTNFACE 15
#define COLOR_BTNTEXT 18
#define COLOR_HIGHLIGHT 13
#define SM_CXSCREEN 0
#define SM_CYSCREEN 1
#define SM_CYCAPTION 4
#define SM_CXFRAME 32
#define SM_CYFRAME 33
#define SWP_NOSIZE 1
#define SWP_NOMOVE 2
#define SWP_NOZORDER 4
#define SWP_SHOWWINDOW 0x40
#define SWP_HIDEWINDOW 0x80
#define GW_CHILD 5
#define GW_HWNDNEXT 2
#define GW_HWNDFIRST 0
#define VK_RETURN 13
#define VK_ESCAPE 27
#define VK_TAB 9
#define VK_SPACE 32
#define IDOK 1
#define IDYES 6
#define HTCLIENT 1
typedef LUMEN_GDI_RECT RECT;
typedef struct { LONG x,y; } POINT;
typedef struct { void *hwnd; UINT message; WPARAM wParam; LPARAM lParam; DWORD time; POINT pt; } MSG;
typedef struct { void *hwnd; void *hdc; RECT rcPaint; BOOL erase; } PAINTSTRUCT;
typedef struct { UINT style; WNDPROC lpfnWndProc; int cbClsExtra,cbWndExtra; void *hInstance,*hIcon,*hCursor,*hbrBackground; const WCHAR *lpszMenuName,*lpszClassName; } WNDCLASSW;
typedef struct { UINT cbSize,style; WNDPROC lpfnWndProc; int cbClsExtra,cbWndExtra; void *hInstance,*hIcon,*hCursor,*hbrBackground; const WCHAR *lpszMenuName,*lpszClassName; } WNDCLASSEXW;
typedef struct { uint64_t addr; uint32_t width,height,pitch,format; } FBINFO;
typedef struct { int32_t x,y,buttons; } MOUSEINFO;
typedef struct { uint32_t cbSize; void *hwndOwner,*hInstance; const WCHAR *lpszText,*lpszCaption; DWORD dwStyle; const WCHAR *lpszIcon; uintptr_t dwContextHelpId,dwCallback,dwLanguageId; } MSGBOXPARAMSW;
typedef struct { void *lpCreateParams,*hInstance,*hMenu,*hwndParent; int cy,cx,y,x; LONG style; const WCHAR *lpszName,*lpszClass; DWORD dwExStyle; } CREATESTRUCTW;
static intptr_t sc(intptr_t n,intptr_t a,intptr_t b,intptr_t c){
#if defined(__i386__)
uint32_t r;__asm__ volatile("int $0x80":"=a"(r):"a"((uint32_t)n),"b"((uint32_t)a),"c"((uint32_t)b),"d"((uint32_t)c):"memory","cc");return (int32_t)r;
#else
intptr_t r;__asm__ volatile("syscall":"=a"(r):"a"(n),"D"(a),"S"(b),"d"(c):"rcx","r11","memory");return r;
#endif
}
static void *mset(void*d,int v,size_t n){uint8_t*p=d;while(n--)*p++=(uint8_t)v;return d;}
static void *mcpy(void*d,const void*s,size_t n){uint8_t*a=d;const uint8_t*b=s;while(n--)*a++=*b++;return d;}
static int wcmp(const WCHAR*a,const WCHAR*b){if(!a||!b)return a?1:b?-1:0;while(*a&&*a==*b){a++;b++;}return (int)*a-(int)*b;}
static size_t wlen(const WCHAR*s){size_t n=0;if(s)while(s[n])n++;return n;}
static uint32_t *fb;static uint32_t fw,fh,fp,ff;
static int fb_init(void){if(fb)return 1;FBINFO f;mset(&f,0,sizeof f);if(sc(SYS_MAPFB,(intptr_t)&f,0,0))return 0;fb=(uint32_t*)(uintptr_t)f.addr;fw=f.width;fh=f.height;fp=f.pitch;ff=f.format;return fb&&fw&&fh&&fp>=fw*4;}
static uint32_t color(uint32_t c){uint32_t r=c&255,g=(c>>8)&255,b=(c>>16)&255;return ff==1?(r<<16)|(g<<8)|b:(b<<16)|(g<<8)|r;}
static void px(int x,int y,uint32_t c){if(fb&&x>=0&&y>=0&&x<(int)fw&&y<(int)fh)*(uint32_t*)((uint8_t*)fb+(size_t)y*fp+x*4)=color(c);}
static void rectfill(int l,int t,int r,int b,uint32_t c){if(!fb_init())return;if(l<0)l=0;if(t<0)t=0;if(r>(int)fw)r=fw;if(b>(int)fh)b=fh;for(int y=t;y<b;y++){uint32_t*p=(uint32_t*)((uint8_t*)fb+(size_t)y*fp);for(int x=l;x<r;x++)p[x]=color(c);}}
static const uint8_t font5[38][5]={
{0x7e,0x11,0x11,0x11,0x7e},{0x7f,0x49,0x49,0x49,0x36},{0x3e,0x41,0x41,0x41,0x22},{0x7f,0x41,0x41,0x22,0x1c},{0x7f,0x49,0x49,0x49,0x41},{0x7f,0x09,0x09,0x09,0x01},{0x3e,0x41,0x49,0x49,0x7a},{0x7f,0x08,0x08,0x08,0x7f},{0x41,0x7f,0x41,0,0},{0x20,0x40,0x41,0x3f,0x01},{0x7f,0x08,0x14,0x22,0x41},{0x7f,0x40,0x40,0x40,0x40},{0x7f,0x02,0x0c,0x02,0x7f},{0x7f,0x04,0x08,0x10,0x7f},{0x3e,0x41,0x41,0x41,0x3e},{0x7f,0x09,0x09,0x09,0x06},{0x3e,0x41,0x51,0x21,0x5e},{0x7f,0x09,0x19,0x29,0x46},{0x46,0x49,0x49,0x49,0x31},{0x01,0x01,0x7f,0x01,0x01},{0x3f,0x40,0x40,0x40,0x3f},{0x1f,0x20,0x40,0x20,0x1f},{0x3f,0x40,0x38,0x40,0x3f},{0x63,0x14,0x08,0x14,0x63},{0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},
{0x3e,0x51,0x49,0x45,0x3e},{0x00,0x42,0x7f,0x40,0x00},{0x62,0x51,0x49,0x49,0x46},{0x22,0x41,0x49,0x49,0x36},{0x18,0x14,0x12,0x7f,0x10},{0x2f,0x49,0x49,0x49,0x31},{0x3e,0x49,0x49,0x49,0x32},{0x01,0x71,0x09,0x05,0x03},{0x36,0x49,0x49,0x49,0x36},{0x26,0x49,0x49,0x49,0x3e},{0,0,0,0,0},{0x08,0x08,0x08,0x08,0x08}};
static void glyph(int x,int y,uint16_t ch,uint32_t fg,uint32_t bg){if(ch>='a'&&ch<='z')ch-=32;int ix=-1;if(ch>='A'&&ch<='Z')ix=ch-'A';else if(ch>='0'&&ch<='9')ix=26+ch-'0';else if(ch==' ')ix=36;else if(ch=='-')ix=37;if(ix<0)ix=36;for(int xx=0;xx<5;xx++)for(int yy=0;yy<7;yy++)px(x+xx,y+yy,(font5[ix][xx]&(1<<yy))?fg:bg);}
static void textdraw(int x,int y,const WCHAR*s,uint32_t fg,uint32_t bg){if(!s)return;for(size_t i=0;s[i];i++){glyph(x,y,s[i],fg,bg);x+=8;}}
#define DESKTOP_HANDLE ((void*)(uintptr_t)0x10000u)
#define WMAX 64
#define CMAX 32
#define QMAX 256
typedef struct {int used;WCHAR name[64];WNDPROC proc;UINT style;void*inst;void*bg;} WCLASS;
typedef struct {int used,visible,enabled,invalid,modal;uint32_t style,exstyle;int x,y,w,h,id;void*parent,*inst,*menu;WCHAR title[128];WCLASS*cls;LRESULT(*proc)(void*,UINT,WPARAM,LPARAM);intptr_t userdata,extra[8];} WINDOW;
static WCLASS classes[CMAX];static WCLASS builtin[6];static LUMEN_GDI_DC window_dcs[WMAX],desktop_dc;static int msg_result;static WINDOW wins[WMAX];static int zorder[WMAX],zcount,focus=-1,active=-1,quit=0,quitcode=0;static MSG queue[QMAX];static unsigned qhead,qtail;static int lastmx=-1,lastmy=-1,lastmb,drag=-1,drag_dx,drag_dy,capture=-1;static void *cursor_current;static void draw_cursor_now(void);API BOOL DrawIconEx(void*,int,int,void*,int,int,UINT,void*,UINT);
static void *wh(int i){return (void*)(uintptr_t)(0x10001u+(unsigned)i);}
static int wi(void*h){uintptr_t v=(uintptr_t)h;if(v==0x10000u)return -2;if(v<0x10001u||v>=0x10001u+WMAX)return -1;int i=(int)(v-0x10001u);return wins[i].used?i:-1;}
static int post(void*h,UINT m,WPARAM w,LPARAM l){unsigned n=(qtail+1)&(QMAX-1);if(n==qhead)return 0;queue[qtail]=(MSG){h,m,w,l,0,{0,0}};qtail=n;return 1;}
static void zfront(int i){for(int k=0;k<zcount;k++)if(zorder[k]==i){for(;k<zcount-1;k++)zorder[k]=zorder[k+1];zcount--;break;}if(zcount<WMAX)zorder[zcount++]=i;}
static void abspos(int i,int*x,int*y){if(i==-2){*x=*y=0;return;}*x=wins[i].x;*y=wins[i].y;if(wins[i].style&WS_CHILD){int p=wi(wins[i].parent);if(p>=0){*x+=wins[p].x;*y+=wins[p].y+28;}}}
static void draw_window(int i){WINDOW*w=&wins[i];if(!w->used||!w->visible||!fb_init())return;int x,y;abspos(i,&x,&y);int ww=w->w,hh=w->h;if(w->style&WS_CHILD){rectfill(x,y,x+ww,y+hh,0x00f0f0f0);return;}rectfill(x,y,x+ww,y+hh,0);rectfill(x+1,y+1,x+ww-1,y+hh-1,0x00f0f0f0);rectfill(x+1,y+1,x+ww-1,y+28, i==active?0x003a78d4:0x00606060);textdraw(x+9,y+9,w->title,0xffffff,0);rectfill(x+ww-25,y+4,x+ww-5,y+23,0x00c05050);textdraw(x+ww-20,y+9,(const WCHAR[]){'X',0},0xffffff,0);}
static void paint_all(void){if(!fb_init())return;for(int k=0;k<zcount;k++){int i=zorder[k];draw_window(i);if(wins[i].used&&wins[i].visible)wins[i].proc(wh(i),WM_PAINT,0,0);}}
static void timer_poll(void);
static int icon_index(void *h);
API void *GetDC(void *h);
API int ReleaseDC(void *h,void *dc);
static void poll_input(void){int changed=0;for(int n=0;n<32;n++){intptr_t k=sc(SYS_POLLKEY,0,0,0);if(k<0)break;if(focus>=0&&wins[focus].used){post(wh(focus),WM_KEYDOWN,(WPARAM)k,0);if(k>=32&&k<127)post(wh(focus),WM_CHAR,(WPARAM)k,0);if((k==13||k==32)&&wins[focus].cls==&builtin[1])post(wh(focus),WM_LBUTTONUP,1,0);changed=1;}}MOUSEINFO m={0};sc(SYS_MOUSE,(intptr_t)&m,0,0);if(m.x!=lastmx||m.y!=lastmy){int target=capture>=0&&wins[capture].used?capture:focus;if(target>=0&&wins[target].used){int cx,cy;abspos(target,&cx,&cy);post(wh(target),WM_MOUSEMOVE,0,(LPARAM)(((uint16_t)(m.y-cy)<<16)|(uint16_t)(m.x-cx)));}lastmx=m.x;lastmy=m.y;changed=1;}if(m.buttons!=lastmb){changed=1;int down=(m.buttons&1)&&!(lastmb&1),up=!(m.buttons&1)&&(lastmb&1),target=-1;for(int k=zcount-1;k>=0;k--){int j=zorder[k],x,y;WINDOW*w=&wins[j];abspos(j,&x,&y);if(w->visible&&m.x>=x&&m.y>=y&&m.x<x+w->w&&m.y<y+w->h){target=j;break;}}if(up&&capture>=0&&wins[capture].used)target=capture;if(target>=0){int j=target;zfront(j);if(focus!=j){if(focus>=0)post(wh(focus),WM_KILLFOCUS,0,0);focus=active=j;post(wh(j),WM_SETFOCUS,0,0);}WINDOW*w=&wins[j];int ax,ay;abspos(j,&ax,&ay);if(down){capture=j;if(!(w->style&WS_CHILD)&&m.y<ay+28){if(m.x>ax+w->w-30)post(wh(j),WM_CLOSE,0,0);else{drag=j;drag_dx=m.x-ax;drag_dy=m.y-ay;}}else post(wh(j),WM_LBUTTONDOWN,1,(LPARAM)(((uint16_t)(m.y-ay)<<16)|(uint16_t)(m.x-ax)));}if(up)post(wh(j),WM_LBUTTONUP,0,(LPARAM)(((uint16_t)(m.y-ay)<<16)|(uint16_t)(m.x-ax)));}if(up){drag=-1;capture=-1;}lastmb=m.buttons;}timer_poll();if(changed){paint_all();draw_cursor_now();}}
API BOOL DestroyWindow(void*);
API BOOL InvalidateRect(void*,const RECT*,BOOL);
API BOOL IsDialogMessageW(void*,MSG*);
static uint32_t tick_now(void);

#define WM_SETTEXT 0x000C
#define WM_GETTEXT 0x000D
#define WM_GETTEXTLENGTH 0x000E
#define BM_GETSTATE 0x00F2
#define BM_SETSTATE 0x00F3
#define BM_SETSTYLE 0x00F4
#define STM_SETIMAGE 0x0172
#define STM_GETIMAGE 0x0173
#define EM_GETSEL 0x00B0
#define EM_SETSEL 0x00B1
#define EM_GETRECT 0x00B2
#define EM_SETRECT 0x00B3
#define EM_SETRECTNP 0x00B4
#define EM_SCROLL 0x00B5
#define EM_LINESCROLL 0x00B6
#define EM_SCROLLCARET 0x00B7
#define EM_GETMODIFY 0x00B8
#define EM_SETMODIFY 0x00B9
#define EM_GETLINECOUNT 0x00BA
#define EM_LINEINDEX 0x00BB
#define EM_SETHANDLE 0x00BC
#define EM_GETHANDLE 0x00BD
#define EM_GETTHUMB 0x00BE
#define EM_LINELENGTH 0x00C1
#define EM_REPLACESEL 0x00C2
#define EM_GETLINE 0x00C4
#define EM_LIMITTEXT 0x00C5
#define EM_SETLIMITTEXT 0x00C5
#define EM_CANUNDO 0x00C6
#define EM_UNDO 0x00C7
#define EM_SETREADONLY 0x00CF
#define LB_ADDSTRING 0x0180
#define LB_INSERTSTRING 0x0181
#define LB_DELETESTRING 0x0182
#define LB_RESETCONTENT 0x0184
#define LB_SETSEL 0x0185
#define LB_SETCURSEL 0x0186
#define LB_GETSEL 0x0187
#define LB_GETCURSEL 0x0188
#define LB_GETTEXT 0x0189
#define LB_GETTEXTLEN 0x018A
#define LB_GETCOUNT 0x018B
#define LB_SELECTSTRING 0x018C
#define LB_FINDSTRING 0x018F
#define LB_GETITEMDATA 0x0199
#define LB_SETITEMDATA 0x019A
#define CB_ADDSTRING 0x0143
#define CB_DELETESTRING 0x0144
#define CB_GETCOUNT 0x0146
#define CB_GETCURSEL 0x0147
#define CB_GETLBTEXT 0x0148
#define CB_GETLBTEXTLEN 0x0149
#define CB_RESETCONTENT 0x014B
#define CB_FINDSTRING 0x014C
#define CB_SELECTSTRING 0x014D
#define CB_SETCURSEL 0x014E
#define CB_SHOWDROPDOWN 0x014F
#define CB_GETITEMDATA 0x0150
#define CB_SETITEMDATA 0x0151
#define CB_GETDROPPEDSTATE 0x0157
#define SBM_SETPOS 0x00E0
#define SBM_GETPOS 0x00E1
#define SBM_SETRANGE 0x00E2
#define SBM_SETRANGEREDRAW 0x00E6
#define CBN_SELCHANGE 1
#define LBN_SELCHANGE 1
#define BS_CHECKBOX 2
#define BS_AUTOCHECKBOX 3
#define BS_RADIOBUTTON 4
#define BS_3STATE 5
#define BS_AUTO3STATE 6
#define BS_GROUPBOX 7
#define BS_AUTORADIOBUTTON 9
#define SS_ICON 3
#define SS_BITMAP 14
typedef struct {int count,sel,top,dropped;struct {WCHAR text[96];intptr_t data;} item[48];} LISTDATA;
static LISTDATA listdata[WMAX];
static void draw_bitmap_handle(void*hdc,void*bitmap,int x,int y,int w,int h);
static int is_list_class(WINDOW*p){return p->cls==&builtin[3]||p->cls==&builtin[5];}
static LRESULT CALLBACK builtin_proc(void*h,UINT m,WPARAM w,LPARAM l){
 if(m==WM_NCCREATE)return 1;int i=wi(h);if(i<0)return 0;WINDOW*p=&wins[i];int x,y;abspos(i,&x,&y);
 if(m==WM_SETTEXT){const WCHAR*t=(const WCHAR*)l;if(!t)return 0;size_t n=wlen(t);if(n>127)n=127;mcpy(p->title,t,n*2);p->title[n]=0;InvalidateRect(h,0,1);return 1;}
 if(m==WM_GETTEXT){WCHAR*out=(WCHAR*)l;int cap=(int)w;if(!out||cap<=0)return 0;int n=(int)wlen(p->title);if(n>=cap)n=cap-1;mcpy(out,p->title,n*2);out[n]=0;return n;}
 if(m==WM_GETTEXTLENGTH)return (LRESULT)wlen(p->title);
 if(m==WM_PAINT){
  if(p->cls==&builtin[0]){if((p->style&0x1fu)==SS_ICON&&icon_index((void*)p->extra[1])>=0){void*dc=GetDC(h);DrawIconEx(dc,x,y,(void*)p->extra[1],p->w,p->h,0,0,0);ReleaseDC(h,dc);}else if((p->style&0x1fu)==SS_BITMAP&&p->extra[1]){void*dc=GetDC(h);draw_bitmap_handle(dc,(void*)p->extra[1],x,y,p->w,p->h);ReleaseDC(h,dc);}else textdraw(x+2,y+2,p->title,0,0x00f0f0f0);}
  else if(p->cls==&builtin[1]){rectfill(x,y,x+p->w,y+p->h,0x00d8d8d8);rectfill(x+1,y+1,x+p->w-1,y+p->h-1,0x00f0f0f0);unsigned bt=p->style&15u;if(bt==BS_CHECKBOX||bt==BS_AUTOCHECKBOX||bt==BS_3STATE||bt==BS_AUTO3STATE||bt==BS_RADIOBUTTON||bt==BS_AUTORADIOBUTTON){rectfill(x+5,y+5,x+17,y+17,0x00808080);rectfill(x+6,y+6,x+16,y+16,0x00ffffff);if(p->extra[0])rectfill(x+9,y+9,x+13,y+13,0x00000000);textdraw(x+22,y+(p->h-7)/2,p->title,0,0x00f0f0f0);}else if(bt==BS_GROUPBOX){rectfill(x+5,y+9,x+p->w-5,y+10,0x00808080);textdraw(x+9,y,p->title,0,0x00f0f0f0);}else textdraw(x+6,y+(p->h-7)/2,p->title,0,0x00f0f0f0);}
  else if(p->cls==&builtin[2]){rectfill(x,y,x+p->w,y+p->h,0x00ffffff);rectfill(x,y,x+p->w,y+1,0x00808080);textdraw(x+4,y+4,p->title,0,0x00ffffff);if(focus==i)rectfill(x+4+(int)p->extra[1]*8,y+13,x+5+(int)p->extra[1]*8,y+14,0);}
  else if(is_list_class(p)){rectfill(x,y,x+p->w,y+p->h,0x00ffffff);rectfill(x,y,x+p->w,y+1,0x00808080);LISTDATA*d=&listdata[i];int rows=p->h/16;if(rows<1)rows=1;for(int n=0;n<rows&&d->top+n<d->count;n++){int k=d->top+n,yy=y+n*16;if(k==d->sel)rectfill(x+1,yy,x+p->w-1,yy+16,0x00d77800);textdraw(x+4,yy+4,d->item[k].text,k==d->sel?0xffffff:0,k==d->sel?0x00d77800:0x00ffffff);}}
  else if(p->cls==&builtin[4]){rectfill(x,y,x+p->w,y+p->h,0x00e0e0e0);rectfill(x+1,y+1,x+p->w-1,y+p->h-1,0x00808080);rectfill(x+3,y+3,x+p->w-3,y+p->h-3,0x00c0c0c0);int range=(int)p->extra[1]-(int)p->extra[0];int pos=(int)p->extra[2]-(int)p->extra[0];int track=(p->style&1u)?p->h-8:p->w-8;int thumb=track/8;if(thumb<8)thumb=8;int at=range>0?pos*(track-thumb)/range:0;if(p->style&1u)rectfill(x+3,y+4+at,x+p->w-3,y+4+at+thumb,0x00606060);else rectfill(x+4+at,y+3,x+4+at+thumb,y+p->h-3,0x00606060);}
  return 0;
 }
 if(p->cls==&builtin[0]&&m==STM_SETIMAGE){void*old=(void*)p->extra[1];p->extra[1]=(intptr_t)l;InvalidateRect(h,0,1);return (LRESULT)old;}
 if(p->cls==&builtin[0]&&m==STM_GETIMAGE)return p->extra[1];
 if(p->cls==&builtin[1]&&m==BM_SETCHECK){p->extra[0]=(intptr_t)w;InvalidateRect(h,0,1);return 0;}
 if(p->cls==&builtin[1]&&m==BM_GETCHECK)return p->extra[0];
 if(p->cls==&builtin[1]&&m==BM_GETSTATE)return (p->extra[0]?4:0)|(p->extra[2]?8:0);
 if(p->cls==&builtin[1]&&m==BM_SETSTATE){p->extra[2]=(intptr_t)w;InvalidateRect(h,0,1);return 0;}
 if(p->cls==&builtin[1]&&m==BM_SETSTYLE){p->style=(p->style&~15u)|((uint32_t)w&15u);InvalidateRect(h,0,1);return 0;}
 if(p->cls==&builtin[2]){
  if(m==EM_GETSEL){if((void*)w)*(DWORD*)w=(DWORD)p->extra[2];if((void*)l)*(DWORD*)l=(DWORD)p->extra[3];return ((p->extra[3]&0xffff)<<16)|(p->extra[2]&0xffff);}
  if(m==EM_SETSEL){int n=(int)wlen(p->title);int a=(int)w,b=(int)l;if(a<0)a=n;if(b<0)b=n;if(a>n)a=n;if(b>n)b=n;p->extra[2]=a;p->extra[3]=b;p->extra[1]=b;return 0;}
  if(m==EM_LIMITTEXT||m==EM_SETLIMITTEXT){p->extra[4]=w?(intptr_t)w:32767;return 0;}
  if(m==EM_SETREADONLY){p->extra[5]=(intptr_t)w;return 1;}
  if(m==EM_GETMODIFY)return p->extra[6];
  if(m==EM_SETMODIFY){p->extra[6]=(intptr_t)w;return 0;}
  if(m==EM_GETLINECOUNT){int n=1;for(const WCHAR*q=p->title;*q;q++)if(*q=='\n')n++;return n;}
  if(m==EM_LINELENGTH){int n=(int)w;if(n<0)n=0;int z=(int)wlen(p->title);if(n>z)return 0;int a=n;while(a<z&&p->title[a]!='\n')a++;int b=n;while(b>0&&p->title[b-1]!='\n')b--;return a-b;}
  if(m==EM_REPLACESEL){const WCHAR*t=(const WCHAR*)l;if(!t||p->extra[5])return 0;int n=(int)wlen(p->title),a=(int)p->extra[2],b=(int)p->extra[3];if(a>b){int q=a;a=b;b=q;}if(a<0)a=0;if(b>n)b=n;int add=(int)wlen(t),lim=p->extra[4]?(int)p->extra[4]:32767;if(n-(b-a)+add>lim)add=lim-(n-(b-a));if(add<0)add=0;for(int k=b;k<n;k++)p->title[a+add+k-b]=p->title[k];mcpy(p->title+a,t,add*2);p->title[n-(b-a)+add]=0;p->extra[1]=p->extra[2]=a+add;p->extra[3]=a+add;p->extra[6]=1;InvalidateRect(h,0,1);return 1;}
  if(m==EM_CANUNDO)return 0;if(m==EM_UNDO)return 0;
  if(m==WM_CHAR&&!p->extra[5]){int n=(int)wlen(p->title),a=(int)p->extra[2],b=(int)p->extra[3];if(a>b){int q=a;a=b;b=q;}if(w==8&&a==b&&a>0)a--;if(w==8||w>=32){if(w!=8&&w>=0x10000)return 0;if(a<0)a=0;if(b>n)b=n;int add=w==8?0:1,lim=p->extra[4]?(int)p->extra[4]:32767;if(n-(b-a)+add>lim)return 0;for(int k=b;k<n;k++)p->title[a+add+k-b]=p->title[k];if(add)p->title[a]=(WCHAR)w;p->title[n-(b-a)+add]=0;p->extra[1]=p->extra[2]=a+add;p->extra[3]=a+add;p->extra[6]=1;InvalidateRect(h,0,1);}return 0;}
 }
 if(is_list_class(p)){
  LISTDATA*d=&listdata[i];int combo=p->cls==&builtin[5];int addmsg=combo?CB_ADDSTRING:LB_ADDSTRING,insmsg=combo?0x014A:LB_INSERTSTRING,delmsg=combo?CB_DELETESTRING:LB_DELETESTRING,resetmsg=combo?CB_RESETCONTENT:LB_RESETCONTENT,countmsg=combo?CB_GETCOUNT:LB_GETCOUNT,selmsg=combo?CB_SETCURSEL:LB_SETCURSEL,getsel=combo?CB_GETCURSEL:LB_GETCURSEL,textmsg=combo?CB_GETLBTEXT:LB_GETTEXT,lenmsg=combo?CB_GETLBTEXTLEN:LB_GETTEXTLEN,findmsg=combo?CB_FINDSTRING:LB_FINDSTRING;
  if(m==addmsg||m==insmsg){const WCHAR*t=(const WCHAR*)l;if(!t||d->count>=48)return -1;int at=m==addmsg?d->count:(int)w;if(at<0)at=d->count;if(at>d->count)at=d->count;for(int k=d->count;k>at;k--)d->item[k]=d->item[k-1];size_t n=wlen(t);if(n>95)n=95;mcpy(d->item[at].text,t,n*2);d->item[at].text[n]=0;d->item[at].data=0;d->count++;if(d->sel>=at)d->sel++;InvalidateRect(h,0,1);return at;}
  if(m==delmsg){int at=(int)w;if(at<0||at>=d->count)return -1;for(int k=at;k<d->count-1;k++)d->item[k]=d->item[k+1];d->count--;if(d->sel==at)d->sel=-1;else if(d->sel>at)d->sel--;InvalidateRect(h,0,1);return d->count;}
  if(m==resetmsg){d->count=0;d->sel=-1;d->top=0;InvalidateRect(h,0,1);return 0;}
  if(m==countmsg)return d->count;
  if(m==selmsg){int at=(int)w;if(at==-1){d->sel=-1;return 0;}if(at<0||at>=d->count)return -1;d->sel=at;InvalidateRect(h,0,1);return at;}
  if(m==getsel)return d->sel;
  if(m==textmsg){int at=(int)w;if(at<0||at>=d->count||!l)return -1;mcpy((void*)l,d->item[at].text,(wlen(d->item[at].text)+1)*2);return wlen(d->item[at].text);}
  if(m==lenmsg){int at=(int)w;return at<0||at>=d->count?-1:(LRESULT)wlen(d->item[at].text);}
  if(m==findmsg||m==(combo?CB_SELECTSTRING:LB_SELECTSTRING)){int start=(int)w;const WCHAR*t=(const WCHAR*)l;if(!t)return -1;for(int k=0;k<d->count;k++){int at=(start+k+1)%d->count;const WCHAR*a=d->item[at].text;int z=0;while(t[z]&&a[z]&&((t[z]|32)==(a[z]|32)))z++;if(!t[z]){if(m!=(findmsg))d->sel=at;return at;}}return -1;}
  if(m==(combo?CB_GETITEMDATA:LB_GETITEMDATA)){int at=(int)w;return at<0||at>=d->count?-1:d->item[at].data;}
  if(m==(combo?CB_SETITEMDATA:LB_SETITEMDATA)){int at=(int)w;if(at<0||at>=d->count)return -1;d->item[at].data=l;return 0;}
  if(combo&&m==CB_SHOWDROPDOWN){d->dropped=!!w;InvalidateRect(h,0,1);return 1;}
  if(combo&&m==CB_GETDROPPEDSTATE)return d->dropped;
  if(m==WM_CHAR&&d->count){int at=d->sel;if(w==VK_RETURN&&at>=0)post(p->parent,WM_COMMAND,((WPARAM)CBN_SELCHANGE<<16)|(uint16_t)p->id,(LPARAM)h);return 0;}
  if(m==WM_KEYDOWN&&d->count){if(w==VK_DOWN&&d->sel<d->count-1)d->sel++;if(w==VK_UP&&d->sel>0)d->sel--;InvalidateRect(h,0,1);return 0;}
  if(m==WM_LBUTTONUP&&d->count){int at=((int16_t)((uint32_t)l>>16))/16;if(at>=0&&at<d->count){d->sel=d->top+at;post(p->parent,WM_COMMAND,((WPARAM)(combo?CBN_SELCHANGE:LBN_SELCHANGE)<<16)|(uint16_t)p->id,(LPARAM)h);InvalidateRect(h,0,1);}return 0;}
 }
 if(p->cls==&builtin[4]){if(m==SBM_SETPOS){int old=(int)p->extra[2];p->extra[2]=(intptr_t)w;InvalidateRect(h,0,1);return old;}if(m==SBM_GETPOS)return p->extra[2];if(m==SBM_SETRANGE||m==SBM_SETRANGEREDRAW){p->extra[0]=(intptr_t)w;p->extra[1]=(intptr_t)l;InvalidateRect(h,0,1);return 0;}}
if(p->cls==&builtin[1]&&(m==BM_CLICK||m==WM_LBUTTONUP)&&p->parent){unsigned bt=p->style&15u;if(bt==BS_AUTOCHECKBOX)p->extra[0]=!p->extra[0];else if(bt==BS_AUTO3STATE)p->extra[0]=(p->extra[0]+1)%3;else if(bt==BS_AUTORADIOBUTTON){for(int j=0;j<WMAX;j++)if(wins[j].used&&wins[j].parent==p->parent&&(wins[j].style&15u)==bt)wins[j].extra[0]=0;p->extra[0]=1;}InvalidateRect(h,0,1);post(p->parent,WM_COMMAND,(WPARAM)(uint16_t)p->id,(LPARAM)h);return 0;}
 if(m==WM_ERASEBKGND)return 1;return 0;
}
static WCLASS *builtin_class(const WCHAR*n){static const WCHAR a[]={'S','T','A','T','I','C',0},b[]={'B','U','T','T','O','N',0},c[]={'E','D','I','T',0},d[]={'L','I','S','T','B','O','X',0},e[]={'S','C','R','O','L','L','B','A','R',0},f[]={'C','O','M','B','O','B','O','X',0};const WCHAR*names[6]={a,b,c,d,e,f};for(int i=0;i<6;i++)if(wcmp(n,names[i])==0){if(!builtin[i].used){builtin[i].used=1;builtin[i].proc=builtin_proc;mcpy(builtin[i].name,names[i],(wlen(names[i])+1)*2);}return &builtin[i];}return 0;}
static LRESULT CALLBACK defproc(void*h,UINT m,WPARAM w,LPARAM l){(void)w;(void)l;if(m==WM_NCCREATE)return 1;if(m==WM_NCHITTEST)return HTCLIENT;if(m==WM_CLOSE){DestroyWindow(h);return 0;}if(m==WM_ERASEBKGND)return 1;return 0;}
API BOOL InvalidateRect(void*,const RECT*,BOOL);
API LRESULT SendMessageW(void*,UINT,WPARAM,LPARAM);
API BOOL RegisterClassW(const WNDCLASSW*c){if(!c||!c->lpszClassName||!c->lpfnWndProc)return 0;for(int i=0;i<CMAX;i++)if(classes[i].used&&wcmp(classes[i].name,c->lpszClassName)==0)return 0;for(int i=0;i<CMAX;i++)if(!classes[i].used){WCLASS*p=&classes[i];mset(p,0,sizeof(*p));p->used=1;p->proc=c->lpfnWndProc;p->style=c->style;p->inst=c->hInstance;p->bg=c->hbrBackground;size_t n=wlen(c->lpszClassName);if(n>63)n=63;mcpy(p->name,c->lpszClassName,n*2);p->name[n]=0;return i+1;}return 0;}
API unsigned short RegisterClassExW(const WNDCLASSEXW*c){if(!c||c->cbSize<sizeof(*c))return 0;WNDCLASSW w={c->style,c->lpfnWndProc,c->cbClsExtra,c->cbWndExtra,c->hInstance,c->hIcon,c->hCursor,c->hbrBackground,c->lpszMenuName,c->lpszClassName};return (unsigned short)RegisterClassW(&w);}
API BOOL UnregisterClassW(const WCHAR*n,void*i){(void)i;for(int k=0;k<CMAX;k++)if(classes[k].used&&wcmp(classes[k].name,n)==0){for(int j=0;j<WMAX;j++)if(wins[j].used&&wins[j].cls==&classes[k])return 0;classes[k].used=0;return 1;}return 0;}
API BOOL GetClassInfoW(void*i,const WCHAR*n,WNDCLASSW*out){(void)i;if(!n||!out)return 0;for(int k=0;k<CMAX;k++)if(classes[k].used&&wcmp(classes[k].name,n)==0){mset(out,0,sizeof(*out));out->style=classes[k].style;out->lpfnWndProc=classes[k].proc;out->hInstance=classes[k].inst;out->hbrBackground=classes[k].bg;out->lpszClassName=classes[k].name;return 1;}return 0;}
API BOOL GetClassInfoExW(void*i,const WCHAR*n,WNDCLASSEXW*out){(void)i;if(!out)return 0;WNDCLASSW c;if(!GetClassInfoW(i,n,&c))return 0;out->cbSize=sizeof(*out);out->style=c.style;out->lpfnWndProc=c.lpfnWndProc;out->cbClsExtra=c.cbClsExtra;out->cbWndExtra=c.cbWndExtra;out->hInstance=c.hInstance;out->hbrBackground=c.hbrBackground;out->lpszClassName=c.lpszClassName;return 1;}
API void *CreateWindowExW(DWORD ex,const WCHAR*cn,const WCHAR*title,DWORD style,int x,int y,int w,int h,void*parent,void*menu,void*inst,void*param){(void)param;if(!fb_init())return 0;WCLASS*cl=0;for(int k=0;k<CMAX;k++)if(classes[k].used&&wcmp(classes[k].name,cn)==0){cl=&classes[k];break;}if(!cl)cl=builtin_class(cn);if(!cl)return 0;int i=-1;for(int k=0;k<WMAX;k++)if(!wins[k].used){i=k;break;}if(i<0)return 0;WINDOW*p=&wins[i];mset(p,0,sizeof(*p));p->used=p->enabled=1;p->style=style;p->exstyle=ex;p->x=x==CW_USEDEFAULT?(int)fw/4:x;p->y=y==CW_USEDEFAULT?(int)fh/4:y;p->w=w==CW_USEDEFAULT?(int)fw/2:w;p->h=h==CW_USEDEFAULT?(int)fh/2:h;if(!(style&WS_CHILD)){if(p->w<80)p->w=80;if(p->h<60)p->h=60;}p->parent=parent;p->menu=menu;p->inst=inst;p->cls=cl;p->proc=cl->proc;if(cl==&builtin[3]||cl==&builtin[5]){mset(&listdata[i],0,sizeof(listdata[i]));listdata[i].sel=-1;}p->visible=(style&WS_VISIBLE)!=0;p->id=(int)(uintptr_t)menu;size_t n=wlen(title);if(n>127)n=127;if(title)mcpy(p->title,title,n*2);p->title[n]=0;zfront(i);CREATESTRUCTW cs={param,inst,menu,parent,p->h,p->w,p->y,p->x,(LONG)style,title,cn,ex};if(!p->proc(wh(i),WM_NCCREATE,0,(LPARAM)&cs)){p->used=0;return 0;}if(p->proc(wh(i),WM_CREATE,0,(LPARAM)&cs)==-1){p->used=0;return 0;}if(p->visible){if(!(style&WS_CHILD)){active=focus=i;}else if(focus<0)focus=i;draw_window(i);post(wh(i),WM_SHOWWINDOW,1,0);post(wh(i),WM_PAINT,0,0);}return wh(i);}
static void clipboard_owner_destroyed(void*h);
API BOOL DestroyWindow(void*h){int i=wi(h);if(i<0)return 0;WINDOW*w=&wins[i];for(int j=0;j<WMAX;j++)if(wins[j].used&&wins[j].parent==h)DestroyWindow(wh(j));clipboard_owner_destroyed(h);w->proc(h,2,0,0);w->proc(h,130,0,0);w->used=0;w->visible=0;if(focus==i)focus=-1;if(active==i)active=-1;if(capture==i)capture=-1;if(drag==i)drag=-1;paint_all();return 1;}
API BOOL ShowWindow(void*h,int cmd){int i=wi(h);if(i<0)return 0;int old=wins[i].visible;if(cmd==SW_HIDE)wins[i].visible=0;else wins[i].visible=1;if(cmd==SW_SHOWMAXIMIZED){wins[i].x=0;wins[i].y=0;wins[i].w=fw;wins[i].h=fh;}if(wins[i].visible){if(!(wins[i].style&WS_CHILD)){active=focus=i;}zfront(i);}wins[i].proc(h,WM_SHOWWINDOW,wins[i].visible,0);paint_all();return old;}
API BOOL IsWindow(void*h){return wi(h)>=-2;}
API BOOL IsWindowVisible(void*h){int i=wi(h);return i==-2||(i>=0&&wins[i].visible);}
API BOOL IsWindowEnabled(void*h){int i=wi(h);return i==-2||(i>=0&&wins[i].enabled);}
API BOOL EnableWindow(void*h,BOOL e){int i=wi(h);if(i<0)return 0;int old=wins[i].enabled;wins[i].enabled=!!e;if(old!=!!e)wins[i].proc(h,WM_ENABLE,e,0);return old;}
API BOOL SetWindowTextW(void*h,const WCHAR*s){int i=wi(h);if(i<0||!s)return 0;size_t n=wlen(s);if(n>127)n=127;mcpy(wins[i].title,s,n*2);wins[i].title[n]=0;InvalidateRect(h,0,1);return 1;}
API int GetWindowTextW(void*h,WCHAR*out,int cap){int i=wi(h);if(i<0||!out||cap<=0)return 0;int n=(int)wlen(wins[i].title);if(n>=cap)n=cap-1;mcpy(out,wins[i].title,n*2);out[n]=0;return n;}
API int GetWindowTextLengthW(void*h){int i=wi(h);return i<0?0:(int)wlen(wins[i].title);}
API BOOL GetWindowRect(void*h,RECT*r){int i=wi(h);if(i==-2&&r){if(!fb_init())return 0;*r=(RECT){0,0,(LONG)fw,(LONG)fh};return 1;}if(i<0||!r)return 0;int x,y;abspos(i,&x,&y);*r=(RECT){x,y,x+wins[i].w,y+wins[i].h};return 1;}
API BOOL GetClientRect(void*h,RECT*r){int i=wi(h);if(i==-2&&r){if(!fb_init())return 0;*r=(RECT){0,0,(LONG)fw,(LONG)fh};return 1;}if(i<0||!r)return 0;int top=(wins[i].style&WS_CHILD)?0:28;*r=(RECT){0,0,wins[i].w,wins[i].h-top};return 1;}
API BOOL ClientToScreen(void*h,POINT*p){int i=wi(h);if(i==-2)return p!=0;if(i<0||!p)return 0;int x,y;abspos(i,&x,&y);p->x+=x;p->y+=y+((wins[i].style&WS_CHILD)?0:28);return 1;}
API BOOL ScreenToClient(void*h,POINT*p){int i=wi(h);if(i==-2)return p!=0;if(i<0||!p)return 0;int x,y;abspos(i,&x,&y);p->x-=x;p->y-=y+((wins[i].style&WS_CHILD)?0:28);return 1;}
API void *SetFocus(void*h){int i=wi(h),old=focus;if(i<0)return old<0?0:wh(old);if(old>=0)post(wh(old),WM_KILLFOCUS,0,0);focus=i;post(h,WM_SETFOCUS,0,0);return old<0?0:wh(old);}
API void *GetFocus(void){return focus<0?0:wh(focus);}
API void *SetCapture(void*h){int i=wi(h),old=capture;if(i<0)return old<0?0:wh(old);capture=i;return old<0?0:wh(old);}
API BOOL ReleaseCapture(void){capture=-1;return 1;}
API void *GetCapture(void){return capture<0?0:wh(capture);}

API void *SetActiveWindow(void*h){int i=wi(h),old=active;if(i<0)return old<0?0:wh(old);active=i;zfront(i);paint_all();return old<0?0:wh(old);}
API void *GetActiveWindow(void){return active<0?0:wh(active);}
API BOOL SetForegroundWindow(void*h){SetActiveWindow(h);return wi(h)>=0;}
API void *GetForegroundWindow(void){return GetActiveWindow();}
API BOOL InvalidateRect(void*h,const RECT*r,BOOL erase){(void)r;(void)erase;int i=wi(h);if(i<0)return 0;wins[i].invalid=1;post(h,WM_PAINT,0,0);return 1;}
API BOOL UpdateWindow(void*h){int i=wi(h);if(i<0)return 0;if(wins[i].invalid){wins[i].proc(h,WM_PAINT,0,0);draw_window(i);}return 1;}
API BOOL SetWindowPos(void*h,void*after,int x,int y,int w,int he,UINT flags){(void)after;int i=wi(h);if(i<0)return 0;WINDOW*p=&wins[i];if(!(flags&SWP_NOMOVE)){p->x=x;p->y=y;}if(!(flags&SWP_NOSIZE)){p->w=w;p->h=he;}if(flags&SWP_SHOWWINDOW)p->visible=1;if(flags&SWP_HIDEWINDOW)p->visible=0;paint_all();post(h,WM_MOVE,0,0);post(h,WM_SIZE,0,((LPARAM)(uint16_t)p->h<<16)|(uint16_t)p->w);return 1;}
API LONG SetWindowLongW(void*h,int idx,LONG v){int i=wi(h);if(i<0)return 0;WINDOW*p=&wins[i];if(idx==GWL_STYLE){LONG o=p->style;p->style=v;return o;}if(idx==GWLP_USERDATA){LONG o=p->userdata;p->userdata=v;return o;}if(idx==GWLP_ID){LONG o=p->id;p->id=v;return o;}if(idx==GWLP_WNDPROC){uintptr_t o=(uintptr_t)p->proc;p->proc=(WNDPROC)(uintptr_t)v;return (LONG)o;}if(idx<=-1&&idx>=-8){LONG o=p->extra[-idx-1];p->extra[-idx-1]=v;return o;}return 0;}
API LONG GetWindowLongW(void*h,int idx){int i=wi(h);if(i<0)return 0;WINDOW*p=&wins[i];if(idx==GWL_STYLE)return p->style;if(idx==GWLP_USERDATA)return p->userdata;if(idx==GWLP_ID)return p->id;if(idx==GWLP_WNDPROC)return (LONG)(uintptr_t)p->proc;if(idx<=-1&&idx>=-8)return p->extra[-idx-1];return 0;}
API void *GetWindow(void*h,UINT cmd){int i=wi(h);if(i==-2&&cmd==5){for(int k=zcount-1;k>=0;k--){int j=zorder[k];if(wins[j].used&&!(wins[j].style&WS_CHILD))return wh(j);}return 0;}if(i<0)return 0;if(cmd==5){for(int j=0;j<WMAX;j++)if(wins[j].used&&wins[j].parent==h)return wh(j);}int pos=-1;for(int k=0;k<zcount;k++)if(zorder[k]==i)pos=k;if(cmd==0&&zcount)return wh(zorder[0]);if(cmd==2&&pos>=0&&pos+1<zcount)return wh(zorder[pos+1]);return 0;}
API void *GetParent(void*h){int i=wi(h);return i<0?0:wins[i].parent;}
API void *GetDlgItem(void*h,int id){for(int i=0;i<WMAX;i++)if(wins[i].used&&wins[i].parent==h&&wins[i].id==id)return wh(i);return 0;}
API void *FindWindowExW(void*parent,void*after,const WCHAR*cn,const WCHAR*title){int start=0;if(after){int i=wi(after);if(i>=0)start=i+1;}int desktop=wi(parent)==-2;for(int i=start;i<WMAX;i++)if(wins[i].used&&(desktop?!(wins[i].style&WS_CHILD):wins[i].parent==parent)&&(!cn||wcmp(wins[i].cls->name,cn)==0)&&(!title||wcmp(wins[i].title,title)==0))return wh(i);return 0;}
API BOOL IsChild(void*p,void*h){int i=wi(h);while(i>=0&&wins[i].parent){if(wins[i].parent==p)return 1;i=wi(wins[i].parent);}return 0;}
API BOOL SetDlgItemTextW(void*h,int id,const WCHAR*s){void*c=GetDlgItem(h,id);return c?SetWindowTextW(c,s):0;}
API int GetDlgItemTextW(void*h,int id,WCHAR*out,int cap){void*c=GetDlgItem(h,id);return c?GetWindowTextW(c,out,cap):0;}
API BOOL CheckDlgButton(void*h,int id,UINT check){void*c=GetDlgItem(h,id);if(!c)return 0;SendMessageW(c,BM_SETCHECK,check,0);return 1;}
/* EndDialog is implemented with the dialog-template manager below. */
API LRESULT SendMessageW(void*h,UINT m,WPARAM w,LPARAM l){int i=wi(h);if(i<0)return 0;return wins[i].proc(h,m,w,l);}
API LRESULT DefWindowProcW(void*h,UINT m,WPARAM w,LPARAM l){return defproc(h,m,w,l);}
API BOOL PostMessageW(void*h,UINT m,WPARAM w,LPARAM l){return wi(h)>=0?post(h,m,w,l):0;}
API void PostQuitMessage(int code){quit=1;quitcode=code;post(0,WM_QUIT,code,0);}
API BOOL PeekMessageW(MSG*out,void*h,UINT min,UINT max,UINT remove){poll_input();if(!out||qhead==qtail)return 0;for(unsigned n=qhead;n!=qtail;n=(n+1)&(QMAX-1)){MSG*m=&queue[n];if((!h||m->hwnd==h)&&(!min||m->message>=min)&&(!max||m->message<=max)){*out=*m;if(remove&PM_REMOVE){unsigned k=n;while(k!=qtail){unsigned next=(k+1)&(QMAX-1);queue[k]=queue[next];k=next;}qtail=(qtail-1)&(QMAX-1);}return 1;}}return 0;}
API int GetMessageW(MSG*out,void*h,UINT min,UINT max){if(!out)return -1;for(;;){if(PeekMessageW(out,h,min,max,PM_REMOVE))return out->message==WM_QUIT?0:1;if(quit){*out=(MSG){0,WM_QUIT,(WPARAM)quitcode,0,0,{0,0}};return 0;}sc(SYS_YIELD,0,0,0);}}
API LRESULT DispatchMessageW(const MSG*m){if(!m)return 0;if(m->message==WM_TIMER&&m->lParam){((void(CALLBACK*)(void*,UINT,uintptr_t,uint32_t))(uintptr_t)m->lParam)(m->hwnd,m->message,m->wParam,tick_now());return 0;}int i=wi(m->hwnd);if(i<0)return 0;if(m->message==WM_PAINT)draw_window(i);return wins[i].proc(m->hwnd,m->message,m->wParam,m->lParam);}
API void *BeginPaint(void*h,PAINTSTRUCT*p){int i=wi(h);if(i<0||!p)return 0;WINDOW*w=&wins[i];p->hwnd=h;p->hdc=GetDC(h);p->rcPaint=(RECT){0,0,w->w,w->h};p->erase=1;w->invalid=0;return p->hdc;}
API BOOL EndPaint(void*h,const PAINTSTRUCT*p){int i=wi(h);if(i<0||!p)return 0;return ReleaseDC(h,p->hdc)!=0;}
static int dc_index(void*h){if(h==(void*)&desktop_dc)return desktop_dc.used&&desktop_dc.magic==LUMEN_GDI_DC_MAGIC?-2:-1;uintptr_t v=(uintptr_t)h,base=(uintptr_t)&window_dcs[0];if(v<base||v>=base+sizeof(window_dcs)||((v-base)%sizeof(LUMEN_GDI_DC)))return -1;int i=(int)((v-base)/sizeof(LUMEN_GDI_DC));return wins[i].used&&window_dcs[i].used&&window_dcs[i].magic==LUMEN_GDI_DC_MAGIC?i:-1;}
API void *GetDC(void*h){int i=wi(h);if((h==0||i==-2)&&fb_init()){LUMEN_GDI_DC*d=&desktop_dc;mset(d,0,sizeof(*d));d->used=1;d->screen=1;d->w=fw;d->h=fh;d->pixels=fb;d->clip=(RECT){0,0,(LONG)fw,(LONG)fh};d->bk=0xffffff;d->bkmode=2;d->pen=d->brush=d->font=d->bitmap=-1;d->magic=LUMEN_GDI_DC_MAGIC;return d;}if(i<0||!fb_init())return 0;int x,y;abspos(i,&x,&y);LUMEN_GDI_DC*d=&window_dcs[i];mset(d,0,sizeof(*d));d->used=1;d->screen=1;d->w=wins[i].w;d->h=wins[i].h-((wins[i].style&WS_CHILD)?0:28);if(d->h<0)d->h=0;d->pixels=fb;d->ox=x;d->oy=y+((wins[i].style&WS_CHILD)?0:28);d->clip=(RECT){0,0,d->w,d->h};d->text=0;d->bk=0xffffff;d->bkmode=2;d->pen=d->brush=d->font=d->bitmap=-1;d->magic=LUMEN_GDI_DC_MAGIC;return d;}
API int ReleaseDC(void*h,void*dc){int i=wi(h);if((h==0||i==-2)&&dc_index(dc)==-2){desktop_dc.used=0;return 1;}if(i<0||dc_index(dc)!=i)return 0;window_dcs[i].used=0;return 1;}
API int FillRect(void*hdc,const RECT*r,void*brush){(void)brush;int i=dc_index(hdc);if(i<-2||!r)return 0;int x,y;abspos(i,&x,&y);if(i>=0&&!(wins[i].style&WS_CHILD))y+=28;rectfill(x+r->left,y+r->top,x+r->right,y+r->bottom,0x00f0f0f0);return 1;}
#define DT_CENTER 1
#define DT_RIGHT 2
#define DT_VCENTER 4
#define DT_WORDBREAK 0x10
#define DT_SINGLELINE 0x20
#define DT_CALCRECT 0x400
API int DrawTextW(void*hdc,const WCHAR*text,int count,RECT*r,UINT flags){int i=dc_index(hdc);if(i<-2||!text||!r)return 0;int x,y;abspos(i,&x,&y);if(i>=0&&!(wins[i].style&WS_CHILD))y+=28;int width=r->right-r->left,line=0,lines=1;for(int k=0;text[k]&&(count<0||k<count);k++){if(text[k]=='\n'&&(flags&DT_WORDBREAK)){line=0;lines++;continue;}if((flags&DT_WORDBREAK)&&line*8+8>width){line=0;lines++;}line++;}if(flags&DT_CALCRECT){r->bottom=r->top+lines*10;return lines*10;}int px0=x+r->left,py0=y+r->top;if(flags&DT_VCENTER)py0+=(r->bottom-r->top-lines*10)/2;int col=0,row=0;for(int k=0;text[k]&&(count<0||k<count);k++){if(text[k]=='\n'&&(flags&DT_WORDBREAK)){col=0;row++;continue;}if((flags&DT_WORDBREAK)&&col*8+8>width){col=0;row++;}int xx=px0+col*8;if(flags&DT_CENTER)xx=px0+(width-(col+1)*8)/2;else if(flags&DT_RIGHT)xx=px0+width-(col+1)*8;glyph(xx,py0+row*10,text[k],0,0x00f0f0f0);col++;}return lines*10;}
API char *CharNextA(const char*p){return p&&*p?(char*)p+1:(char*)p;}
API int GetSystemMetrics(int n){if(!fb_init())return 0;if(n==SM_CXSCREEN)return fw;if(n==SM_CYSCREEN)return fh;if(n==SM_CYCAPTION)return 27;if(n==SM_CXFRAME||n==SM_CYFRAME)return 4;return 0;}
API uint32_t GetSysColor(int n){switch(n){case COLOR_WINDOW:return 0x00f0f0f0;case COLOR_WINDOWTEXT:return 0;case COLOR_BTNFACE:return 0x00f0f0f0;case COLOR_BTNTEXT:return 0;case COLOR_HIGHLIGHT:return 0x00d77800;default:return 0x00f0f0f0;}}
API DWORD GetMessagePos(void){MOUSEINFO m={0};sc(SYS_MOUSE,(intptr_t)&m,0,0);return ((DWORD)(uint16_t)m.y<<16)|(uint16_t)m.x;}
API LRESULT CallWindowProcW(WNDPROC p,void*h,UINT m,WPARAM w,LPARAM l){return p?p(h,m,w,l):0;}

API BOOL SystemParametersInfoW(UINT a,UINT b,void*c,UINT d){(void)a;(void)b;(void)c;(void)d;return 0;}
API BOOL ExitWindowsEx(UINT a,DWORD b){(void)a;(void)b;return 0;}
API BOOL AllowSetForegroundWindow(DWORD p){(void)p;return 1;}

API BOOL SendMessageTimeoutW(void*h,UINT m,WPARAM w,LPARAM l,UINT f,UINT t,uintptr_t*r){(void)f;(void)t;if(!r||!wi(h))return 0;*r=SendMessageW(h,m,w,l);return 1;}

API BOOL GetCursorPos(POINT*p){if(!p)return 0;MOUSEINFO m={0};sc(SYS_MOUSE,(intptr_t)&m,0,0);p->x=m.x;p->y=m.y;return 1;}
API BOOL SetCursorPos(int x,int y){(void)x;(void)y;return 0;}
API BOOL IsWindowUnicode(void*h){return wi(h)>=0;}
API DWORD GetWindowThreadProcessId(void*h,DWORD*p){if(wi(h)<0)return 0;if(p)*p=(DWORD)sc(SYS_GETPID,0,0,0);return (DWORD)sc(SYS_GETTID,0,0,0);}
API intptr_t GetWindowLongPtrW(void*h,int idx){int i=wi(h);if(i<0)return 0;WINDOW*p=&wins[i];if(idx==GWL_STYLE)return p->style;if(idx==GWLP_USERDATA)return p->userdata;if(idx==GWLP_ID)return p->id;if(idx==GWLP_WNDPROC)return (intptr_t)p->proc;if(idx<=-1&&idx>=-8)return p->extra[-idx-1];return 0;}
API intptr_t SetWindowLongPtrW(void*h,int idx,intptr_t v){int i=wi(h);if(i<0)return 0;WINDOW*p=&wins[i];if(idx==GWL_STYLE){intptr_t o=p->style;p->style=(uint32_t)v;return o;}if(idx==GWLP_USERDATA){intptr_t o=p->userdata;p->userdata=v;return o;}if(idx==GWLP_ID){intptr_t o=p->id;p->id=(int)v;return o;}if(idx==GWLP_WNDPROC){intptr_t o=(intptr_t)p->proc;p->proc=(WNDPROC)(uintptr_t)v;return o;}if(idx<=-1&&idx>=-8){intptr_t o=p->extra[-idx-1];p->extra[-idx-1]=v;return o;}return 0;}
API int GetWindowTextLengthA(void*h){return GetWindowTextLengthW(h);}
API BOOL IsIconic(void*h){(void)h;return 0;}
API BOOL IsZoomed(void*h){int i=wi(h);return i>=0&&wins[i].w==(int)fw&&wins[i].h==(int)fh;}
API BOOL BringWindowToTop(void*h){SetActiveWindow(h);return wi(h)>=0;}
API void *GetDesktopWindow(void){return DESKTOP_HANDLE;}
API void *GetTopWindow(void*h){int desktop=wi(h)==-2;for(int k=zcount-1;k>=0;k--){int i=zorder[k];if(wins[i].used&&(desktop?!(wins[i].style&WS_CHILD):wins[i].parent==h))return wh(i);}return 0;}
API BOOL RedrawWindow(void*h,const RECT*r,void*region,UINT flags){(void)region;(void)flags;return InvalidateRect(h,r,1);}
API BOOL ValidateRect(void*h,const RECT*r){(void)r;int i=wi(h);if(i<0)return 0;wins[i].invalid=0;return 1;}
API BOOL GetUpdateRect(void*h,RECT*r,BOOL erase){(void)erase;int i=wi(h);if(i<0||!wins[i].invalid)return 0;if(r)GetClientRect(h,r);return 1;}
API BOOL AdjustWindowRect(RECT*r,DWORD s,BOOL menu){if(!r)return 0;if(s&WS_CAPTION){r->top-=28;r->left-=4;r->right+=4;r->bottom+=4;}else if(s&WS_BORDER){r->left--;r->top--;r->right++;r->bottom++;}(void)menu;return 1;}
API BOOL AdjustWindowRectEx(RECT*r,DWORD s,BOOL menu,DWORD ex){(void)ex;return AdjustWindowRect(r,s,menu);}
API BOOL CheckRadioButton(void*h,int first,int last,int check){int found=0;for(int id=first;id<=last;id++){void*c=GetDlgItem(h,id);if(c){SendMessageW(c,BM_SETCHECK,id==check?1:0,0);if(id==check)found=1;}}return found;}
API UINT IsDlgButtonChecked(void*h,int id){void*c=GetDlgItem(h,id);return c?(UINT)SendMessageW(c,BM_GETCHECK,0,0):0;}



API BOOL GetWindowTextA(void*h,char*out,int cap){int i=wi(h);if(i<0||!out||cap<=0)return 0;int n=(int)wlen(wins[i].title);if(n>=cap)n=cap-1;for(int k=0;k<n;k++)out[k]=(char)wins[i].title[k];out[n]=0;return n;}
API BOOL SetWindowTextA(void*h,const char*s){if(!s)return 0;WCHAR b[128];int n=0;while(s[n]&&n<127){b[n]=(uint8_t)s[n];n++;}b[n]=0;return SetWindowTextW(h,b);}
static LRESULT CALLBACK msgbox_proc(void*h,UINT m,WPARAM w,LPARAM l){if(m==WM_KEYDOWN&&w==27){msg_result=IDCANCEL;DestroyWindow(h);return 1;}if(m==WM_COMMAND){int id=(int)(w&0xffff);if(id==IDOK||id==IDCANCEL||id==IDYES||id==IDNO){msg_result=id;DestroyWindow(h);return 1;}}if(m==WM_CLOSE){msg_result=IDCANCEL;DestroyWindow(h);return 0;}return defproc(h,m,w,l);}
API BOOL TranslateMessage(const MSG*m){return m!=0;}
API int MessageBoxW(void*owner,const WCHAR*msg,const WCHAR*caption,UINT type){static const WCHAR cls[]={'L','u','m','e','n','M','s','g','B','o','x',0},fallback[]={'M','e','s','s','a','g','e',0},button[]={'B','U','T','T','O','N',0},stat[]={'S','T','A','T','I','C',0},ok[]={'O','K',0},cancel[]={'C','a','n','c','e','l',0},yes[]={'Y','e','s',0},no[]={'N','o',0};WNDCLASSW wc={0,msgbox_proc,0,0,0,0,0,0,0,cls};int found=0;for(int k=0;k<CMAX;k++)if(classes[k].used&&wcmp(classes[k].name,cls)==0)found=1;if(!found)RegisterClassW(&wc);int sw=(int)fw,sh=(int)fh,ww=sw<480?sw-24:420,hh=190;if(ww<220)ww=220;if(hh>sh-20)hh=sh-20;if(owner)EnableWindow(owner,0);msg_result=0;void*h=CreateWindowExW(0,cls,caption?caption:fallback,WS_OVERLAPPEDWINDOW|WS_VISIBLE,(sw-ww)/2,(sh-hh)/2,ww,hh,owner,0,0,0);if(!h){if(owner)EnableWindow(owner,1);return IDOK;}CreateWindowExW(0,stat,msg,WS_CHILD|WS_VISIBLE,16,44,ww-32,72,h,0,0,0);if((type&15)==MB_YESNO){void*yb=CreateWindowExW(0,button,yes,WS_CHILD|WS_VISIBLE|WS_TABSTOP,ww-170,hh-42,70,26,h,(void*)(uintptr_t)IDYES,0,0);CreateWindowExW(0,button,no,WS_CHILD|WS_VISIBLE|WS_TABSTOP,ww-90,hh-42,70,26,h,(void*)(uintptr_t)IDNO,0,0);SetFocus(yb);}else{void*ob=CreateWindowExW(0,button,ok,WS_CHILD|WS_VISIBLE|WS_TABSTOP,ww-170,hh-42,70,26,h,(void*)(uintptr_t)IDOK,0,0);if((type&15)==MB_OKCANCEL)CreateWindowExW(0,button,cancel,WS_CHILD|WS_VISIBLE|WS_TABSTOP,ww-90,hh-42,70,26,h,(void*)(uintptr_t)IDCANCEL,0,0);SetFocus(ob);}paint_all();MSG m;while(!msg_result&&GetMessageW(&m,0,0,0)>0){if(!IsDialogMessageW(h,&m))DispatchMessageW(&m);}if(owner)EnableWindow(owner,1);return msg_result?msg_result:IDCANCEL;}


/* ---- Phase 2 completion: resource dialogs, image resources, menus, clipboard and timers. ---- */
#define RT_BITMAP 2
#define RT_DIALOG 5
#define DS_SETFONT 0x40u
#define WS_POPUP 0x80000000u
#define WS_SYSMENU 0x00080000u
#define WS_MINIMIZEBOX 0x00020000u
#define WS_MAXIMIZEBOX 0x00010000u
#define TPM_RETURNCMD 0x0100u
#define MF_SEPARATOR 0x0800u
#define MF_GRAYED 1u
#define MF_DISABLED 2u
#define MF_CHECKED 8u
#define MF_STRING 0u
#define WM_INITDIALOG 0x0110
#define WM_NEXTDLGCTL 0x0028
#define WM_SYSCOMMAND 0x0112
#define SC_CLOSE 0xF060
#define SC_MINIMIZE 0xF020
#define SC_MAXIMIZE 0xF030
#define SC_RESTORE 0xF120
typedef struct { uint32_t characteristics,time,major,minor,named,ids; } RESDIR;
typedef struct { uint32_t name,offset; } RESENTRY;
typedef struct { uint32_t rva,size,codepage,reserved; } RESDATA;
static int res_id_eq(const uint8_t*root,uint32_t rootsz,uint32_t key,const void*want){
 if(key&0x80000000u){uint32_t off=key&0x7fffffffu;if(!want||(uintptr_t)want<0x10000u||off>rootsz||rootsz-off<2)return 0;uint16_t n=*(const uint16_t*)(root+off);if((uint64_t)off+2u+(uint64_t)n*2u>rootsz)return 0;const WCHAR*a=(const WCHAR*)(root+off+2),*b=want;for(uint16_t i=0;i<n;i++)if(!b[i]||a[i]!=b[i])return 0;return b[n]==0;}
 return (uintptr_t)want<0x10000u&&(uint16_t)key==(uint16_t)(uintptr_t)want;
}
static const RESENTRY *res_entries(const uint8_t*root,uint32_t rootsz,uint32_t off,uint32_t*count){
 if(off>rootsz||rootsz-off<sizeof(RESDIR))return 0;const RESDIR*d=(const RESDIR*)(root+off);uint32_t n=(uint32_t)d->named+d->ids;if(n>4096||(uint64_t)off+sizeof(*d)+(uint64_t)n*sizeof(RESENTRY)>rootsz)return 0;*count=n;return (const RESENTRY*)(root+off+sizeof(*d));
}
static void *resource_find(void *module,const void *type,const void *name,uint16_t lang,uint32_t *outsz){
 if(!module)return 0;const uint8_t*b=module;if(*(const uint16_t*)b!=0x5a4d)return 0;uint32_t pe=*(const uint32_t*)(b+0x3c);if(pe>0x100000||*(const uint32_t*)(b+pe)!=0x00004550)return 0;
 const uint8_t*co=b+pe+4;uint16_t osz=*(const uint16_t*)(co+16);const uint8_t*op=co+20;if(osz<120)return 0;uint16_t magic=*(const uint16_t*)op;uint32_t dd=magic==0x20b?112:magic==0x10b?96:0;if(!dd||osz<dd+24)return 0;
 uint32_t image=*(const uint32_t*)(op+56),rr=*(const uint32_t*)(op+dd+16),rs=*(const uint32_t*)(op+dd+20);if(!image||!rr||!rs||rr>=image||rs>image-rr||rs>16u*1024u*1024u)return 0;
 const uint8_t*root=b+rr;uint32_t total=0;const RESENTRY*e=res_entries(root,rs,0,&total);if(!e)return 0;uint32_t off=0;
 for(uint32_t i=0;i<total;i++)if(res_id_eq(root,rs,e[i].name,type)){off=e[i].offset;break;}if(!off||!(off&0x80000000u))return 0;
 uint32_t sub=off&0x7fffffffu;e=res_entries(root,rs,sub,&total);if(!e)return 0;off=0;for(uint32_t i=0;i<total;i++)if(res_id_eq(root,rs,e[i].name,name)){off=e[i].offset;break;}if(!off||!(off&0x80000000u))return 0;
 sub=off&0x7fffffffu;e=res_entries(root,rs,sub,&total);if(!e||!total)return 0;off=0;
 for(uint32_t i=0;i<total;i++){uint32_t id=e[i].name;if(!(id&0x80000000u)&&((uint16_t)id==lang||(uint16_t)id==0)){off=e[i].offset;if((uint16_t)id==lang)break;}}
 if(!off)off=e[0].offset;if(off&0x80000000u)return 0;off&=0x7fffffffu;if(off>rs||rs-off<sizeof(RESDATA))return 0;
 const RESDATA*rd=(const RESDATA*)(root+off);if(rd->rva>=image||rd->size>image-rd->rva)return 0;if(outsz)*outsz=rd->size;return (void*)(b+rd->rva);
}
API int LoadStringW(void*inst,UINT id,WCHAR*out,int cap){if(!out||cap<=0)return 0;uint32_t size=0;const uint8_t*raw=resource_find(inst,(void*)(uintptr_t)6,(void*)(uintptr_t)((id>>4)+1),0,&size);if(!raw)return 0;const WCHAR*p=(const WCHAR*)raw;uint32_t left=size;for(unsigned i=0;i<(id&15u);i++){if(left<2)return 0;uint16_t n=*p++;if(2u+(uint32_t)n*2u>left)return 0;p+=n;left-=2u+(uint32_t)n*2u;}if(left<2)return 0;uint16_t n=*p++;left-=2;if((uint32_t)n*2u>left)return 0;int copy=n<cap-1?n:cap-1;for(int k=0;k<copy;k++)out[k]=p[k];out[copy]=0;return copy;}\nstatic uint32_t tick_now(void){return (uint32_t)sc(SYS_TICKS,0,0,0);}
typedef struct {int used;void*hwnd;uintptr_t id;uint32_t period,next;void*proc;} LUMEN_TIMER;
static LUMEN_TIMER timers[32];
static void timer_poll(void){uint32_t now=tick_now();for(int i=0;i<32;i++){LUMEN_TIMER*t=&timers[i];if(!t->used)continue;if((int32_t)(now-t->next)>=0){t->next=now+t->period;post(t->hwnd,WM_TIMER,t->id,(LPARAM)t->proc);}}}
API uintptr_t SetTimer(void*h,uintptr_t id,UINT ms,void*proc){if(h&&wi(h)<0)return 0;if(!ms)ms=1;if(!id)id=(uintptr_t)(tick_now()|1u);int slot=-1;for(int i=0;i<32;i++)if(timers[i].used&&timers[i].hwnd==h&&timers[i].id==id){slot=i;break;}if(slot<0)for(int i=0;i<32;i++)if(!timers[i].used){slot=i;break;}if(slot<0)return 0;timers[slot]=(LUMEN_TIMER){1,h,id,ms,tick_now()+ms,proc};return id;}
API BOOL KillTimer(void*h,uintptr_t id){for(int i=0;i<32;i++)if(timers[i].used&&timers[i].hwnd==h&&timers[i].id==id){timers[i].used=0;return 1;}return 0;}
typedef struct {int used,owner,n;struct {UINT flags;uintptr_t id;WCHAR text[96];int enabled;} item[32];} LUMEN_MENU;
static LUMEN_MENU menus[24];static void *system_menu_owner[WMAX];static uintptr_t menu_handle(int i){return (uintptr_t)0x33000001u+(uintptr_t)i;}
static int menu_index(void*h){uintptr_t v=(uintptr_t)h;if(v<0x33000001u||v>=0x33000001u+24)return -1;int i=(int)(v-0x33000001u);return menus[i].used?i:-1;}
API void *CreatePopupMenu(void){for(int i=0;i<24;i++)if(!menus[i].used){mset(&menus[i],0,sizeof(menus[i]));menus[i].used=1;return (void*)menu_handle(i);}return 0;}
API BOOL DestroyMenu(void*h){int i=menu_index(h);if(i<0)return 0;menus[i].used=0;return 1;}
API int GetMenuItemCount(void*h){int i=menu_index(h);return i<0?-1:menus[i].n;}
API BOOL AppendMenuW(void*h,UINT flags,uintptr_t id,const WCHAR*t){int i=menu_index(h);if(i<0||menus[i].n>=32)return 0;int n=menus[i].n++;menus[i].item[n].flags=flags;menus[i].item[n].id=id;menus[i].item[n].enabled=!(flags&(MF_DISABLED|MF_GRAYED));if(t){size_t z=wlen(t);if(z>95)z=95;mcpy(menus[i].item[n].text,t,z*2);menus[i].item[n].text[z]=0;}return 1;}
API BOOL RemoveMenu(void*h,UINT pos,UINT flags){int i=menu_index(h);if(i<0)return 0;int k=-1;for(int n=0;n<menus[i].n;n++)if((flags&0x400u)?menus[i].item[n].id==pos:n==(int)pos){k=n;break;}if(k<0)return 0;for(;k<menus[i].n-1;k++)menus[i].item[k]=menus[i].item[k+1];menus[i].n--;return 1;}
API BOOL EnableMenuItem(void*h,UINT id,UINT flags){int i=menu_index(h);if(i<0)return 0;for(int n=0;n<menus[i].n;n++)if((flags&0x400u)?menus[i].item[n].id==id:n==(int)id){int old=menus[i].item[n].enabled;menus[i].item[n].enabled=!(flags&(MF_DISABLED|MF_GRAYED));return old?0:1;}return 0xffffffffu;}
API void *GetSystemMenu(void*h,BOOL revert){int wi0=wi(h);if(wi0<0)return 0;if(revert&&system_menu_owner[wi0]){DestroyMenu(system_menu_owner[wi0]);system_menu_owner[wi0]=0;}if(!system_menu_owner[wi0]){void*m=CreatePopupMenu();if(!m)return 0;int mi=menu_index(m);if(mi>=0)menus[mi].owner=wi0;system_menu_owner[wi0]=m;AppendMenuW(m,MF_STRING,SC_RESTORE,(const WCHAR[]){'R','e','s','t','o','r','e',0});AppendMenuW(m,MF_STRING,SC_MINIMIZE,(const WCHAR[]){'M','i','n','i','m','i','z','e',0});AppendMenuW(m,MF_STRING,SC_MAXIMIZE,(const WCHAR[]){'M','a','x','i','m','i','z','e',0});AppendMenuW(m,MF_SEPARATOR,0,0);AppendMenuW(m,MF_STRING,SC_CLOSE,(const WCHAR[]){'C','l','o','s','e',0});}return system_menu_owner[wi0];}
API BOOL GetMenuStringW(void*h,UINT id,WCHAR*out,int cap,UINT flags){int i=menu_index(h);if(i<0||!out||cap<=0)return 0;for(int n=0;n<menus[i].n;n++)if((flags&0x400u)?menus[i].item[n].id==id:n==(int)id){int k=0;while(k<cap-1&&menus[i].item[n].text[k]){out[k]=menus[i].item[n].text[k];k++;}out[k]=0;return k;}out[0]=0;return 0;}
API BOOL TrackPopupMenu(void*h,UINT flags,int x,int y,int reserved,void*owner,const RECT*exclude){(void)reserved;(void)exclude;int i=menu_index(h);if(i<0)return 0;int width=180,row=22,height=menus[i].n*row+4;if(height>fh)height=fh;rectfill(x,y,x+width,y+height,0x00ffffff);rectfill(x,y,x+width,y+1,0x00404040);for(int n=0;n<menus[i].n;n++){int yy=y+2+n*row;if(menus[i].item[n].flags&MF_SEPARATOR)rectfill(x+4,yy+10,x+width-4,yy+11,0x00808080);else{textdraw(x+9,yy+7,menus[i].item[n].text,menus[i].item[n].enabled?0:0x00808080,0xffffff);}}MOUSEINFO m={0};int chosen=-1;for(unsigned spins=0;spins<5000;spins++){sc(SYS_MOUSE,(intptr_t)&m,0,0);if(m.buttons&1){if(m.x>=x&&m.x<x+width&&m.y>=y&&m.y<y+height){int n=(m.y-y-2)/row;if(n>=0&&n<menus[i].n&&menus[i].item[n].enabled&&!(menus[i].item[n].flags&MF_SEPARATOR))chosen=n;}break;}if(sc(SYS_POLLKEY,0,0,0)==27)break;sc(SYS_YIELD,0,0,0);}paint_all();if(chosen<0)return 0;uintptr_t cmd=menus[i].item[chosen].id;if(flags&TPM_RETURNCMD)return (BOOL)cmd;if(owner){PostMessageW(owner,(cmd>=0xF000u)?WM_SYSCOMMAND:WM_COMMAND,cmd,0);}else if(menus[i].owner>=0&&menus[i].owner<WMAX){PostMessageW(wh(menus[i].owner),(cmd>=0xF000u)?WM_SYSCOMMAND:WM_COMMAND,cmd,0);}return 1;}

#define CF_TEXT 1
#define CF_BITMAP 2
#define CF_METAFILEPICT 3
#define CF_SYLK 4
#define CF_DIF 5
#define CF_TIFF 6
#define CF_OEMTEXT 7
#define CF_DIB 8
#define CF_PALETTE 9
#define CF_PENDATA 10
#define CF_RIFF 11
#define CF_WAVE 12
#define CF_UNICODETEXT 13
#define CF_ENHMETAFILE 14
#define CF_HDROP 15
#define CF_LOCALE 16
#define CF_DIBV5 17
#define WM_DESTROYCLIPBOARD 0x0307
#define WM_DRAWCLIPBOARD 0x0308
#define WM_CHANGECBCHAIN 0x030D
#define WM_RENDERFORMAT 0x0305
#define WM_RENDERALLFORMATS 0x0306
#define CLIP_MAX 32
typedef struct {UINT fmt;HANDLE data;int used,owned;} CLIP_ITEM;
typedef struct {UINT id;WCHAR name[96];} CLIP_NAME;
static CLIP_ITEM clip_items[CLIP_MAX];static CLIP_NAME clip_names[32];static int clip_name_count;
static int clipboard_open,clipboard_changed;static void*clipboard_open_window,*clipboard_owner,*clipboard_viewer;static DWORD clipboard_seq=1;
static uintptr_t clip_proc(const char*n){intptr_t m=sc(SYS_LDR_LOAD,(intptr_t)"kernel32.dll",0,0);return m>0?(uintptr_t)sc(SYS_LDR_PROC,m,(intptr_t)n,0):0;}
static size_t clip_size(HANDLE h){uintptr_t p=clip_proc("GlobalSize");return p?((size_t(CALLBACK*)(HANDLE))p)(h):0;}
static void clip_free(HANDLE h){uintptr_t p=clip_proc("GlobalFree");if(p&&h)((HANDLE(CALLBACK*)(HANDLE))p)(h);}
static HANDLE clip_alloc(size_t n){uintptr_t p=clip_proc("GlobalAlloc");return p?((HANDLE(CALLBACK*)(DWORD,size_t))p)(0x42u,n?n:1):0;}
static int clip_hglobal_format(UINT f){return f==CF_TEXT||f==CF_OEMTEXT||f==CF_UNICODETEXT||f==CF_METAFILEPICT||f==CF_PENDATA||f==CF_DIB||f==CF_DIBV5||f==CF_SYLK||f==CF_DIF||f==CF_TIFF||f==CF_RIFF||f==CF_WAVE||f==CF_HDROP||f==CF_LOCALE||(f>=0x0200u&&f<=0x02ffu)||(f>=0xC000u);}
static int clip_slot(UINT fmt){for(int i=0;i<CLIP_MAX;i++)if(clip_items[i].used&&clip_items[i].fmt==fmt)return i;return -1;}
static void clip_release_all(void){for(int i=0;i<CLIP_MAX;i++)if(clip_items[i].used){if(clip_items[i].owned&&clip_hglobal_format(clip_items[i].fmt)&&clip_items[i].data)clip_free(clip_items[i].data);mset(&clip_items[i],0,sizeof(clip_items[i]));}}
static void clipboard_owner_destroyed(void*h){if(h!=clipboard_owner)return;int delayed=0;for(int q=0;q<CLIP_MAX;q++)if(clip_items[q].used&&!clip_items[q].data)delayed=1;if(delayed&&wi(h)>=0)SendMessageW(h,WM_RENDERALLFORMATS,0,0);for(int q=0;q<CLIP_MAX;q++)if(clip_items[q].used&&!clip_items[q].data)mset(&clip_items[q],0,sizeof(clip_items[q]));clipboard_owner=0;}
API BOOL OpenClipboard(void*h){if(clipboard_open)return 0;if(h&&wi(h)<0)return 0;clipboard_open=1;clipboard_open_window=h;return 1;}
API BOOL EmptyClipboard(void){if(!clipboard_open)return 0;if(clipboard_owner&&wi(clipboard_owner)>=0)PostMessageW(clipboard_owner,WM_DESTROYCLIPBOARD,0,0);clip_release_all();clipboard_owner=clipboard_open_window;clipboard_seq++;clipboard_changed=1;return 1;}
API HANDLE SetClipboardData(UINT fmt,HANDLE data){if(!clipboard_open||fmt<1||(!clip_hglobal_format(fmt)&&fmt>0xFFFFu))return 0;
 if(data&&(fmt==CF_TEXT||fmt==CF_OEMTEXT||fmt==CF_UNICODETEXT)){size_t z=clip_size(data);if(!z||z>4u*1024u*1024u)return 0;int terminated=0;if(fmt==CF_UNICODETEXT){const WCHAR*p=data;for(size_t i=0;i+1<z;i+=2)if(!p[i]){terminated=1;break;}}else{const char*p=data;for(size_t i=0;i<z;i++)if(!p[i]){terminated=1;break;}}if(!terminated)return 0;}
 int i=clip_slot(fmt);if(i<0)for(i=0;i<CLIP_MAX&&clip_items[i].used;i++);if(i>=CLIP_MAX)return 0;if(clip_items[i].used&&clip_items[i].owned&&clip_hglobal_format(fmt)&&clip_items[i].data)clip_free(clip_items[i].data);clip_items[i]=(CLIP_ITEM){fmt,data,1,data!=0};clipboard_seq++;clipboard_changed=1;return data;}
API HANDLE GetClipboardData(UINT fmt){if(!clipboard_open)return 0;int i=clip_slot(fmt);if(i>=0){if(!clip_items[i].data&&clipboard_owner&&wi(clipboard_owner)>=0)SendMessageW(clipboard_owner,WM_RENDERFORMAT,fmt,0);i=clip_slot(fmt);return i>=0?clip_items[i].data:0;}
 if(fmt==CF_TEXT||fmt==CF_OEMTEXT||fmt==CF_UNICODETEXT){int src=clip_slot(fmt==CF_UNICODETEXT?CF_TEXT:CF_UNICODETEXT);if(src<0)src=clip_slot(fmt==CF_UNICODETEXT?CF_OEMTEXT:CF_UNICODETEXT);if(src>=0){HANDLE in=clip_items[src].data;size_t n=clip_size(in);if(n&&n<=4u*1024u*1024u){HANDLE out=clip_alloc(n*(fmt==CF_UNICODETEXT?2u:1u));if(!out)return 0;if(fmt==CF_UNICODETEXT){const char*a=in;WCHAR*b=out;size_t k=0;while(k<n&&a[k]){b[k]=(uint8_t)a[k];k++;}b[k]=0;}else{const WCHAR*a=in;char*b=out;size_t k=0,lim=n/2;while(k<lim&&a[k]){b[k]=(char)(a[k]<256?a[k]:'?');k++;}b[k]=0;}int j=-1;for(int q=0;q<CLIP_MAX;q++)if(!clip_items[q].used){j=q;break;}if(j>=0){clip_items[j]=(CLIP_ITEM){fmt,out,1,1};return out;}clip_free(out);}}}return 0;}
API BOOL IsClipboardFormatAvailable(UINT fmt){return clip_slot(fmt)>=0;}
API BOOL CloseClipboard(void){if(!clipboard_open)return 0;clipboard_open=0;clipboard_open_window=0;if(clipboard_changed&&clipboard_viewer&&wi(clipboard_viewer)>=0)PostMessageW(clipboard_viewer,WM_DRAWCLIPBOARD,0,0);clipboard_changed=0;return 1;}
API void *GetClipboardOwner(void){return clipboard_owner;}
API void *GetOpenClipboardWindow(void){return clipboard_open?clipboard_open_window:0;}
API DWORD GetClipboardSequenceNumber(void){return clipboard_seq;}
API int CountClipboardFormats(void){if(!clipboard_open)return 0;int n=0;for(int i=0;i<CLIP_MAX;i++)n+=clip_items[i].used;return n;}
API UINT EnumClipboardFormats(UINT prev){if(!clipboard_open)return 0;int after=prev==0;for(int i=0;i<CLIP_MAX;i++)if(clip_items[i].used){if(after)return clip_items[i].fmt;if(clip_items[i].fmt==prev)after=1;}return 0;}
API int GetPriorityClipboardFormat(const UINT*list,int count){if(!list||count<=0)return -1;for(int i=0;i<count;i++)if(clip_slot(list[i])>=0)return (int)list[i];return 0;}
static int wcmpi(const WCHAR*a,const WCHAR*b){while(*a&&*b){WCHAR x=*a++,y=*b++;if(x>='A'&&x<='Z')x+=32;if(y>='A'&&y<='Z')y+=32;if(x!=y)return x-y;}return *a-*b;}
API UINT RegisterClipboardFormatW(const WCHAR*name){if(!name||!*name)return 0;for(int i=0;i<clip_name_count;i++)if(wcmpi(clip_names[i].name,name)==0)return clip_names[i].id;if(clip_name_count>=32)return 0;UINT id=0xC000u+(UINT)clip_name_count;size_t n=wlen(name);if(n>95)n=95;mcpy(clip_names[clip_name_count].name,name,n*2);clip_names[clip_name_count].name[n]=0;clip_names[clip_name_count++].id=id;return id;}
API int GetClipboardFormatNameW(UINT fmt,WCHAR*out,int cap){if(!out||cap<=0)return 0;for(int i=0;i<clip_name_count;i++)if(clip_names[i].id==fmt){int n=(int)wlen(clip_names[i].name);if(n>=cap)n=cap-1;mcpy(out,clip_names[i].name,n*2);out[n]=0;return n;}out[0]=0;return 0;}
API void *SetClipboardViewer(void*h){void*old=clipboard_viewer;clipboard_viewer=h;return old;}
API UINT RegisterClipboardFormatA(const char*name){if(!name)return 0;WCHAR w[96];int i=0;while(name[i]&&i<95){w[i]=(uint8_t)name[i];i++;}w[i]=0;return RegisterClipboardFormatW(w);}
API int GetClipboardFormatNameA(UINT fmt,char*out,int cap){if(!out||cap<=0)return 0;WCHAR w[96];int n=GetClipboardFormatNameW(fmt,w,96);if(n>=cap)n=cap-1;for(int i=0;i<n;i++)out[i]=(char)w[i];out[n]=0;return n;}
API BOOL ChangeClipboardChain(void*h,void*next){if(clipboard_viewer==h){clipboard_viewer=next;return 1;}if(clipboard_viewer&&wi(clipboard_viewer)>=0)PostMessageW(clipboard_viewer,WM_CHANGECBCHAIN,(WPARAM)h,(LPARAM)next);return 1;}

/* PE resource-backed dialog and bitmap lookup. The module must be a mapped PE image. */

static int dlg_atom(const uint8_t**pp,const uint8_t*end,const WCHAR**str,uint16_t*ord){
 const uint8_t*p=*pp;if((uintptr_t)(end-p)<2)return 0;uint16_t c=*(const uint16_t*)p;p+=2;*str=0;*ord=0;
 if(!c){*pp=p;return 1;}if(c==0xffff){if((uintptr_t)(end-p)<2)return 0;*ord=*(const uint16_t*)p;p+=2;*pp=p;return 1;}
 const uint8_t*q=p-2;while((uintptr_t)(end-p)>=2&&*(const uint16_t*)p)p+=2;if((uintptr_t)(end-p)<2)return 0;*str=(const WCHAR*)q;*pp=p+2;return 1;
}
static int dlg_align4(const uint8_t**p,const uint8_t*end){uintptr_t v=(uintptr_t)*p,n=(v+3u)&~(uintptr_t)3u;if(n>(uintptr_t)end)return 0;*p=(const uint8_t*)n;return 1;}
typedef struct {void*hwnd;void*proc;intptr_t init;int modal,result,ended;} DLGCTX;
static DLGCTX dialogs[16];
static DLGCTX *dlgctx(void*h){for(int i=0;i<16;i++)if(dialogs[i].hwnd==h)return &dialogs[i];return 0;}
static LRESULT CALLBACK dialog_wndproc(void*h,UINT m,WPARAM w,LPARAM l){
 DLGCTX*d=dlgctx(h);if(m==WM_NCCREATE)return 1;
 if(m==WM_CLOSE&&d&&d->modal){d->result=IDCANCEL;d->ended=1;DestroyWindow(h);return 0;}
 if(m==WM_NCDESTROY&&d){d->hwnd=0;return d->proc?((LRESULT(CALLBACK*)(void*,UINT,WPARAM,LPARAM))d->proc)(h,m,w,l):0;}
 if(d&&d->proc)return ((LRESULT(CALLBACK*)(void*,UINT,WPARAM,LPARAM))d->proc)(h,m,w,l);
 return DefWindowProcW(h,m,w,l);
}
static int dialog_build(void*inst,const void*name,void*parent,void*proc,intptr_t init,int modal,const void*override_template,uint32_t override_bytes){
 uint32_t bytes=override_bytes;const uint8_t*raw=override_template?override_template:resource_find(inst,(void*)(uintptr_t)RT_DIALOG,name,0,&bytes);if(!raw)return 0;
 const uint8_t*end=raw+(bytes?bytes:65536u),*p=raw;int extended=0;DWORD style=0,ex=0;uint16_t count=0;int16_t x=0,y=0,cx=0,cy=0;const WCHAR*title=0,*atom=0;uint16_t ord=0;
 if((uintptr_t)(end-p)<4)return 0;extended=*(const uint16_t*)p==1&&*(const uint16_t*)(p+2)==0xffff;
 if(extended){if((uintptr_t)(end-p)<26)return 0;p+=4;uint32_t help=*(const uint32_t*)p;(void)help;p+=4;ex=*(const uint32_t*)p;p+=4;style=*(const uint32_t*)p;p+=4;count=*(const uint16_t*)p;p+=2;x=*(const int16_t*)p;p+=2;y=*(const int16_t*)p;p+=2;cx=*(const int16_t*)p;p+=2;cy=*(const int16_t*)p;p+=2;}
 else{if((uintptr_t)(end-p)<18)return 0;style=*(const uint32_t*)p;p+=4;ex=*(const uint32_t*)p;p+=4;count=*(const uint16_t*)p;p+=2;x=*(const int16_t*)p;p+=2;y=*(const int16_t*)p;p+=2;cx=*(const int16_t*)p;p+=2;cy=*(const int16_t*)p;p+=2;}
 if(count>128||!dlg_atom(&p,end,&atom,&ord)||!dlg_atom(&p,end,&atom,&ord)||!dlg_atom(&p,end,&title,&ord))return 0;
 if(style&DS_SETFONT){if(extended){if((uintptr_t)(end-p)<6)return 0;p+=6;}else{if((uintptr_t)(end-p)<2)return 0;p+=2;}if(!dlg_atom(&p,end,&atom,&ord))return 0;}
 static const WCHAR cls[]={'L','u','m','e','n','D','i','a','l','o','g',0};static int reg;if(!reg){WNDCLASSW wc={0,dialog_wndproc,0,0,0,0,0,0,0,cls};reg=RegisterClassW(&wc)!=0;}if(!reg)return 0;
 int ww=(int)cx*4,hh=(int)cy*8;if(ww<180)ww=180;if(hh<90)hh=90;if(ww>4096||hh>4096)return 0;
 DLGCTX*d=0;for(int i=0;i<16;i++)if(!dialogs[i].hwnd){d=&dialogs[i];break;}if(!d)return 0;*d=(DLGCTX){0,proc,init,modal,0,0};
 DWORD ws=WS_VISIBLE|WS_CAPTION|WS_SYSMENU;void*h=CreateWindowExW(ex,cls,title,ws,(int)x*4,(int)y*8,ww,hh,parent,0,inst,0);if(!h){mset(d,0,sizeof(*d));return 0;}d->hwnd=h;
 for(unsigned i=0;i<count;i++){
  if(!dlg_align4(&p,end)){DestroyWindow(h);return 0;}if((uintptr_t)(end-p)<(extended?24u:18u)){DestroyWindow(h);return 0;}
  DWORD istyle,iex;int16_t ix,iy,iw,ih;uint32_t id;
  if(extended){p+=4;iex=*(const uint32_t*)p;p+=4;istyle=*(const uint32_t*)p;p+=4;iy=*(const int16_t*)p;p+=2;ix=*(const int16_t*)p;p+=2;ih=*(const int16_t*)p;p+=2;iw=*(const int16_t*)p;p+=2;id=*(const uint32_t*)p;p+=4;}
  else{istyle=*(const uint32_t*)p;p+=4;iex=*(const uint32_t*)p;p+=4;ix=*(const int16_t*)p;p+=2;iy=*(const int16_t*)p;p+=2;iw=*(const int16_t*)p;p+=2;ih=*(const int16_t*)p;p+=2;id=*(const uint16_t*)p;p+=2;}
  const WCHAR*cn=0,*txt=0;uint16_t cno=0,txtord=0;if(!dlg_atom(&p,end,&cn,&cno)||!dlg_atom(&p,end,&txt,&txtord)||(uintptr_t)(end-p)<2){DestroyWindow(h);return 0;}
  uint16_t extra=*(const uint16_t*)p;p+=2;if((uintptr_t)(end-p)<extra){DestroyWindow(h);return 0;}const void*creation=p;p+=extra;
  const WCHAR*control=cn;static const WCHAR button[]={'B','U','T','T','O','N',0},edit[]={'E','D','I','T',0},stat[]={'S','T','A','T','I','C',0},list[]={'L','I','S','T','B','O','X',0},scroll[]={'S','C','R','O','L','L','B','A','R',0},combo[]={'C','O','M','B','O','B','O','X',0};
  if(!cn){switch(cno){case 0x80:control=button;break;case 0x81:control=edit;break;case 0x82:control=stat;break;case 0x83:control=list;break;case 0x84:control=scroll;break;case 0x85:control=combo;break;default:DestroyWindow(h);return 0;}}
  if(txtord)txt=0;
  void*child=CreateWindowExW(iex,control,txt,istyle|WS_CHILD|WS_VISIBLE,(int)ix*4,(int)iy*8,(int)iw*4,(int)ih*8,h,(void*)(uintptr_t)id,inst,(void*)creation);
  if(!child){DestroyWindow(h);return 0;}
 }
 if(proc)((LRESULT(CALLBACK*)(void*,UINT,WPARAM,LPARAM))proc)(h,WM_INITDIALOG,0,init);
 if(!modal)return (int)(uintptr_t)h;
 void*first=GetTopWindow(h);if(first)SetFocus(first);MSG m;
 while(d->hwnd&&GetMessageW(&m,0,0,0)>0){if(!IsDialogMessageW(h,&m))DispatchMessageW(&m);}
 int result=d->result;d->hwnd=0;if(parent)EnableWindow(parent,1);mset(d,0,sizeof(*d));return result;
}
API void *CreateDialogParamW(void*inst,const WCHAR*name,void*parent,void*proc,LPARAM init){return (void*)(uintptr_t)dialog_build(inst,name,parent,proc,init,0,0,0);}
API int DialogBoxParamW(void*inst,const WCHAR*name,void*parent,void*proc,LPARAM init){return dialog_build(inst,name,parent,proc,init,1,0,0);}
API void *CreateDialogIndirectParamW(void*inst,const void*templ,void*parent,void*proc,LPARAM init){return (void*)(uintptr_t)dialog_build(inst,0,parent,proc,init,0,templ,65536);}
API int DialogBoxIndirectParamW(void*inst,const void*templ,void*parent,void*proc,LPARAM init){return dialog_build(inst,0,parent,proc,init,1,templ,65536);}
API DWORD GetDialogBaseUnits(void){return 0x00100008u;}
API BOOL MapDialogRect(void*h,RECT*r){if(wi(h)<0||!r)return 0;r->left=r->left*4;r->right=r->right*4;r->top=r->top*8;r->bottom=r->bottom*8;return 1;}
API LRESULT SendDlgItemMessageW(void*h,int id,UINT m,WPARAM w,LPARAM l){void*c=GetDlgItem(h,id);return c?SendMessageW(c,m,w,l):0;}
API BOOL GetDlgItemInt(void*h,int id,BOOL*translated,BOOL sign){WCHAR b[128];int n=GetDlgItemTextW(h,id,b,128),i=0,neg=0;uint32_t v=0;if(i<n&&(b[i]=='-'||b[i]=='+')){neg=b[i]=='-';i++;}int ok=i<n;for(;i<n;i++){if(b[i]<'0'||b[i]>'9'){ok=0;break;}v=v*10u+(b[i]-'0');}if(translated)*translated=ok;if(!ok)return 0;if(neg&&sign)return (UINT)(-(int32_t)v);return v;}
API BOOL SetDlgItemInt(void*h,int id,UINT value,BOOL sign){WCHAR b[16];int n=0;uint32_t v=value;if(sign&&(int32_t)value<0){b[n++]='-';v=(uint32_t)(-(int32_t)value);}WCHAR t[12];int k=0;do{t[k++]=(WCHAR)('0'+v%10u);v/=10u;}while(v&&k<11);while(k)b[n++]=t[--k];b[n]=0;return SetDlgItemTextW(h,id,b);}
API BOOL EndDialog(void*h,int result){DLGCTX*d=dlgctx(h);if(!d||!d->modal)return 0;d->result=result;d->ended=1;DestroyWindow(h);d->hwnd=0;return 1;}

API void *GetNextDlgTabItem(void*h,void*cur,BOOL prev){int start=wi(cur),found=-1;for(int pass=0;pass<2&&found<0;pass++)for(int k=0;k<zcount;k++){int j=zorder[prev?zcount-1-k:k];if(!wins[j].used||wins[j].parent!=h||!wins[j].visible||!wins[j].enabled||!(wins[j].style&WS_TABSTOP))continue;if(pass==0&&(prev?j<start:j>start)){found=j;break;}if(pass==1)found=j;}return found<0?0:wh(found);}
API void *GetNextDlgGroupItem(void*h,void*cur,BOOL prev){int start=wi(cur),found=-1;for(int pass=0;pass<2&&found<0;pass++)for(int k=0;k<zcount;k++){int j=zorder[prev?zcount-1-k:k];if(!wins[j].used||wins[j].parent!=h||!wins[j].visible||!wins[j].enabled)continue;if(pass==0&&(prev?j<start:j>start)){found=j;break;}if(pass==1)found=j;}return found<0?0:wh(found);}
API BOOL IsDialogMessageW(void*h,MSG*m){int root=wi(h);if(!m||root<0)return 0;if(m->message==WM_KEYDOWN&&m->wParam==VK_TAB){int start=focus,next=-1;for(int pass=0;pass<2&&next<0;pass++)for(int k=0;k<zcount;k++){int j=zorder[k];if(!wins[j].used||wins[j].parent!=h||!wins[j].visible||!wins[j].enabled||!(wins[j].style&WS_TABSTOP))continue;if(pass==0&&j>start){next=j;break;}if(pass==1&&next<0)next=j;}if(next>=0)SetFocus(wh(next));return 1;}if(m->message==WM_KEYDOWN&&m->wParam==VK_ESCAPE){PostMessageW(h,WM_COMMAND,IDCANCEL,0);return 1;}if(m->message==WM_KEYDOWN&&m->wParam==VK_RETURN){void*c=GetFocus();if(c&&wi(c)>=0&&wins[wi(c)].cls==&builtin[1])SendMessageW(c,BM_CLICK,0,0);else PostMessageW(h,WM_COMMAND,IDOK,0);return 1;}return 0;}

#define ICON_MAX 24
#define ICON_SIDE 128
#define IMAGE_BITMAP 0
#define IMAGE_ICON 1
#define IMAGE_CURSOR 2
#define LR_LOADFROMFILE 0x0010u
#define LR_DEFAULTSIZE 0x0040u
#define LR_SHARED 0x8000u
#define RT_CURSOR 1
#define RT_ICON 3
#define RT_GROUP_CURSOR 12
#define RT_GROUP_ICON 14
typedef struct {int used,cursor,shared,w,h,hx,hy;uint32_t pixels[ICON_SIDE*ICON_SIDE];} UICON;
static UICON icon_pool[ICON_MAX];
static uintptr_t icon_handle(int i){return (uintptr_t)0x44000001u+(uintptr_t)i;}
static int icon_index(void*h){uintptr_t v=(uintptr_t)h;if(v<0x44000001u||v>=0x44000001u+ICON_MAX)return -1;int i=(int)(v-0x44000001u);return icon_pool[i].used?i:-1;}
static void draw_cursor_now(void){int i=icon_index(cursor_current);if(i>=0)DrawIconEx(0,lastmx-icon_pool[i].hx,lastmy-icon_pool[i].hy,cursor_current,0,0,0,0,0);}
static void draw_bitmap_handle(void*hdc,void*bitmap,int x,int y,int w,int h){intptr_t m=sc(SYS_LDR_LOAD,(intptr_t)"gdi32.dll",0,0);if(m<=0)return;intptr_t a=sc(SYS_LDR_PROC,m,(intptr_t)"CreateCompatibleDC",0),b=sc(SYS_LDR_PROC,m,(intptr_t)"SelectObject",0),c=sc(SYS_LDR_PROC,m,(intptr_t)"BitBlt",0),d=sc(SYS_LDR_PROC,m,(intptr_t)"DeleteDC",0),e=sc(SYS_LDR_PROC,m,(intptr_t)"GetObjectW",0);if(!a||!b||!c||!d||!e)return;struct {int32_t type,w,h,bytes;uint16_t planes,bpp;void*bits;} bm={0};if(!((int(CALLBACK *)(void*,int,void*))e)(bitmap,sizeof(bm),&bm)||bm.w<=0||bm.h<=0)return;void*mem=((void*(CALLBACK *)(void*))a)(0);if(!mem)return;void*old=((void*(CALLBACK *)(void*,void*))b)(mem,bitmap);((int(CALLBACK *)(void*,int,int,int,int,void*,int,int,uint32_t))c)(hdc,x,y,w,h,mem,0,0,0x00CC0020u);if(old)((void*(*)(void*,void*))b)(mem,old);((BOOL(CALLBACK *)(void*))d)(mem);}
static int icon_alloc(int cursor,int shared){for(int i=0;i<ICON_MAX;i++)if(!icon_pool[i].used){mset(&icon_pool[i],0,sizeof(icon_pool[i]));icon_pool[i].used=1;icon_pool[i].cursor=cursor;icon_pool[i].shared=shared;return i;}return -1;}
static int dib_pixels(const uint8_t*dib,uint32_t bytes,int doubled,int cursor,int hx,int hy,UICON*out){
 if(!dib||bytes<40)return 0;uint32_t hs=*(const uint32_t*)dib;if(hs<40||hs>bytes)return 0;
 int32_t sw=*(const int32_t*)(dib+4),sh=*(const int32_t*)(dib+8);uint16_t planes=*(const uint16_t*)(dib+12),bpp=*(const uint16_t*)(dib+14);uint32_t comp=*(const uint32_t*)(dib+16),used=*(const uint32_t*)(dib+32);
 if(sw<=0||!sh||planes!=1||comp!=0||(bpp!=1&&bpp!=4&&bpp!=8&&bpp!=24&&bpp!=32))return 0;
 int w=sw,h=sh<0?-sh:sh;if(doubled){if(h<2)return 0;h/=2;}if(w>ICON_SIDE||h>ICON_SIDE||!h)return 0;
 uint32_t colors=used?used:(bpp<=8?(1u<<bpp):0);uint64_t paloff=(uint64_t)hs+(uint64_t)colors*4u;if(paloff>bytes)return 0;
 uint64_t stride=((uint64_t)w*bpp+31u)/32u*4u,xorbytes=stride*(uint32_t)h;if(xorbytes>bytes-paloff)return 0;
 uint64_t maskoff=paloff+xorbytes,maskstride=((uint64_t)w+31u)/32u*4u;int hasmask=doubled&&maskoff+maskstride*(uint32_t)h<=bytes;
 const uint8_t*pal=dib+hs,*pix=dib+paloff;int anyalpha=0;
 for(int y=0;y<h;y++){int sy=sh<0?y:h-1-y;const uint8_t*row=pix+(uint64_t)sy*stride;for(int x=0;x<w;x++){uint32_t c=0;unsigned idx=0;
  if(bpp==32){const uint8_t*q=row+x*4;c=(uint32_t)q[2]<<16|(uint32_t)q[1]<<8|q[0];if(q[3])anyalpha=1;c|=(uint32_t)q[3]<<24;}
  else if(bpp==24){const uint8_t*q=row+x*3;c=(uint32_t)q[2]<<16|(uint32_t)q[1]<<8|q[0]|0xff000000u;}
  else{if(bpp==8)idx=row[x];else if(bpp==4)idx=(x&1)?(row[x/2]&15):(row[x/2]>>4);else idx=(row[x/8]>>(7-(x&7)))&1u;if(idx>=colors)return 0;const uint8_t*q=pal+idx*4;c=(uint32_t)q[2]<<16|(uint32_t)q[1]<<8|q[0]|0xff000000u;}
  if(hasmask&&(dib[maskoff+(uint64_t)sy*maskstride+(x>>3)]&(0x80u>>(x&7))))c&=0x00ffffffu;
  out->pixels[(size_t)y*ICON_SIDE+x]=c;
 }}
 if(doubled&&bpp==32&&!anyalpha){for(int y=0;y<h;y++)for(int x=0;x<w;x++)if(hasmask&&(dib[maskoff+(uint64_t)(h-1-y)*maskstride+(x>>3)]&(0x80u>>(x&7))))out->pixels[(size_t)y*ICON_SIDE+x]&=0x00ffffffu;else out->pixels[(size_t)y*ICON_SIDE+x]|=0xff000000u;}
 out->w=w;out->h=h;out->hx=hx;out->hy=hy;(void)cursor;return 1;
}
static int choose_icon_entry(const uint8_t*e,unsigned n,int cx,int cy,int cursor){int best=-1,score=0x7fffffff;for(unsigned i=0;i<n;i++){int w=e[i*14]?e[i*14]:256,h=e[i*14+1]?e[i*14+1]:256;int z=(w>cx?w-cx:cx-w)+(h>cy?h-cy:cy-h);if(z<score){score=z;best=(int)i;}}(void)cursor;return best;}
static int load_icon_resource(void*inst,const void*name,int cursor,int cx,int cy,int shared){
 uint32_t gs=0;const uint8_t*g=resource_find(inst,(void*)(uintptr_t)(cursor?RT_GROUP_CURSOR:RT_GROUP_ICON),name,0,&gs);if(!g||gs<6)return -1;uint16_t n=*(const uint16_t*)(g+4);if(!n||n>64||6u+(uint32_t)n*14u>gs)return -1;if(cx<=0)cx=cursor?32:32;if(cy<=0)cy=cursor?32:32;int k=choose_icon_entry(g+6,n,cx,cy,cursor);if(k<0)return -1;const uint8_t*e=g+6+k*14;uint16_t id=*(const uint16_t*)(e+12);uint32_t bytes=0;const uint8_t*d=resource_find(inst,(void*)(uintptr_t)(cursor?RT_CURSOR:RT_ICON),(void*)(uintptr_t)id,0,&bytes);if(!d)return -1;int hx=0,hy=0;if(cursor){if(bytes<4)return -1;hx=*(const uint16_t*)d;hy=*(const uint16_t*)(d+2);d+=4;bytes-=4;}
 int i=icon_alloc(cursor,shared);if(i<0)return -1;if(!dib_pixels(d,bytes,1,cursor,hx,hy,&icon_pool[i])){icon_pool[i].used=0;return -1;}return i;
}
static int load_icon_file(const uint8_t*b,uint32_t size,int cursor,int cx,int cy,int shared){
 if(size<6||*(const uint16_t*)b!=0||*(const uint16_t*)(b+2)!=(cursor?2:1))return -1;uint16_t n=*(const uint16_t*)(b+4);if(!n||n>64||6u+(uint32_t)n*16u>size)return -1;
 int best=-1,score=0x7fffffff;for(unsigned i=0;i<n;i++){const uint8_t*e=b+6+i*16;int w=e[0]?e[0]:256,h=e[1]?e[1]:256;if(cx<=0)cx=cursor?32:32;if(cy<=0)cy=cursor?32:32;int z=(w>cx?w-cx:cx-w)+(h>cy?h-cy:cy-h);if(z<score){score=z;best=(int)i;}}if(best<0)return -1;
 const uint8_t*e=b+6+best*16;uint32_t bytes=*(const uint32_t*)(e+8),off=*(const uint32_t*)(e+12);if(off>size||bytes>size-off)return -1;int hx=cursor?*(const uint16_t*)(e+4):0,hy=cursor?*(const uint16_t*)(e+6):0;
 int i=icon_alloc(cursor,shared);if(i<0)return -1;if(!dib_pixels(b+off,bytes,1,cursor,hx,hy,&icon_pool[i])){icon_pool[i].used=0;return -1;}return i;
}
static int load_file_bytes(const WCHAR*path,uint8_t*out,uint32_t cap,uint32_t*size){
 typedef HANDLE (CALLBACK *CFN)(const WCHAR*,DWORD,DWORD,void*,DWORD,DWORD,HANDLE);
 typedef BOOL (CALLBACK *RFN)(HANDLE,void*,DWORD,DWORD*,void*);
 typedef DWORD (CALLBACK *SFN)(HANDLE,DWORD*);
 typedef BOOL (CALLBACK *CLFN)(HANDLE);
 intptr_t m=sc(SYS_LDR_LOAD,(intptr_t)"kernel32.dll",0,0);if(m<=0)return 0;
 uintptr_t cf=sc(SYS_LDR_PROC,m,(intptr_t)"CreateFileW",0),rf=sc(SYS_LDR_PROC,m,(intptr_t)"ReadFile",0),sf=sc(SYS_LDR_PROC,m,(intptr_t)"GetFileSize",0),cl=sc(SYS_LDR_PROC,m,(intptr_t)"CloseHandle",0);if(!cf||!rf||!sf||!cl)return 0;
 HANDLE h=((CFN)cf)(path,0x80000000u,1,0,3,0x80,0);if((uintptr_t)h==(uintptr_t)-1)return 0;DWORD hi=0,n=((SFN)sf)(h,&hi),got=0;int ok=n!=0xffffffffu&&!hi&&n<=cap&&((RFN)rf)(h,out,n,&got,0)&&got==n;((CLFN)cl)(h);if(!ok)return 0;*size=n;return 1;
}
static uint8_t image_file[4u*1024u*1024u];
static void *load_bitmap_dib(const uint8_t*d,uint32_t n,uint32_t bitsoff){
 if(!d||n<40)return 0;uint32_t hs=*(const uint32_t*)d;if(hs<40||hs>n)return 0;int32_t w=*(const int32_t*)(d+4),h=*(const int32_t*)(d+8);uint16_t bpp=*(const uint16_t*)(d+14);uint32_t comp=*(const uint32_t*)(d+16);if(w<=0||h==0||(bpp!=24&&bpp!=32)||comp!=0)return 0;
 intptr_t m=sc(SYS_LDR_LOAD,(intptr_t)"gdi32.dll",0,0);if(m<=0)return 0;intptr_t fn=sc(SYS_LDR_PROC,m,(intptr_t)"CreateDIBitmap",0);if(fn<=0)return 0;
 struct {uint32_t size;int32_t w,h;uint16_t planes,bpp;uint32_t comp,image;int32_t xp,yp;uint32_t used,important;} hdr={hs,w,h,*(const uint16_t*)(d+12),bpp,comp,*(const uint32_t*)(d+20),0,0,*(const uint32_t*)(d+32),*(const uint32_t*)(d+36)};
 uint64_t off=bitsoff?bitsoff:(uint64_t)hs+(uint64_t)(hdr.used?hdr.used:0)*4u,stride=((uint64_t)w*bpp+31u)/32u*4u;if(off>n||stride*(uint32_t)(h<0?-h:h)>n-off)return 0;
 return ((void*(CALLBACK *)(void*,const void*,DWORD,const void*,const void*,UINT))fn)(0,&hdr,4,d+off,d,0);
}
API void *LoadImageW(void*inst,const WCHAR*name,UINT type,int cx,int cy,UINT flags){
 int fromfile=(flags&LR_LOADFROMFILE)!=0,shared=(flags&LR_SHARED)!=0;uint32_t size=0;const uint8_t*data=0;
 if(type==IMAGE_BITMAP){if(fromfile){if(!load_file_bytes(name,image_file,sizeof(image_file),&size))return 0;if(size<54||*(const uint16_t*)image_file!=0x4d42)return 0;uint32_t off=*(const uint32_t*)(image_file+10);if(off<14||off>size)return 0;return load_bitmap_dib(image_file+14,size-14,off-14);}data=resource_find(inst,(void*)(uintptr_t)RT_BITMAP,name,0,&size);if(!data)return 0;return load_bitmap_dib(data,size,0);}
 if(type!=IMAGE_ICON&&type!=IMAGE_CURSOR)return 0;int cursor=type==IMAGE_CURSOR,idx=-1;
 if(fromfile){if(!load_file_bytes(name,image_file,sizeof(image_file),&size))return 0;idx=load_icon_file(image_file,size,cursor,cx,cy,shared);}
 else idx=load_icon_resource(inst,name,cursor,cx,cy,shared);
 return idx<0?0:(void*)icon_handle(idx);
}
API void *LoadBitmapW(void*inst,const WCHAR*name){return LoadImageW(inst,name,IMAGE_BITMAP,0,0,0);}
API void *LoadCursorW(void*inst,const WCHAR*name){uintptr_t v=(uintptr_t)name;if(!inst&&v>=32512u&&v<=32516u){int i=icon_alloc(1,1);if(i<0)return 0;UICON*p=&icon_pool[i];p->w=p->h=16;p->hx=v==32512?0:8;p->hy=v==32512?0:8;for(int y=0;y<16;y++)for(int x=0;x<16;x++){int on=v==32512?(x<=y/2&&x<7)||(y<12&&x<4):v==32513?(x==7||x==8):v==32514?((x==7||x==8)||(y==7||y==8)):v==32515?((x==7||x==8)||(y==7||y==8)):((x>=5&&x<=10)&&(y>=5&&y<=10));if(on)p->pixels[y*ICON_SIDE+x]=0xff000000u;}return (void*)icon_handle(i);}return LoadImageW(inst,name,IMAGE_CURSOR,0,0,LR_DEFAULTSIZE|LR_SHARED);}
API void *LoadIconW(void*inst,const WCHAR*name){return LoadImageW(inst,name,IMAGE_ICON,0,0,LR_DEFAULTSIZE|LR_SHARED);}
API BOOL DestroyIcon(void*h){int i=icon_index(h);if(i<0||icon_pool[i].shared)return 0;icon_pool[i].used=0;return 1;}
API BOOL DestroyCursor(void*h){return DestroyIcon(h);}
API void *CopyIcon(void*h){int i=icon_index(h);if(i<0)return 0;int n=icon_alloc(icon_pool[i].cursor,0);if(n<0)return 0;icon_pool[n]=icon_pool[i];icon_pool[n].used=1;icon_pool[n].shared=0;return (void*)icon_handle(n);}
API BOOL GetIconInfo(void*h,void*out){
 int i=icon_index(h);if(i<0||!out)return 0;typedef void* (CALLBACK *CB)(int,int,UINT,UINT,const void*);intptr_t m=sc(SYS_LDR_LOAD,(intptr_t)"gdi32.dll",0,0);if(m<=0)return 0;intptr_t fn=sc(SYS_LDR_PROC,m,(intptr_t)"CreateBitmap",0);if(fn<=0)return 0;
 CB create=(CB)fn;UICON*p=&icon_pool[i];uint32_t mask[ICON_SIDE*ICON_SIDE];for(int y=0;y<p->h;y++)for(int x=0;x<p->w;x++)mask[y*p->w+x]=(p->pixels[y*ICON_SIDE+x]>>24)?0:0xffffffffu;
 void*bm=create(p->w,p->h,1,32,mask);void*bc=p->cursor?0:create(p->w,p->h,1,32,p->pixels);struct {BOOL fIcon;DWORD xHotspot,yHotspot;void*hbmMask,*hbmColor;} z={!p->cursor,(DWORD)p->hx,(DWORD)p->hy,bm,bc};mcpy(out,&z,sizeof(z));return bm!=0;
}
API BOOL DrawIconEx(void*hdc,int x,int y,void*h, int cx,int cy,UINT step,void*brush,UINT flags){
 int i=icon_index(h);if(i<0)return 0;UICON*p=&icon_pool[i];if(cx<=0)cx=p->w;if(cy<=0)cy=p->h;intptr_t m=sc(SYS_LDR_LOAD,(intptr_t)"gdi32.dll",0,0);intptr_t fn=m>0?sc(SYS_LDR_PROC,m,(intptr_t)"SetPixel",0):0;intptr_t gf=m>0?sc(SYS_LDR_PROC,m,(intptr_t)"GetPixel",0):0;
 int own=0;if(!hdc){hdc=GetDC(0);own=1;}if(!fn){if(own)ReleaseDC(0,hdc);return 0;}DWORD(CALLBACK *setpx)(void*,int,int,DWORD)=(void*)fn;DWORD(CALLBACK *getpx)(void*,int,int)=(void*)gf;
 for(int yy=0;yy<cy;yy++)for(int xx=0;xx<cx;xx++){int sx=xx*p->w/cx,sy=yy*p->h/cy;uint32_t c=p->pixels[sy*ICON_SIDE+sx];if(c>>24){uint32_t a=c>>24,fg=c&0xffffff;if(a<255&&gf){uint32_t bg=getpx(hdc,x+xx,y+yy);if(bg!=0xffffffffu){uint32_t r=(((fg>>16)&255)*a+((bg>>16)&255)*(255-a))/255,gc=(((fg>>8)&255)*a+((bg>>8)&255)*(255-a))/255,b=((fg&255)*a+(bg&255)*(255-a))/255;fg=(r<<16)|(gc<<8)|b;}}setpx(hdc,x+xx,y+yy,fg);}}
 (void)step;(void)brush;(void)flags;if(own)ReleaseDC(0,hdc);return 1;
}
API BOOL DrawIcon(void*hdc,int x,int y,void*h){return DrawIconEx(hdc,x,y,h,0,0,0,0,0);}
API void *SetCursor(void*c){void*o=cursor_current;cursor_current=c;return o;}
API void *GetCursor(void){return cursor_current;}

API BOOL SetClassLongW(void*h,int index,LONG value){int i=wi(h);if(i<0)return 0;if(index==-12){LONG old=(LONG)(uintptr_t)wins[i].cls->bg;wins[i].cls->bg=(void*)(uintptr_t)value;return old;}return 0;}

