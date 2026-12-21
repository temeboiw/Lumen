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
#define WM_NCCREATE 129
#define WM_NCDESTROY 130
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
#define MB_YESNO 4
#define IDOK 1
#define IDYES 6
#define IDCANCEL 2
#define HTCLIENT 1
typedef LUMEN_GDI_RECT RECT;
typedef struct { LONG x,y; } POINT;
typedef struct { void *hwnd; UINT message; WPARAM wParam; LPARAM lParam; DWORD time; POINT pt; } MSG;
typedef struct { void *hwnd; void *hdc; RECT rcPaint; BOOL erase; } PAINTSTRUCT;
typedef struct { UINT style; WNDPROC lpfnWndProc; int cbClsExtra,cbWndExtra; void *hInstance,*hIcon,*hCursor,*hbrBackground; const WCHAR *lpszMenuName,*lpszClassName; } WNDCLASSW;
typedef struct { DWORD style; LRESULT (*lpfnWndProc)(void*,UINT,WPARAM,LPARAM); int cbClsExtra,cbWndExtra; void *hInstance,*hIcon,*hCursor,*hbrBackground; const WCHAR *lpszMenuName,*lpszClassName; } WNDCLASSEXW;
typedef struct { uint64_t addr; uint32_t width,height,pitch,format; } FBINFO;
typedef struct { int32_t x,y,buttons; } MOUSEINFO;
typedef struct { uint32_t cbSize; void *hwndOwner,*hInstance; const WCHAR *lpszText,*lpszCaption; DWORD dwStyle; const WCHAR *lpszIcon; uintptr_t dwContextHelpId,dwCallback,dwLanguageId; } MSGBOXPARAMSW;
typedef struct { void *lpCreateParams,*hInstance,*hMenu,*hwndParent; int cy,cx,y,x; LONG style; const WCHAR *lpszName,*lpszClass; DWORD dwExStyle; } CREATESTRUCTW;
static long sc(long n,long a,long b,long c){
#if defined(__i386__)
uint32_t r;__asm__ volatile("int $0x80":"=a"(r):"a"((uint32_t)n),"b"((uint32_t)a),"c"((uint32_t)b),"d"((uint32_t)c):"memory","cc");return (int32_t)r;
#else
long r;__asm__ volatile("syscall":"=a"(r):"a"(n),"D"(a),"S"(b),"d"(c):"rcx","r11","memory");return r;
#endif
}
static void *mset(void*d,int v,size_t n){uint8_t*p=d;while(n--)*p++=(uint8_t)v;return d;}
static void *mcpy(void*d,const void*s,size_t n){uint8_t*a=d;const uint8_t*b=s;while(n--)*a++=*b++;return d;}
static int wcmp(const WCHAR*a,const WCHAR*b){if(!a||!b)return a?1:b?-1:0;while(*a&&*a==*b){a++;b++;}return (int)*a-(int)*b;}
static size_t wlen(const WCHAR*s){size_t n=0;if(s)while(s[n])n++;return n;}
static uint32_t *fb;static uint32_t fw,fh,fp,ff;
static int fb_init(void){if(fb)return 1;FBINFO f;mset(&f,0,sizeof f);if(sc(SYS_MAPFB,(long)&f,0,0))return 0;fb=(uint32_t*)(uintptr_t)f.addr;fw=f.width;fh=f.height;fp=f.pitch;ff=f.format;return fb&&fw&&fh&&fp>=fw*4;}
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
static WCLASS classes[CMAX];static WCLASS builtin[3];static LUMEN_GDI_DC window_dcs[WMAX],desktop_dc;static int msg_result;static WINDOW wins[WMAX];static int zorder[WMAX],zcount,focus=-1,active=-1,quit=0,quitcode=0;static MSG queue[QMAX];static unsigned qhead,qtail;static int lastmx=-1,lastmy=-1,lastmb,drag=-1,drag_dx,drag_dy,capture=-1;
static void *wh(int i){return (void*)(uintptr_t)(0x10001u+(unsigned)i);}
static int wi(void*h){uintptr_t v=(uintptr_t)h;if(v==0x10000u)return -2;if(v<0x10001u||v>=0x10001u+WMAX)return -1;int i=(int)(v-0x10001u);return wins[i].used?i:-1;}
static int post(void*h,UINT m,WPARAM w,LPARAM l){unsigned n=(qtail+1)&(QMAX-1);if(n==qhead)return 0;queue[qtail]=(MSG){h,m,w,l,0,{0,0}};qtail=n;return 1;}
static void zfront(int i){for(int k=0;k<zcount;k++)if(zorder[k]==i){for(;k<zcount-1;k++)zorder[k]=zorder[k+1];zcount--;break;}if(zcount<WMAX)zorder[zcount++]=i;}
static void abspos(int i,int*x,int*y){if(i==-2){*x=*y=0;return;}*x=wins[i].x;*y=wins[i].y;if(wins[i].style&WS_CHILD){int p=wi(wins[i].parent);if(p>=0){*x+=wins[p].x;*y+=wins[p].y+28;}}}
static void draw_window(int i){WINDOW*w=&wins[i];if(!w->used||!w->visible||!fb_init())return;int x,y;abspos(i,&x,&y);int ww=w->w,hh=w->h;if(w->style&WS_CHILD){rectfill(x,y,x+ww,y+hh,0x00f0f0f0);return;}rectfill(x,y,x+ww,y+hh,0);rectfill(x+1,y+1,x+ww-1,y+hh-1,0x00f0f0f0);rectfill(x+1,y+1,x+ww-1,y+28, i==active?0x003a78d4:0x00606060);textdraw(x+9,y+9,w->title,0xffffff,0);rectfill(x+ww-25,y+4,x+ww-5,y+23,0x00c05050);textdraw(x+ww-20,y+9,(const WCHAR[]){'X',0},0xffffff,0);}
static void paint_all(void){if(!fb_init())return;for(int k=0;k<zcount;k++){int i=zorder[k];draw_window(i);if(wins[i].used&&wins[i].visible)wins[i].proc(wh(i),WM_PAINT,0,0);}}
static void poll_input(void){int changed=0;for(int n=0;n<32;n++){long k=sc(SYS_POLLKEY,0,0,0);if(k<0)break;if(focus>=0&&wins[focus].used){post(wh(focus),WM_KEYDOWN,(WPARAM)k,0);if(k>=32&&k<127)post(wh(focus),WM_CHAR,(WPARAM)k,0);if((k==13||k==32)&&wins[focus].cls==&builtin[1])post(wh(focus),WM_LBUTTONUP,1,0);changed=1;}}MOUSEINFO m={0};sc(SYS_MOUSE,(long)&m,0,0);if(m.x!=lastmx||m.y!=lastmy){int target=capture>=0&&wins[capture].used?capture:focus;if(target>=0&&wins[target].used){int cx,cy;abspos(target,&cx,&cy);post(wh(target),WM_MOUSEMOVE,0,(LPARAM)(((uint16_t)(m.y-cy)<<16)|(uint16_t)(m.x-cx)));}lastmx=m.x;lastmy=m.y;changed=1;}if(m.buttons!=lastmb){changed=1;int down=(m.buttons&1)&&!(lastmb&1),up=!(m.buttons&1)&&(lastmb&1),target=-1;for(int k=zcount-1;k>=0;k--){int j=zorder[k],x,y;WINDOW*w=&wins[j];abspos(j,&x,&y);if(w->visible&&m.x>=x&&m.y>=y&&m.x<x+w->w&&m.y<y+w->h){target=j;break;}}if(up&&capture>=0&&wins[capture].used)target=capture;if(target>=0){int j=target;zfront(j);if(focus!=j){if(focus>=0)post(wh(focus),WM_KILLFOCUS,0,0);focus=active=j;post(wh(j),WM_SETFOCUS,0,0);}WINDOW*w=&wins[j];int ax,ay;abspos(j,&ax,&ay);if(down){capture=j;if(!(w->style&WS_CHILD)&&m.y<ay+28){if(m.x>ax+w->w-30)post(wh(j),WM_CLOSE,0,0);else{drag=j;drag_dx=m.x-ax;drag_dy=m.y-ay;}}else post(wh(j),WM_LBUTTONDOWN,1,(LPARAM)(((uint16_t)(m.y-ay)<<16)|(uint16_t)(m.x-ax)));}if(up)post(wh(j),WM_LBUTTONUP,0,(LPARAM)(((uint16_t)(m.y-ay)<<16)|(uint16_t)(m.x-ax)));}if(up){drag=-1;capture=-1;}lastmb=m.buttons;}if(changed)paint_all();}
API BOOL DestroyWindow(void*);
API BOOL InvalidateRect(void*,const RECT*,BOOL);
static LRESULT CALLBACK builtin_proc(void*h,UINT m,WPARAM w,LPARAM l){if(m==WM_NCCREATE)return 1;int i=wi(h);if(i<0)return 0;WINDOW*p=&wins[i];int x,y;abspos(i,&x,&y);if(m==WM_PAINT){if(p->cls==&builtin[0]){textdraw(x+2,y+2,p->title,0,0x00f0f0f0);}else if(p->cls==&builtin[1]){rectfill(x,y,x+p->w,y+p->h,0x00d8d8d8);rectfill(x+1,y+1,x+p->w-1,y+p->h-1,0x00f0f0f0);textdraw(x+6,y+(p->h-7)/2,p->title,0,0x00f0f0f0);}else{rectfill(x,y,x+p->w,y+p->h,0x00ffffff);rectfill(x,y,x+p->w,y+1,0x00808080);textdraw(x+4,y+4,p->title,0,0x00ffffff);}return 0;}if(m==WM_LBUTTONUP&&p->parent){int par=wi(p->parent);if(par>=0)int cx=(int16_t)l,cy=(int16_t)((uint32_t)l>>16);if(cx>=0&&cy>=0&&cx<p->w&&cy<p->h)post(p->parent,WM_COMMAND,(WPARAM)(uint16_t)p->id,(LPARAM)h);return 0;}if(m==WM_CHAR&&p->cls==&builtin[2]){size_t n=wlen(p->title);if(n<126&&w<0x10000){p->title[n]=(WCHAR)w;p->title[n+1]=0;InvalidateRect(h,0,1);}return 0;}if(m==WM_ERASEBKGND)return 1;return 0;}
static WCLASS *builtin_class(const WCHAR*n){static const WCHAR a[]={'S','T','A','T','I','C',0},b[]={'B','U','T','T','O','N',0},c[]={'E','D','I','T',0};const WCHAR*names[3]={a,b,c};for(int i=0;i<3;i++)if(wcmp(n,names[i])==0){if(!builtin[i].used){builtin[i].used=1;builtin[i].proc=builtin_proc;mcpy(builtin[i].name,names[i],(wlen(names[i])+1)*2);}return &builtin[i];}return 0;}
static LRESULT CALLBACK defproc(void*h,UINT m,WPARAM w,LPARAM l){(void)w;(void)l;if(m==WM_NCCREATE)return 1;if(m==WM_NCHITTEST)return HTCLIENT;if(m==WM_CLOSE){DestroyWindow(h);return 0;}if(m==WM_ERASEBKGND)return 1;return 0;}
API BOOL InvalidateRect(void*,const RECT*,BOOL);
API LRESULT SendMessageW(void*,UINT,WPARAM,LPARAM);
API BOOL RegisterClassW(const WNDCLASSW*c){if(!c||!c->lpszClassName||!c->lpfnWndProc)return 0;for(int i=0;i<CMAX;i++)if(classes[i].used&&wcmp(classes[i].name,c->lpszClassName)==0)return 0;for(int i=0;i<CMAX;i++)if(!classes[i].used){WCLASS*p=&classes[i];mset(p,0,sizeof(*p));p->used=1;p->proc=c->lpfnWndProc;p->style=c->style;p->inst=c->hInstance;p->bg=c->hbrBackground;size_t n=wlen(c->lpszClassName);if(n>63)n=63;mcpy(p->name,c->lpszClassName,n*2);p->name[n]=0;return i+1;}return 0;}
API unsigned short RegisterClassExW(const WNDCLASSEXW*c){if(!c||c->cbSize<sizeof(*c))return 0;WNDCLASSW w={c->style,c->lpfnWndProc,c->cbClsExtra,c->cbWndExtra,c->hInstance,c->hIcon,c->hCursor,c->hbrBackground,c->lpszMenuName,c->lpszClassName};return (unsigned short)RegisterClassW(&w);}
API BOOL UnregisterClassW(const WCHAR*n,void*i){(void)i;for(int k=0;k<CMAX;k++)if(classes[k].used&&wcmp(classes[k].name,n)==0){for(int j=0;j<WMAX;j++)if(wins[j].used&&wins[j].cls==&classes[k])return 0;classes[k].used=0;return 1;}return 0;}
API BOOL GetClassInfoW(void*i,const WCHAR*n,WNDCLASSW*out){(void)i;if(!n||!out)return 0;for(int k=0;k<CMAX;k++)if(classes[k].used&&wcmp(classes[k].name,n)==0){mset(out,0,sizeof(*out));out->style=classes[k].style;out->lpfnWndProc=classes[k].proc;out->hInstance=classes[k].inst;out->hbrBackground=classes[k].bg;out->lpszClassName=classes[k].name;return 1;}return 0;}
API BOOL GetClassInfoExW(void*i,const WCHAR*n,WNDCLASSEXW*out){(void)i;if(!out)return 0;WNDCLASSW c;if(!GetClassInfoW(i,n,&c))return 0;out->cbSize=sizeof(*out);out->style=c.style;out->lpfnWndProc=c.lpfnWndProc;out->cbClsExtra=c.cbClsExtra;out->cbWndExtra=c.cbWndExtra;out->hInstance=c.hInstance;out->hbrBackground=c.hbrBackground;out->lpszClassName=c.lpszClassName;return 1;}
API void *CreateWindowExW(DWORD ex,const WCHAR*cn,const WCHAR*title,DWORD style,int x,int y,int w,int h,void*parent,void*menu,void*inst,void*param){(void)param;if(!fb_init())return 0;WCLASS*cl=0;for(int k=0;k<CMAX;k++)if(classes[k].used&&wcmp(classes[k].name,cn)==0){cl=&classes[k];break;}if(!cl)cl=builtin_class(cn);if(!cl)return 0;int i=-1;for(int k=0;k<WMAX;k++)if(!wins[k].used){i=k;break;}if(i<0)return 0;WINDOW*p=&wins[i];mset(p,0,sizeof(*p));p->used=p->enabled=1;p->style=style;p->exstyle=ex;p->x=x==CW_USEDEFAULT?(int)fw/4:x;p->y=y==CW_USEDEFAULT?(int)fh/4:y;p->w=w==CW_USEDEFAULT?(int)fw/2:w;p->h=h==CW_USEDEFAULT?(int)fh/2:h;if(p->w<80)p->w=80;if(p->h<60)p->h=60;p->parent=parent;p->menu=menu;p->inst=inst;p->cls=cl;p->proc=cl->proc;p->visible=(style&WS_VISIBLE)!=0;p->id=(int)(uintptr_t)menu;size_t n=wlen(title);if(n>127)n=127;if(title)mcpy(p->title,title,n*2);p->title[n]=0;zfront(i);CREATESTRUCTW cs={param,inst,menu,parent,p->h,p->w,p->y,p->x,(LONG)style,title,cn,ex};if(!p->proc(wh(i),WM_NCCREATE,0,(LPARAM)&cs)){p->used=0;return 0;}if(p->proc(wh(i),WM_CREATE,0,(LPARAM)&cs)==-1){p->used=0;return 0;}if(p->visible){if(!(style&WS_CHILD)){active=focus=i;}else if(focus<0)focus=i;draw_window(i);post(wh(i),WM_SHOWWINDOW,1,0);post(wh(i),WM_PAINT,0,0);}return wh(i);}
API BOOL DestroyWindow(void*h){int i=wi(h);if(i<0)return 0;WINDOW*w=&wins[i];for(int j=0;j<WMAX;j++)if(wins[j].used&&wins[j].parent==h)DestroyWindow(wh(j));w->proc(h,2,0,0);w->proc(h,130,0,0);w->used=0;w->visible=0;if(focus==i)focus=-1;if(active==i)active=-1;if(capture==i)capture=-1;if(drag==i)drag=-1;paint_all();return 1;}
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
API BOOL CheckDlgButton(void*h,int id,UINT check){void*c=GetDlgItem(h,id);if(!c)return 0;SendMessageW(c,0x00F1,check,0);return 1;}
API BOOL EndDialog(void*h,int result){int i=wi(h);if(i<0)return 0;wins[i].modal=result?result:IDOK;post(h,WM_CLOSE,0,0);return 1;}
API LRESULT SendMessageW(void*h,UINT m,WPARAM w,LPARAM l){int i=wi(h);if(i<0)return 0;return wins[i].proc(h,m,w,l);}
API LRESULT DefWindowProcW(void*h,UINT m,WPARAM w,LPARAM l){return defproc(h,m,w,l);}
API BOOL PostMessageW(void*h,UINT m,WPARAM w,LPARAM l){return wi(h)>=0?post(h,m,w,l):0;}
API void PostQuitMessage(int code){quit=1;quitcode=code;post(0,WM_QUIT,code,0);}
API BOOL PeekMessageW(MSG*out,void*h,UINT min,UINT max,UINT remove){poll_input();if(!out||qhead==qtail)return 0;for(unsigned n=qhead;n!=qtail;n=(n+1)&(QMAX-1)){MSG*m=&queue[n];if((!h||m->hwnd==h)&&(!min||m->message>=min)&&(!max||m->message<=max)){*out=*m;if(remove&PM_REMOVE){unsigned k=n;while(k!=qtail){unsigned next=(k+1)&(QMAX-1);queue[k]=queue[next];k=next;}qtail=(qtail-1)&(QMAX-1);}return 1;}}return 0;}
API int GetMessageW(MSG*out,void*h,UINT min,UINT max){if(!out)return -1;for(;;){if(PeekMessageW(out,h,min,max,PM_REMOVE))return out->message==WM_QUIT?0:1;if(quit){*out=(MSG){0,WM_QUIT,(WPARAM)quitcode,0,0,{0,0}};return 0;}sc(SYS_YIELD,0,0,0);}}
API LRESULT DispatchMessageW(const MSG*m){if(!m)return 0;int i=wi(m->hwnd);if(i<0)return 0;if(m->message==WM_PAINT)draw_window(i);return wins[i].proc(m->hwnd,m->message,m->wParam,m->lParam);}
API void *BeginPaint(void*h,PAINTSTRUCT*p){int i=wi(h);if(i<0||!p)return 0;WINDOW*w=&wins[i];p->hwnd=h;p->hdc=GetDC(h);p->rcPaint=(RECT){0,0,w->w,w->h};p->erase=1;w->invalid=0;return p->hdc;}
API BOOL EndPaint(void*h,const PAINTSTRUCT*p){int i=wi(h);if(i<0||!p)return 0;return ReleaseDC(h,p->hdc)!=0;}
static int dc_index(void*h){uintptr_t v=(uintptr_t)h;if(v<0x22000001u)return -1;uintptr_t d=v-0x22000001u;if((d&15u)||d/16u>=WMAX||!wins[d/16u].used)return -1;return (int)(d/16u);}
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
API void *LoadCursorW(void*i,const WCHAR*n){(void)i;return (void*)n;}
API void *SetCursor(void*c){static void*cur;void*o=cur;cur=c;return o;}
API int GetSystemMetrics(int n){if(!fb_init())return 0;if(n==SM_CXSCREEN)return fw;if(n==SM_CYSCREEN)return fh;if(n==SM_CYCAPTION)return 27;if(n==SM_CXFRAME||n==SM_CYFRAME)return 4;return 0;}
API uint32_t GetSysColor(int n){switch(n){case COLOR_WINDOW:return 0x00f0f0f0;case COLOR_WINDOWTEXT:return 0;case COLOR_BTNFACE:return 0x00f0f0f0;case COLOR_BTNTEXT:return 0;case COLOR_HIGHLIGHT:return 0x00d77800;default:return 0x00f0f0f0;}}
API DWORD GetMessagePos(void){MOUSEINFO m={0};sc(SYS_MOUSE,(long)&m,0,0);return ((DWORD)(uint16_t)m.y<<16)|(uint16_t)m.x;}
API LRESULT CallWindowProcW(WNDPROC p,void*h,UINT m,WPARAM w,LPARAM l){return p?p(h,m,w,l):0;}
API BOOL SetTimer(void*h,uintptr_t id,UINT ms,void*proc){(void)h;(void)id;(void)ms;(void)proc;return 0;}
API BOOL KillTimer(void*h,uintptr_t id){(void)h;(void)id;return 0;}
API BOOL SystemParametersInfoW(UINT a,UINT b,void*c,UINT d){(void)a;(void)b;(void)c;(void)d;return 0;}
API BOOL ExitWindowsEx(UINT a,DWORD b){(void)a;(void)b;return 0;}
API BOOL AllowSetForegroundWindow(DWORD p){(void)p;return 1;}
API int LoadStringW(void*i,UINT id,WCHAR*b,int c){(void)i;(void)id;if(b&&c)b[0]=0;return 0;}
API BOOL SendMessageTimeoutW(void*h,UINT m,WPARAM w,LPARAM l,UINT f,UINT t,uintptr_t*r){(void)f;(void)t;if(!r||!wi(h))return 0;*r=SendMessageW(h,m,w,l);return 1;}
API BOOL IsDialogMessageW(void*h,MSG*m){(void)h;(void)m;return 0;}
API BOOL GetCursorPos(POINT*p){if(!p)return 0;MOUSEINFO m={0};sc(SYS_MOUSE,(long)&m,0,0);p->x=m.x;p->y=m.y;return 1;}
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
API BOOL CheckRadioButton(void*h,int first,int last,int check){(void)h;(void)first;(void)last;(void)check;return 0;}
API BOOL EnableMenuItem(void*h,UINT id,UINT flags){(void)h;(void)id;(void)flags;return 0;}
API BOOL AppendMenuW(void*h,UINT f,uintptr_t id,const WCHAR*t){(void)h;(void)f;(void)id;(void)t;return 0;}
API BOOL TrackPopupMenu(void*h,UINT f,int x,int y,int r,void*w,const RECT*c){(void)h;(void)f;(void)x;(void)y;(void)r;(void)w;(void)c;return 0;}
API BOOL OpenClipboard(void*h){(void)h;return 0;}
API BOOL EmptyClipboard(void){return 0;}
API HANDLE SetClipboardData(UINT f,HANDLE h){(void)f;(void)h;return 0;}
API BOOL CloseClipboard(void){return 0;}
API BOOL GetWindowTextA(void*h,char*out,int cap){int i=wi(h);if(i<0||!out||cap<=0)return 0;int n=(int)wlen(wins[i].title);if(n>=cap)n=cap-1;for(int k=0;k<n;k++)out[k]=(char)wins[i].title[k];out[n]=0;return n;}
API BOOL SetWindowTextA(void*h,const char*s){if(!s)return 0;WCHAR b[128];int n=0;while(s[n]&&n<127){b[n]=(uint8_t)s[n];n++;}b[n]=0;return SetWindowTextW(h,b);}
static LRESULT CALLBACK msgbox_proc(void*h,UINT m,WPARAM w,LPARAM l){if(m==WM_KEYDOWN&&w==27){msg_result=IDCANCEL;DestroyWindow(h);return 1;}if(m==WM_COMMAND){int id=(int)(w&0xffff);if(id==IDOK||id==IDCANCEL||id==IDYES||id==IDNO){msg_result=id;DestroyWindow(h);return 1;}}if(m==WM_CLOSE){msg_result=IDCANCEL;DestroyWindow(h);return 0;}return defproc(h,m,w,l);}
API BOOL TranslateMessage(const MSG*m){return m!=0;}
API int MessageBoxW(void*owner,const WCHAR*msg,const WCHAR*caption,UINT type){static const WCHAR cls[]={'L','u','m','e','n','M','s','g','B','o','x',0},fallback[]={'M','e','s','s','a','g','e',0},button[]={'B','U','T','T','O','N',0},stat[]={'S','T','A','T','I','C',0},ok[]={'O','K',0},cancel[]={'C','a','n','c','e','l',0},yes[]={'Y','e','s',0},no[]={'N','o',0};WNDCLASSW wc={0,msgbox_proc,0,0,0,0,0,0,0,cls};int found=0;for(int k=0;k<CMAX;k++)if(classes[k].used&&wcmp(classes[k].name,cls)==0)found=1;if(!found)RegisterClassW(&wc);int sw=(int)fw,sh=(int)fh,ww=sw<480?sw-24:420,hh=190;if(ww<220)ww=220;if(hh>sh-20)hh=sh-20;if(owner)EnableWindow(owner,0);msg_result=0;void*h=CreateWindowExW(0,cls,caption?caption:fallback,WS_OVERLAPPEDWINDOW|WS_VISIBLE,(sw-ww)/2,(sh-hh)/2,ww,hh,owner,0,0,0);if(!h){if(owner)EnableWindow(owner,1);return IDOK;}CreateWindowExW(0,stat,msg,WS_CHILD|WS_VISIBLE,16,44,ww-32,72,h,0,0,0);if((type&15)==MB_YESNO){void*yb=CreateWindowExW(0,button,yes,WS_CHILD|WS_VISIBLE|WS_TABSTOP,ww-170,hh-42,70,26,h,(void*)(uintptr_t)IDYES,0,0);CreateWindowExW(0,button,no,WS_CHILD|WS_VISIBLE|WS_TABSTOP,ww-90,hh-42,70,26,h,(void*)(uintptr_t)IDNO,0,0);SetFocus(yb);}else{void*ob=CreateWindowExW(0,button,ok,WS_CHILD|WS_VISIBLE|WS_TABSTOP,ww-170,hh-42,70,26,h,(void*)(uintptr_t)IDOK,0,0);if((type&15)==MB_OKCANCEL)CreateWindowExW(0,button,cancel,WS_CHILD|WS_VISIBLE|WS_TABSTOP,ww-90,hh-42,70,26,h,(void*)(uintptr_t)IDCANCEL,0,0);SetFocus(ob);}paint_all();MSG m;while(!msg_result&&GetMessageW(&m,0,0,0)>0){if(!IsDialogMessageW(h,&m))DispatchMessageW(&m);}if(owner)EnableWindow(owner,1);return msg_result?msg_result:IDCANCEL;}
