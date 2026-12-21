/* Lumen native COMCTL32 common controls. */
#include <stdint.h>
#include <stddef.h>
typedef uint32_t UINT,DWORD,BOOL,COLORREF; typedef int32_t LONG; typedef intptr_t LPARAM,LRESULT; typedef uintptr_t WPARAM,HWND,HDC,HANDLE,HGDIOBJ,HBITMAP,HIMAGELIST; typedef uint16_t WCHAR;
#if defined(__i386__)
#define API __declspec(dllexport) __attribute__((stdcall))
#define CB __attribute__((stdcall))
#define IMP __declspec(dllimport) __attribute__((stdcall))
#else
#define API __declspec(dllexport)
#define CB
#define CALLBACK CB
#define IMP __declspec(dllimport)
#endif
#define WM_NCCREATE 0x81
#define WM_DESTROY 2
#define WM_NCDESTROY 0x82
#define WM_COMMAND 0x111
#define WM_HSCROLL 0x0114
#define WM_VSCROLL 0x0115
#define TTM_FIRST 0x400
#define TTM_ADDTOOLW (TTM_FIRST+50)
#define TTM_DELTOOLW (TTM_FIRST+51)
#define TTM_GETTOOLINFOW (TTM_FIRST+53)
#define TTM_SETTOOLINFOW (TTM_FIRST+54)
#define TTM_TRACKACTIVATE (TTM_FIRST+17)
#define TTM_TRACKPOSITION (TTM_FIRST+18)
#define TTM_POP (TTM_FIRST+28)
#define TTM_UPDATE (TTM_FIRST+29)
#define TTM_UPDATETIPTEXTW (TTM_FIRST+57)
#define TTM_SETMAXTIPWIDTH (TTM_FIRST+24)
#define TTM_GETCURRENTTOOLW (TTM_FIRST+59)
#define PBM_SETBKCOLOR 0x2001
#define WM_PAINT 15
#define WM_ERASEBKGND 20
#define WM_LBUTTONDOWN 0x201
#define WM_KEYDOWN 0x100
#define WM_NOTIFY 0x4e
#define GWL_HWNDPARENT -8
#define GWL_ID -12
#define UDM_GETPOS (WM_USER+0)
#define UDM_SETPOS (WM_USER+1)
#define UDM_GETRANGE (WM_USER+3)
#define UDM_SETRANGE (WM_USER+4)
#define UDM_SETBUDDY (WM_USER+5)
#define UDM_GETBUDDY (WM_USER+6)
#define UDM_SETBASE (WM_USER+7)
#define UDM_GETBASE (WM_USER+8)
#define TCN_SELCHANGE ((UINT)-551)
#define LVN_ITEMCHANGED ((UINT)-101)
#define TVN_SELCHANGEDW ((UINT)-452)
#define WM_USER 0x400
#define PBS_VERTICAL 4
#define LVS_EX_GRIDLINES 1
#define PBM_SETRANGE 0x401
#define PBM_SETPOS 0x402
#define PBM_DELTAPOS 0x403
#define PBM_SETSTEP 0x404
#define PBM_STEPIT 0x405
#define PBM_SETRANGE32 0x406
#define PBM_GETRANGE 0x407
#define PBM_GETPOS 0x408
#define PBM_SETBARCOLOR 0x409
#define SB_SETPARTS (WM_USER+4)
#define SB_GETPARTS (WM_USER+6)
#define SB_SIMPLE (WM_USER+9)
#define SB_SETTEXTW (WM_USER+11)
#define SB_GETTEXTW (WM_USER+13)
#define TCM_FIRST 0x1300
#define TCM_GETITEMCOUNT (TCM_FIRST+4)
#define TCM_DELETEITEM (TCM_FIRST+8)
#define TCM_DELETEALLITEMS (TCM_FIRST+9)
#define TCM_GETCURSEL (TCM_FIRST+11)
#define TCM_SETCURSEL (TCM_FIRST+12)
#define TCM_GETITEMW (TCM_FIRST+60)
#define TCM_SETITEMW (TCM_FIRST+61)
#define TCM_INSERTITEMW (TCM_FIRST+62)
#define LVM_FIRST 0x1000
#define LVM_GETITEMCOUNT (LVM_FIRST+4)
#define LVM_DELETEITEM (LVM_FIRST+8)
#define LVM_DELETEALLITEMS (LVM_FIRST+9)
#define LVM_GETNEXTITEM (LVM_FIRST+12)
#define LVM_ENSUREVISIBLE (LVM_FIRST+19)
#define LVM_GETCOLUMNWIDTH (LVM_FIRST+29)
#define LVM_SETCOLUMNWIDTH (LVM_FIRST+30)
#define LVM_GETSELECTEDCOUNT (LVM_FIRST+50)
#define LVM_SETSELECTIONMARK (LVM_FIRST+67)
#define LVM_GETSELECTIONMARK (LVM_FIRST+66)
#define LVM_GETCOLUMNW (LVM_FIRST+95)
#define LVM_SETCOLUMNW (LVM_FIRST+96)
#define LVM_INSERTCOLUMNW (LVM_FIRST+97)
#define LVM_DELETECOLUMN (LVM_FIRST+28)
#define LVM_GETITEMTEXTW (LVM_FIRST+115)
#define LVM_SETITEMTEXTW (LVM_FIRST+116)
#define LVM_SETEXTENDEDLISTVIEWSTYLE (LVM_FIRST+54)
#define LVM_GETEXTENDEDLISTVIEWSTYLE (LVM_FIRST+55)
#define LVM_GETITEMW (LVM_FIRST+75)
#define LVM_SETITEMW (LVM_FIRST+76)
#define LVM_INSERTITEMW (LVM_FIRST+77)
#define TV_FIRST 0x1100
#define TVM_DELETEITEM (TV_FIRST+1)
#define TVM_EXPAND (TV_FIRST+2)
#define TVM_GETCOUNT (TV_FIRST+5)
#define TVM_SETINDENT (TV_FIRST+7)
#define TVM_GETINDENT (TV_FIRST+6)
#define TVM_GETNEXTITEM (TV_FIRST+10)
#define TVM_SELECTITEM (TV_FIRST+11)
#define TVM_GETITEMW (TV_FIRST+62)
#define TVM_SETITEMW (TV_FIRST+63)
#define TVM_INSERTITEMW (TV_FIRST+50)
#define TVGN_ROOT 0
#define TVGN_NEXT 1
#define TVGN_PARENT 3
#define TVGN_CHILD 4
#define TVGN_CARET 9
#define TVE_EXPAND 2
#define TB_BUTTONSTRUCTSIZE (WM_USER+30)
#define TB_ADDBUTTONSW (WM_USER+68)
#define TB_BUTTONCOUNT (WM_USER+24)
#define TB_GETBUTTON (WM_USER+23)
#define TB_ENABLEBUTTON (WM_USER+1)
#define TB_CHECKBUTTON (WM_USER+2)
#define TB_HIDEBUTTON (WM_USER+4)
#define TB_GETSTATE (WM_USER+18)
#define TB_SETSTATE (WM_USER+17)
#define HDM_FIRST 0x1200
#define HDM_GETITEMCOUNT (HDM_FIRST+0)
#define HDM_INSERTITEMW (HDM_FIRST+10)
#define HDM_DELETEITEM (HDM_FIRST+2)
#define HDM_GETITEMW (HDM_FIRST+11)
#define HDM_SETITEMW (HDM_FIRST+12)
#define TBM_GETPOS WM_USER
#define TBM_GETRANGEMIN (WM_USER+1)
#define TBM_GETRANGEMAX (WM_USER+2)
#define TBM_SETPOS (WM_USER+5)
#define TBM_SETRANGE (WM_USER+6)
#define TBM_SETRANGEMIN (WM_USER+7)
#define TBM_SETRANGEMAX (WM_USER+8)
#define TBM_SETLINESIZE (WM_USER+23)
#define TBM_GETLINESIZE (WM_USER+24)
#define COLOR_BTNFACE 15
#define COLOR_HIGHLIGHT 13
#define CLR_NONE 0xffffffffu
typedef struct {int left,top,right,bottom;} RECT;
typedef struct {int x,y;} POINT;
typedef struct {UINT style; LRESULT(CB*proc)(HWND,UINT,WPARAM,LPARAM); int ce,we; void*inst,*icon,*cursor,*brush; const WCHAR*menu,*name;} WNDCLASSW;
typedef struct {HWND hwndFrom; uintptr_t idFrom; UINT code;} NMHDR;
typedef struct {UINT mask;int iItem,iSubItem;UINT state,stateMask;WCHAR*pszText;int cchTextMax,iImage;LPARAM lParam;int iIndent;} LVITEMW;
typedef struct {UINT mask,dwState,dwStateMask;WCHAR*pszText;int cchTextMax,iImage;LPARAM lParam;} TCITEMW;
typedef struct {UINT mask;int fmt,cx;WCHAR*pszText;int cchTextMax,iSubItem,iImage;LPARAM lParam;} LVCOLUMNW;
typedef struct {UINT mask;void*hItem;UINT state,stateMask;WCHAR*pszText;int cchTextMax,iImage,iSelectedImage,cChildren;LPARAM lParam;} TVITEMW;
typedef struct {void*hParent,*hInsertAfter;TVITEMW item;} TVINSERTSTRUCTW;
typedef struct {int iBitmap,idCommand;uint8_t fsState,fsStyle,res[2];uintptr_t data;intptr_t iString;} TBBUTTON;
typedef struct {int fmt,cx;WCHAR*pszText;int cchTextMax,iImage;LPARAM lParam;} HDITEMW;
typedef struct {UINT cbSize,dwICC;} INITCOMMONCONTROLSEX;
typedef struct {void*lpCreateParams;HANDLE hInstance,hMenu,hwndParent;int cy,cx,y,x;LONG style;const WCHAR*lpszName,*lpszClass;DWORD dwExStyle;} CREATESTRUCTW;
typedef struct {UINT cbSize,uFlags;HWND hwnd;uintptr_t uId;RECT rect;HANDLE hinst;WCHAR*lpszText;LPARAM lParam;void*reserved;} TOOLINFOW;
typedef struct {UINT cbSize,dwMajorVersion,dwMinorVersion,dwBuildNumber,dwPlatformID;} DLLVERSIONINFO;
typedef struct {int bmType,bmWidth,bmHeight,bmWidthBytes;uint16_t bmPlanes,bmBitsPixel;void*bmBits;} BITMAP;
typedef struct {HDC hdc;BOOL fErase;RECT rcPaint;BOOL fRestore,fIncUpdate;uint8_t rgbReserved[32];} PAINTSTRUCT;
extern IMP BOOL RegisterClassW(const WNDCLASSW*);
extern IMP LRESULT DefWindowProcW(HWND,UINT,WPARAM,LPARAM);
extern IMP LRESULT SendMessageW(HWND,UINT,WPARAM,LPARAM);
extern IMP BOOL InvalidateRect(HWND,const RECT*,BOOL);
extern IMP BOOL GetClientRect(HWND,RECT*);
extern IMP HDC BeginPaint(HWND,PAINTSTRUCT*);
extern IMP BOOL EndPaint(HWND,const PAINTSTRUCT*);
extern IMP int FillRect(HDC,const RECT*,HANDLE);
extern IMP BOOL TextOutW(HDC,int,int,const WCHAR*,int);
extern IMP HANDLE CreateSolidBrush(COLORREF);
extern IMP BOOL DeleteObject(HGDIOBJ);
extern IMP BOOL SetPixelV(HDC,int,int,COLORREF);
extern IMP int GetObjectW(HGDIOBJ,int,void*);
extern IMP LONG GetBitmapBits(HBITMAP,LONG,void*);
extern IMP HBITMAP CreateBitmap(int,int,UINT,UINT,const void*);
extern IMP BOOL GetIconInfo(HANDLE,void*);
extern IMP HANDLE LoadImageW(HANDLE,const WCHAR*,UINT,int,int,UINT);
extern IMP BOOL DestroyIcon(HANDLE);
extern IMP BOOL DestroyCursor(HANDLE);
extern IMP DWORD GetSysColor(int);
extern IMP LONG GetWindowLongW(HWND,int);
extern IMP HWND GetParent(HWND);
void *memcpy(void*d,const void*s,size_t n){uint8_t*a=d;const uint8_t*b=s;for(size_t i=0;i<n;i++)a[i]=b[i];return d;}
void *memset(void*d,int v,size_t n){uint8_t*a=d;for(size_t i=0;i<n;i++)a[i]=(uint8_t)v;return d;}
void *memmove(void*d,const void*s,size_t n){uint8_t*a=d;const uint8_t*b=s;if(a<b)for(size_t i=0;i<n;i++)a[i]=b[i];else if(a>b)for(size_t i=n;i;i--)a[i-1]=b[i-1];return d;}
static void z(void*p,size_t n){uint8_t*q=p;while(n--)*q++=0;}
static size_t wl(const WCHAR*s){size_t n=0;if(s)while(s[n])n++;return n;}
static void wc(WCHAR*d,const WCHAR*s,int n){int i=0;if(s)for(;i<n-1&&s[i];i++)d[i]=s[i];if(n)d[i]=0;}
static void txt(HDC d,int x,int y,const WCHAR*s){if(s)TextOutW(d,x,y,s,(int)wl(s));}
#define N 32
#define I 128
typedef struct {int used,type,min,max,pos,step,bar,bk,sel,top,ex,indent,np,parts[8],simple,count,ncols,cols[16],ntb,active,ntools,maxwidth;DWORD style;struct {HWND hwnd;uintptr_t id;WCHAR text[128];} tools[16];HWND hwnd;WCHAR text[I][96];LPARAM data[I];int parent[I],expanded[I],image[I];WCHAR sub[I][16][96],coltext[16][96];HWND buddy;TBBUTTON tb[64];} S;
static S st[N];
static S*get(HWND h,int type,int create){for(int i=0;i<N;i++)if(st[i].used&&st[i].hwnd==h)return &st[i];if(!create)return 0;for(int i=0;i<N;i++)if(!st[i].used){S*p=&st[i];z(p,sizeof(*p));p->used=1;p->hwnd=h;p->type=type;p->min=0;p->max=100;p->step=1;p->bar=0x00a000;p->bk=GetSysColor(COLOR_BTNFACE);p->sel=-1;p->indent=18;if(type==2){p->np=1;p->parts[0]=-1;}for(int j=0;j<I;j++)p->parent[j]=-1;return p;}return 0;}
static void notify(HWND h,UINT code){HWND parent=GetParent(h);NMHDR n={h,(uintptr_t)GetWindowLongW(h,GWL_ID),code};if(parent)SendMessageW(parent,WM_NOTIFY,n.idFrom,(LPARAM)&n);}
static void fill(HDC d,int l,int t,int r,int b,COLORREF c){RECT q={l,t,r,b};HANDLE h=CreateSolidBrush(c);if(h){FillRect(d,&q,h);DeleteObject(h);}}
static void draw(HWND h,S*p,HDC d){RECT r;GetClientRect(h,&r);int w=r.right,hh=r.bottom;fill(d,0,0,w,hh,p->bk);if(p->type==1){int range=p->max-p->min;if(range<1)range=1;int n=(p->pos-p->min)*((p->style&4)?hh:w)/range;if(n<0)n=0;if(n>w)n=w;if(p->style&4)fill(d,2,hh-n,w-2,hh-2,p->bar);else fill(d,2,2,n,hh-2,p->bar);}else if(p->type==2){int x=0;for(int i=0;i<(p->simple?1:p->np);i++){int e=p->simple?w:p->parts[i];if(e<0)e=w;if(e>x){txt(d,x+4,3,p->text[i]);x=e;}}}else if(p->type==3){int cw=w/(p->count?p->count:1);for(int i=0;i<p->count;i++){if(i==p->sel)fill(d,i*cw,0,(i+1)*cw,hh,GetSysColor(COLOR_HIGHLIGHT));txt(d,i*cw+6,5,p->text[i]);}}else if(p->type==4){int head=p->ncols?22:0;if(p->ncols){int x=0;for(int c=0;c<p->ncols;c++){int e=x+p->cols[c];txt(d,x+4,4,p->coltext[c]);fill(d,e-1,0,e,hh,0x808080);x=e;}}for(int i=0;i<p->count;i++){int y=head+i*22-p->top*22;if(y<head-22||y>=hh)continue;if(i==p->sel)fill(d,0,y,w,y+22,GetSysColor(COLOR_HIGHLIGHT));if(p->ncols){int x=0;for(int c=0;c<p->ncols;c++){txt(d,x+4,y+4,p->sub[i][c]);x+=p->cols[c];}}else txt(d,4,y+4,p->text[i]);}}else if(p->type==5){int y=2;for(int i=0;i<p->count;i++){int dep=0,k=p->parent[i],hidden=0;while(k>=0&&k<p->count&&dep<12){if(!p->expanded[k])hidden=1;dep++;k=p->parent[k];}if(hidden)continue;txt(d,4+dep*p->indent,y+3,p->expanded[i]?L"−":L"+");txt(d,20+dep*p->indent,y+3,p->text[i]);y+=20;}}else if(p->type==6){int x=2;for(int i=0;i<p->ntb;i++){TBBUTTON*b=&p->tb[i];if(b->fsState&8)continue;if(b->fsStyle&1){x+=8;continue;}if(b->fsState&1)fill(d,x,1,x+26,hh-1,GetSysColor(COLOR_HIGHLIGHT));WCHAR t[2]={(WCHAR)('0'+b->idCommand%10),0};txt(d,x+8,4,t);x+=28;}}else if(p->type==8){int x=0;for(int i=0;i<p->count;i++){txt(d,x+4,4,p->text[i]);x=p->cols[i];}}else if(p->type==7){if(p->active&&p->ntools)txt(d,4,4,p->tools[0].text);}else if(p->type==10){txt(d,w-16,2,L"▲");txt(d,w-16,hh/2,L"▼");}else if(p->type==9){int range=p->max-p->min;if(range<1)range=1;int x=8+(p->pos-p->min)*(w-16)/range;if(p->style&2){int y=8+(p->pos-p->min)*(hh-16)/range;fill(d,w/2-2,4,w/2+2,hh-4,0x808080);fill(d,2,y-5,w-2,y+5,GetSysColor(COLOR_BTNFACE));}else{fill(d,4,hh/2-2,w-4,hh/2+2,0x808080);fill(d,x-5,2,x+5,hh-2,GetSysColor(COLOR_BTNFACE));}}}
static LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l,int type){S*p=get(h,type,1);if(m==WM_NCDESTROY){p->used=0;return 0;}if(m==WM_DESTROY)return 0;if(m==WM_NCCREATE&&l)p->style=(DWORD)((CREATESTRUCTW*)l)->style;if(m==WM_ERASEBKGND)return 1;if(m==WM_PAINT){PAINTSTRUCT ps;HDC d=BeginPaint(h,&ps);if(d)draw(h,p,d);EndPaint(h,&ps);return 0;}
if(type==1){if(m==PBM_SETBKCOLOR){int o=p->bk;p->bk=(int)l;InvalidateRect(h,0,1);return o;}if(m==PBM_SETRANGE){int16_t*a=(int16_t*)&l;p->min=a[0];p->max=a[1];return 1;}if(m==PBM_SETRANGE32){p->min=(int)w;p->max=(int)l;return 1;}if(m==PBM_SETPOS){int o=p->pos;p->pos=(int)w;InvalidateRect(h,0,1);return o;}if(m==PBM_DELTAPOS){int o=p->pos;p->pos+=(int)w;InvalidateRect(h,0,1);return o;}if(m==PBM_SETSTEP){int o=p->step;p->step=(int)w;return o;}if(m==PBM_STEPIT){p->pos+=p->step;InvalidateRect(h,0,1);return p->pos;}if(m==PBM_GETPOS)return p->pos;if(m==PBM_SETBARCOLOR){int o=p->bar;p->bar=(int)l;InvalidateRect(h,0,1);return o;}if(m==PBM_GETRANGE){if(l){((int*)l)[0]=p->min;((int*)l)[1]=p->max;}return w?p->max:p->min;}}
if(type==2){if(m==SB_SETPARTS){p->np=(int)w;if(p->np>8)p->np=8;for(int i=0;i<p->np;i++)p->parts[i]=((int*)l)[i];InvalidateRect(h,0,1);return 1;}if(m==SB_SETTEXTW){int i=(int)(w&255);if(i<8)wc(p->text[i],(WCHAR*)l,96);InvalidateRect(h,0,1);return 1;}if(m==SB_GETPARTS){for(int i=0;i<p->np&&l;i++)((int*)l)[i]=p->parts[i];return p->np;}if(m==SB_SIMPLE){p->simple=(int)w;InvalidateRect(h,0,1);return 1;}if(m==SB_GETTEXTW){int i=(int)(w&255);if(i<8&&l)wc((WCHAR*)l,p->text[i],96);return i<8?(int)wl(p->text[i]):0;}}
if(type==3){if(m==TCM_GETITEMCOUNT)return p->count;if(m==TCM_INSERTITEMW){int i=(int)w;TCITEMW*t=(TCITEMW*)l;if(!t||i<0||i>p->count||p->count>=I)return -1;for(int j=p->count;j>i;j--){wc(p->text[j],p->text[j-1],96);for(int k=0;k<16;k++)wc(p->sub[j][k],p->sub[j-1][k],96);p->data[j]=p->data[j-1];p->image[j]=p->image[j-1];}wc(p->text[i],t->pszText,96);p->data[i]=t->lParam;p->count++;if(p->sel<0)p->sel=0;InvalidateRect(h,0,1);return i;}if(m==TCM_DELETEITEM){int i=(int)w;if(i<0||i>=p->count)return 0;for(int j=i;j<p->count-1;j++){wc(p->text[j],p->text[j+1],96);for(int k=0;k<16;k++)wc(p->sub[j][k],p->sub[j+1][k],96);p->data[j]=p->data[j+1];p->image[j]=p->image[j+1];}p->count--;if(p->sel>=p->count)p->sel=p->count-1;InvalidateRect(h,0,1);return 1;}if(m==TCM_DELETEALLITEMS){p->count=0;p->sel=-1;InvalidateRect(h,0,1);return 1;}if(m==TCM_GETCURSEL)return p->sel;if(m==TCM_SETCURSEL){int o=p->sel;if((int)w>=0&&(int)w<p->count)p->sel=(int)w;InvalidateRect(h,0,1);return o;}if(m==TCM_GETITEMW||m==TCM_SETITEMW){int i=(int)w;TCITEMW*t=(TCITEMW*)l;if(!t||i<0||i>=p->count)return 0;if(m==TCM_GETITEMW){wc(t->pszText,p->text[i],t->cchTextMax);t->lParam=p->data[i];}else{wc(p->text[i],t->pszText,96);p->data[i]=t->lParam;InvalidateRect(h,0,1);}return 1;}}
if(type==4){if(m==LVM_GETITEMCOUNT)return p->count;if(m==LVM_INSERTITEMW){LVITEMW*t=(LVITEMW*)l;int i=t?t->iItem:-1;if(!t||i<0||i>p->count||p->count>=I)return -1;for(int j=p->count;j>i;j--){wc(p->text[j],p->text[j-1],96);for(int k=0;k<16;k++)wc(p->sub[j][k],p->sub[j-1][k],96);p->data[j]=p->data[j-1];p->image[j]=p->image[j-1];}wc(p->text[i],t->pszText,96);wc(p->sub[i][0],t->pszText,96);p->data[i]=t->lParam;p->image[i]=t->iImage;p->count++;InvalidateRect(h,0,1);return i;}if(m==LVM_DELETEITEM){int i=(int)w;if(i<0||i>=p->count)return 0;for(int j=i;j<p->count-1;j++){wc(p->text[j],p->text[j+1],96);for(int k=0;k<16;k++)wc(p->sub[j][k],p->sub[j+1][k],96);p->data[j]=p->data[j+1];p->image[j]=p->image[j+1];}p->count--;if(p->sel>=p->count)p->sel=-1;InvalidateRect(h,0,1);return 1;}if(m==LVM_DELETEALLITEMS){p->count=0;p->sel=-1;InvalidateRect(h,0,1);return 1;}if(m==LVM_GETITEMW||m==LVM_SETITEMW){LVITEMW*t=(LVITEMW*)l;int i=t?t->iItem:-1;if(!t||i<0||i>=p->count)return 0;if(m==LVM_GETITEMW){int sub=t->iSubItem<16?t->iSubItem:0;wc(t->pszText,p->sub[i][sub],t->cchTextMax);t->lParam=p->data[i];t->iImage=p->image[i];}else{int sub=t->iSubItem<16?t->iSubItem:0;wc(p->sub[i][sub],t->pszText,96);if(sub==0)wc(p->text[i],t->pszText,96);p->data[i]=t->lParam;p->image[i]=t->iImage;InvalidateRect(h,0,1);}return 1;}if(m==LVM_SETEXTENDEDLISTVIEWSTYLE){int o=p->ex;p->ex=(int)l;InvalidateRect(h,0,1);return o;}if(m==LVM_GETEXTENDEDLISTVIEWSTYLE)return p->ex;if(m==LVM_GETNEXTITEM)return p->sel;if(m==LVM_GETSELECTEDCOUNT)return p->sel>=0?1:0;if(m==LVM_SETSELECTIONMARK){int o=p->sel;p->sel=(int)l;return o;}if(m==LVM_GETSELECTIONMARK)return p->sel;if(m==LVM_ENSUREVISIBLE){int n=(int)w;RECT rr;GetClientRect(h,&rr);int visible=(rr.bottom-(p->ncols?22:0))/22;if(visible<1)visible=1;if(n<p->top)p->top=n;else if(n>=p->top+visible)p->top=n-visible+1;InvalidateRect(h,0,1);return 1;}if(m==LVM_INSERTCOLUMNW){LVCOLUMNW*t=(LVCOLUMNW*)l;int n=(int)w;if(!t||n<0||n>p->ncols||p->ncols>=16)return -1;for(int j=p->ncols;j>n;j--){p->cols[j]=p->cols[j-1];wc(p->coltext[j],p->coltext[j-1],96);}for(int row=0;row<p->count;row++)for(int j=15;j>n;j--)wc(p->sub[row][j],p->sub[row][j-1],96);p->cols[n]=t->cx;wc(p->coltext[n],t->pszText,96);p->ncols++;InvalidateRect(h,0,1);return n;}if(m==LVM_DELETECOLUMN){int n=(int)w;if(n<0||n>=p->ncols)return 0;for(int j=n;j<p->ncols-1;j++){p->cols[j]=p->cols[j+1];wc(p->coltext[j],p->coltext[j+1],96);}for(int row=0;row<p->count;row++)for(int j=n;j<15;j++)wc(p->sub[row][j],p->sub[row][j+1],96);p->ncols--;InvalidateRect(h,0,1);return 1;}if(m==LVM_GETCOLUMNW||m==LVM_SETCOLUMNW){LVCOLUMNW*t=(LVCOLUMNW*)l;int n=(int)w;if(!t||n<0||n>=p->ncols)return 0;if(m==LVM_GETCOLUMNW){wc(t->pszText,p->coltext[n],t->cchTextMax);t->cx=p->cols[n];}else{wc(p->coltext[n],t->pszText,96);p->cols[n]=t->cx;InvalidateRect(h,0,1);}return 1;}if(m==LVM_GETCOLUMNWIDTH){int n=(int)w;return n>=0&&n<p->ncols?p->cols[n]:0;}if(m==LVM_SETCOLUMNWIDTH){int n=(int)w;if(n<0||n>=p->ncols)return 0;p->cols[n]=(int)l;InvalidateRect(h,0,1);return 1;}if(m==LVM_GETITEMTEXTW||m==LVM_SETITEMTEXTW){LVITEMW*t=(LVITEMW*)l;if(!t||t->iItem<0||t->iItem>=p->count||t->iSubItem<0||t->iSubItem>=16)return 0;if(m==LVM_GETITEMTEXTW){wc(t->pszText,p->sub[t->iItem][t->iSubItem],t->cchTextMax);return (int)wl(p->sub[t->iItem][t->iSubItem]);}wc(p->sub[t->iItem][t->iSubItem],t->pszText,96);InvalidateRect(h,0,1);return 1;}}
if(type==5){if(m==TVM_GETCOUNT)return p->count;if(m==TVM_SETINDENT){p->indent=(int)w;return 1;}if(m==TVM_GETINDENT)return p->indent;if(m==TVM_INSERTITEMW){TVINSERTSTRUCTW*t=(TVINSERTSTRUCTW*)l;if(!t||p->count>=I)return 0;int i=p->count++;wc(p->text[i],t->item.pszText,96);p->data[i]=t->item.lParam;p->parent[i]=(int)(uintptr_t)t->hParent-1;return (LRESULT)(uintptr_t)(i+1);}if(m==TVM_DELETEITEM){int i=(int)(uintptr_t)l-1;if(i<0||i>=p->count)return 0;for(int j=i;j<p->count-1;j++){wc(p->text[j],p->text[j+1],96);p->parent[j]=p->parent[j+1];}p->count--;InvalidateRect(h,0,1);return 1;}if(m==TVM_EXPAND){int i=(int)(uintptr_t)l-1;if(i<0||i>=p->count)return 0;p->expanded[i]=((int)w&2)!=0;InvalidateRect(h,0,1);return 1;}if(m==TVM_GETNEXTITEM){int i=(int)(uintptr_t)l-1;if(w==TVGN_ROOT)return p->count?1:0;if(w==TVGN_NEXT)return i+1<p->count?i+2:0;if(w==TVGN_CHILD){for(int j=0;j<p->count;j++)if(p->parent[j]==i)return j+1;return 0;}if(w==TVGN_PARENT)return i>=0&&i<p->count?p->parent[i]+1:0;if(w==TVGN_CARET)return p->sel+1;}if(m==TVM_SELECTITEM&&w==TVGN_CARET){p->sel=(int)(uintptr_t)l-1;InvalidateRect(h,0,1);return 1;}if(m==TVM_GETITEMW||m==TVM_SETITEMW){TVITEMW*t=(TVITEMW*)l;int i=t?(int)(uintptr_t)t->hItem-1:-1;if(!t||i<0||i>=p->count)return 0;if(m==TVM_GETITEMW){wc(t->pszText,p->text[i],t->cchTextMax);t->lParam=p->data[i];}else{wc(p->text[i],t->pszText,96);p->data[i]=t->lParam;InvalidateRect(h,0,1);}return 1;}}
if(type==6){if(m==TB_BUTTONSTRUCTSIZE)return 1;if(m==TB_ADDBUTTONSW){int n=(int)w;if(n<0||n>64-p->ntb)return 0;TBBUTTON*b=(TBBUTTON*)l;for(int i=0;i<n;i++)p->tb[p->ntb++]=b[i];InvalidateRect(h,0,1);return 1;}if(m==TB_BUTTONCOUNT)return p->ntb;if(m==TB_GETBUTTON){int i=(int)w;if(i<0||i>=p->ntb)return 0;*(TBBUTTON*)l=p->tb[i];return 1;}if(m==TB_GETSTATE||m==TB_SETSTATE||m==TB_ENABLEBUTTON||m==TB_CHECKBUTTON||m==TB_HIDEBUTTON){for(int i=0;i<p->ntb;i++)if(p->tb[i].idCommand==(int)w){int old=p->tb[i].fsState;if(m==TB_GETSTATE)return old;if(m==TB_SETSTATE)p->tb[i].fsState=(uint8_t)l;else if(m==TB_ENABLEBUTTON){if(l)p->tb[i].fsState|=4;else p->tb[i].fsState&=~4;}else if(m==TB_CHECKBUTTON){if(l)p->tb[i].fsState|=1;else p->tb[i].fsState&=~1;}else{if(l)p->tb[i].fsState|=8;else p->tb[i].fsState&=~8;}InvalidateRect(h,0,1);return old;}return 0;}}
if(type==8){if(m==HDM_GETITEMCOUNT)return p->count;if(m==HDM_INSERTITEMW){HDITEMW*t=(HDITEMW*)l;int i=(int)w;if(!t||i<0||i>p->count||p->count>=16)return -1;for(int j=p->count;j>i;j--){wc(p->text[j],p->text[j-1],96);p->cols[j]=p->cols[j-1];}wc(p->text[i],t->pszText,96);p->cols[i]=t->cx;p->count++;InvalidateRect(h,0,1);return i;}if(m==HDM_DELETEITEM){int i=(int)w;if(i<0||i>=p->count)return 0;for(int j=i;j<p->count-1;j++){wc(p->text[j],p->text[j+1],96);p->cols[j]=p->cols[j+1];}p->count--;InvalidateRect(h,0,1);return 1;}if(m==HDM_GETITEMW||m==HDM_SETITEMW){HDITEMW*t=(HDITEMW*)l;int i=(int)w;if(!t||i<0||i>=p->count)return 0;if(m==HDM_GETITEMW){wc(t->pszText,p->text[i],t->cchTextMax);t->cx=p->cols[i];}else{wc(p->text[i],t->pszText,96);p->cols[i]=t->cx;InvalidateRect(h,0,1);}return 1;}}
if(type==7){if(m==TTM_ADDTOOLW){TOOLINFOW*t=(TOOLINFOW*)l;if(!t||p->ntools>=16)return 0;int n=p->ntools++;p->tools[n].hwnd=t->hwnd;p->tools[n].id=t->uId;wc(p->tools[n].text,t->lpszText,128);return 1;}if(m==TTM_DELTOOLW){TOOLINFOW*t=(TOOLINFOW*)l;if(!t)return 0;for(int i=0;i<p->ntools;i++)if(p->tools[i].hwnd==t->hwnd&&p->tools[i].id==t->uId){for(int j=i;j<p->ntools-1;j++)p->tools[j]=p->tools[j+1];p->ntools--;return 1;}return 0;}if(m==TTM_SETTOOLINFOW||m==TTM_UPDATETIPTEXTW){TOOLINFOW*t=(TOOLINFOW*)l;if(!t)return 0;for(int i=0;i<p->ntools;i++)if(p->tools[i].hwnd==t->hwnd&&p->tools[i].id==t->uId){wc(p->tools[i].text,t->lpszText,128);InvalidateRect(h,0,1);return 1;}return 0;}if(m==TTM_GETTOOLINFOW||m==TTM_GETCURRENTTOOLW){TOOLINFOW*t=(TOOLINFOW*)l;if(!t)return 0;for(int i=0;i<p->ntools;i++)if((m==TTM_GETCURRENTTOOLW&&i==0)||(p->tools[i].hwnd==t->hwnd&&p->tools[i].id==t->uId)){wc(t->lpszText,p->tools[i].text,128);t->hwnd=p->tools[i].hwnd;t->uId=p->tools[i].id;return 1;}return 0;}if(m==TTM_TRACKACTIVATE){p->active=(int)w;InvalidateRect(h,0,1);return 1;}if(m==TTM_POP){p->active=0;InvalidateRect(h,0,1);return 1;}if(m==TTM_SETMAXTIPWIDTH){int o=p->maxwidth;p->maxwidth=(int)l;return o;}if(m==TTM_UPDATE)return InvalidateRect(h,0,1);}
if(type==10){if(m==UDM_GETPOS)return p->pos;if(m==UDM_SETPOS){int o=p->pos;p->pos=(int)l;if(p->pos<p->min)p->pos=p->min;if(p->pos>p->max)p->pos=p->max;InvalidateRect(h,0,1);return o;}if(m==UDM_SETRANGE){p->max=(int)(short)(w&65535);p->min=(int)(short)(w>>16);return 1;}if(m==UDM_GETRANGE){if(l){((int*)l)[0]=p->max;((int*)l)[1]=p->min;}return 1;}if(m==UDM_SETBUDDY){HWND o=p->buddy;p->buddy=(HWND)l;return (LRESULT)o;}if(m==UDM_GETBUDDY)return (LRESULT)p->buddy;if(m==UDM_SETBASE){int o=p->step;p->step=(int)w;return o;}if(m==UDM_GETBASE)return p->step;}
if(type==10){if(m==UDM_GETPOS)return p->pos;if(m==UDM_SETPOS){int o=p->pos;p->pos=(int)l;if(p->pos<p->min)p->pos=p->min;if(p->pos>p->max)p->pos=p->max;InvalidateRect(h,0,1);return o;}if(m==UDM_SETRANGE){p->max=(int)(short)(w&65535);p->min=(int)(short)(w>>16);return 1;}if(m==UDM_GETRANGE){if(l){((int*)l)[0]=p->max;((int*)l)[1]=p->min;}return 1;}if(m==UDM_SETBUDDY){HWND o=p->buddy;p->buddy=(HWND)l;return (LRESULT)o;}if(m==UDM_GETBUDDY)return (LRESULT)p->buddy;if(m==UDM_SETBASE){int o=p->step;p->step=(int)w;return o;}if(m==UDM_GETBASE)return p->step;}
if(type==9){if(m==TBM_GETPOS)return p->pos;if(m==TBM_SETPOS){int o=p->pos;p->pos=(int)l;InvalidateRect(h,0,1);return o;}if(m==TBM_SETRANGE){p->min=(int)(short)(w&65535);p->max=(int)(short)(w>>16);InvalidateRect(h,0,1);return 1;}if(m==TBM_SETRANGEMIN){p->min=(int)l;InvalidateRect(h,0,1);return 1;}if(m==TBM_SETRANGEMAX){p->max=(int)l;InvalidateRect(h,0,1);return 1;}if(m==TBM_GETRANGEMIN)return p->min;if(m==TBM_GETRANGEMAX)return p->max;if(m==TBM_SETLINESIZE){int o=p->step;p->step=(int)l;return o;}if(m==TBM_GETLINESIZE)return p->step;}
if(m==WM_LBUTTONDOWN){int x=(int)(short)(l&65535),y=(int)(short)(l>>16);if(type==3&&p->count){RECT r;GetClientRect(h,&r);p->sel=x/(r.right/(p->count?p->count:1));if(p->sel>=p->count)p->sel=p->count-1;InvalidateRect(h,0,1);notify(h,TCN_SELCHANGE);}if(type==4&&y>=0){p->sel=y/22+p->top;if(p->sel>=p->count)p->sel=-1;InvalidateRect(h,0,1);notify(h,LVN_ITEMCHANGED);}if(type==5&&p->count){int n=y/20;if(n>=0&&n<p->count){p->sel=n;InvalidateRect(h,0,1);notify(h,TVN_SELCHANGEDW);}}if(type==6){int n=x/28;if(n>=0&&n<p->ntb&&!(p->tb[n].fsState&8)&&(p->tb[n].fsState&4)){HWND par=GetParent(h);if(par)SendMessageW(par,WM_COMMAND,(WPARAM)p->tb[n].idCommand,(LPARAM)h);}}if(type==10){if(y<16)p->pos++;else p->pos--;if(p->pos>p->max)p->pos=p->max;if(p->pos<p->min)p->pos=p->min;InvalidateRect(h,0,1);HWND par=(HWND)GetWindowLongW(h,GWL_HWNDPARENT);if(par)SendMessageW(par,WM_VSCROLL,0,(LPARAM)h);}if(type==9){RECT rr;GetClientRect(h,&rr);int range=p->max-p->min;if(range<1)range=1;p->pos=p->min+((p->style&2)?y*range/(rr.bottom?rr.bottom:1):x*range/(rr.right?rr.right:1));InvalidateRect(h,0,1);HWND par=(HWND)GetWindowLongW(h,GWL_HWNDPARENT);if(par)SendMessageW(par,WM_HSCROLL,0,(LPARAM)h);}return 0;}if(m==WM_KEYDOWN&&(type==3||type==4)){if(w==0x25&&p->sel>0)p->sel--;if(w==0x27&&p->sel+1<p->count)p->sel++;InvalidateRect(h,0,1);return 0;}return DefWindowProcW(h,m,w,l);}
#define WRAP(n,t) static LRESULT CALLBACK p##n(HWND h,UINT m,WPARAM w,LPARAM l){return proc(h,m,w,l,t);}
WRAP(Progress,1) WRAP(Status,2) WRAP(Tab,3) WRAP(List,4) WRAP(Tree,5) WRAP(Toolbar,6) WRAP(Tip,7) WRAP(Header,8) WRAP(Track,9) WRAP(UpDown,10)
static const WCHAR *cn[]={L"msctls_progress32",L"msctls_statusbar32",L"SysTabControl32",L"SysListView32",L"SysTreeView32",L"ToolbarWindow32",L"tooltips_class32",L"SysHeader32",L"msctls_trackbar32",L"msctls_updown32"};
static LRESULT(CB*cp[])(HWND,UINT,WPARAM,LPARAM)={pProgress,pStatus,pTab,pList,pTree,pToolbar,pTip,pHeader,pTrack,pUpDown};
API BOOL InitCommonControlsEx(const INITCOMMONCONTROLSEX*x){if(!x||x->cbSize<sizeof(*x))return 0;for(int i=0;i<10;i++){WNDCLASSW c={0,cp[i],0,0,0,0,0,0,0,cn[i]};RegisterClassW(&c);}return 1;}
API BOOL InitCommonControls(void){INITCOMMONCONTROLSEX x={sizeof(x),0xffffffffu};return InitCommonControlsEx(&x);}
API LONG DllGetVersion(DLLVERSIONINFO*v){if(!v||v->cbSize<sizeof(*v))return (LONG)0x80070057u;v->dwMajorVersion=6;v->dwMinorVersion=10;v->dwBuildNumber=0;v->dwPlatformID=2;return 0;}
API void InitMUILanguage(uint16_t x){(void)x;} API uint16_t GetMUILanguage(void){return 0x0409;}
/* Image lists keep a real copy of each bitmap's pixels; the bounded 64x64
   cell format matches the system image-list sizes used by shell/common controls. */
typedef struct {int used,cx,cy,count,bk;uint32_t pix[128][4096];} IL;
static IL ils[12];
static uint32_t mask_tmp[4096];
static IL*il(HIMAGELIST h){for(int i=0;i<12;i++)if(h==(HIMAGELIST)(uintptr_t)&ils[i]&&ils[i].used)return &ils[i];return 0;}
API HIMAGELIST ImageList_Create(int x,int y,UINT f,int n,int grow){(void)f;(void)grow;if(x<1||y<1||x>64||y>64||n<0||n>128)return 0;for(int i=0;i<12;i++)if(!ils[i].used){IL*p=&ils[i];z(p,sizeof(*p));p->used=1;p->cx=x;p->cy=y;p->bk=-1;return (HIMAGELIST)(uintptr_t)p;}return 0;}
API BOOL ImageList_Destroy(HIMAGELIST h){IL*p=il(h);if(!p)return 0;p->used=0;return 1;}
API int ImageList_GetImageCount(HIMAGELIST h){IL*p=il(h);return p?p->count:0;}
API int ImageList_GetIconSize(HIMAGELIST h,int*x,int*y){IL*p=il(h);if(!p||!x||!y)return 0;*x=p->cx;*y=p->cy;return 1;}
API BOOL ImageList_SetIconSize(HIMAGELIST h,int x,int y){IL*p=il(h);if(!p||x<1||y<1||x>64||y>64)return 0;p->cx=x;p->cy=y;return 1;}
API COLORREF ImageList_SetBkColor(HIMAGELIST h,COLORREF c){IL*p=il(h);if(!p)return CLR_NONE;int o=p->bk;p->bk=(int)c;return (COLORREF)o;}
API COLORREF ImageList_GetBkColor(HIMAGELIST h){IL*p=il(h);return p?(COLORREF)p->bk:CLR_NONE;}
API int ImageList_Add(HIMAGELIST h,HBITMAP b,HBITMAP mask){(void)mask;IL*p=il(h);if(!p||!b||p->count>=128)return -1;BITMAP bm;if(!GetObjectW(b,sizeof(bm),&bm)||bm.bmWidth!=p->cx||bm.bmHeight!=p->cy)return -1;int bytes=p->cx*p->cy*4;GetBitmapBits(b,bytes,p->pix[p->count]);return p->count++;}
API int ImageList_AddMasked(HIMAGELIST h,HBITMAP b,COLORREF c){IL*p=il(h);if(!p)return -1;int n=ImageList_Add(h,b,0);if(n>=0){p->bk=(int)c;for(int j=0;j<p->cx*p->cy;j++)if((p->pix[n][j]&0x00ffffffu)==(c&0x00ffffffu))p->pix[n][j]=0x01000000u;}return n;}
API int ImageList_Replace(HIMAGELIST h,int n,HBITMAP b,HBITMAP mask){(void)mask;IL*p=il(h);if(!p||n<0||n>=p->count||!b)return 0;GetBitmapBits(b,p->cx*p->cy*4,p->pix[n]);return 1;}
typedef struct {BOOL fIcon;DWORD xHotspot,yHotspot;HBITMAP hbmMask,hbmColor;} ICONINFO;
static uint32_t icon_tmp[65536];
API int ImageList_ReplaceIcon(HIMAGELIST h,int n,HANDLE icon){IL*p=il(h);if(!p||!icon)return -1;if(n<0)n=p->count;if(n<0||n>=128)return -1;ICONINFO ii;if(!GetIconInfo(icon,&ii))return -1;HBITMAP b=ii.hbmColor?ii.hbmColor:ii.hbmMask;BITMAP bm;int ok=0;if(b&&GetObjectW(b,sizeof(bm),&bm)&&bm.bmWidth>0&&bm.bmHeight>0&&bm.bmWidth<=256&&bm.bmHeight<=256){int bytes=bm.bmWidth*bm.bmHeight*4;if(GetBitmapBits(b,bytes,icon_tmp)==bytes){for(int y=0;y<p->cy;y++)for(int x=0;x<p->cx;x++){int sx=x*bm.bmWidth/p->cx,sy=y*bm.bmHeight/p->cy;uint32_t v=icon_tmp[sy*bm.bmWidth+sx];if(ii.hbmMask&&!ii.hbmColor&&v)p->pix[n][y*p->cx+x]=0x01000000u;else p->pix[n][y*p->cx+x]=v;}ok=1;}}if(ii.hbmColor)DeleteObject(ii.hbmColor);if(ii.hbmMask)DeleteObject(ii.hbmMask);if(!ok)return -1;if(n>=p->count)p->count=n+1;return n;}
API int ImageList_Remove(HIMAGELIST h,int n){IL*p=il(h);if(!p)return 0;if(n==-1){p->count=0;return 1;}if(n<0||n>=p->count)return 0;for(int i=n;i<p->count-1;i++)for(int j=0;j<p->cx*p->cy;j++)p->pix[i][j]=p->pix[i+1][j];p->count--;return 1;}
API HIMAGELIST ImageList_LoadImageW(HANDLE inst,const WCHAR*name,int cx,int grow,COLORREF mask,UINT type,UINT flags){if(cx<1||cx>64)return 0;HIMAGELIST h=ImageList_Create(cx,cx,0,0,grow);if(!h)return 0;HANDLE image=LoadImageW(inst,name,type,cx,cx,flags);if(!image){ImageList_Destroy(h);return 0;}int n=type==0?ImageList_AddMasked(h,(HBITMAP)image,mask):ImageList_ReplaceIcon(h,-1,image);if(type==0)DeleteObject((HGDIOBJ)image);else if(type==1)DestroyIcon(image);else if(type==2)DestroyCursor(image);if(n<0){ImageList_Destroy(h);return 0;}return h;}
API BOOL ImageList_Draw(HIMAGELIST h,int n,HDC d,int x,int y,UINT style){(void)style;IL*p=il(h);if(!p||n<0||n>=p->count||!d)return 0;for(int yy=0;yy<p->cy;yy++)for(int xx=0;xx<p->cx;xx++){uint32_t c=p->pix[n][yy*p->cx+xx];if(c!=0x01000000u)SetPixelV(d,x+xx,y+yy,c);}return 1;}
typedef struct {HBITMAP hbmImage,hbmMask;int unused1,unused2;RECT rcImage;} IMAGEINFO;
API BOOL ImageList_GetImageInfo(HIMAGELIST h,int n,IMAGEINFO*out){IL*p=il(h);if(!p||n<0||n>=p->count||!out)return 0;z(out,sizeof(*out));out->hbmImage=CreateBitmap(p->cx,p->cy,1,32,p->pix[n]);out->rcImage=(RECT){0,0,p->cx,p->cy};return out->hbmImage!=0;}
API BOOL ImageList_DrawEx(HIMAGELIST h,int n,HDC d,int x,int y,int dx,int dy,COLORREF bk,COLORREF fg,UINT style){(void)fg;IL*p=il(h);if(!p||n<0||n>=p->count||!d)return 0;int cw=dx>0&&dx<p->cx?dx:p->cx,ch=dy>0&&dy<p->cy?dy:p->cy;if(bk!=CLR_NONE)fill(d,x,y,x+cw,y+ch,bk);for(int yy=0;yy<ch;yy++)for(int xx=0;xx<cw;xx++){uint32_t v=p->pix[n][yy*p->cx+xx];if(v!=0x01000000u)SetPixelV(d,x+xx,y+yy,v);}return 1;}
API int ImageList_SetImageCount(HIMAGELIST h,UINT n){IL*p=il(h);if(!p||n>128)return 0;p->count=(int)n;return 1;}
API HIMAGELIST ImageList_Duplicate(HIMAGELIST h){IL*p=il(h);if(!p)return 0;HIMAGELIST q=ImageList_Create(p->cx,p->cy,0,0,0);IL*n=il(q);if(n){n->count=p->count;n->bk=p->bk;for(int i=0;i<p->count;i++)for(int j=0;j<p->cx*p->cy;j++)n->pix[i][j]=p->pix[i][j];}return q;}
API HIMAGELIST ListView_GetImageList(HWND h,int t){return (HIMAGELIST)SendMessageW(h,LVM_FIRST+2,t,0);}
API HIMAGELIST ListView_SetImageList(HWND h,HIMAGELIST i,int t){return (HIMAGELIST)SendMessageW(h,LVM_FIRST+3,t,(LPARAM)i);}
API DWORD ListView_SetExtendedListViewStyle(HWND h,DWORD s){return (DWORD)SendMessageW(h,LVM_SETEXTENDEDLISTVIEWSTYLE,0,s);}
API int ListView_GetItemCount(HWND h){return (int)SendMessageW(h,LVM_GETITEMCOUNT,0,0);}
API int ListView_InsertItemW(HWND h,LVITEMW*i){return (int)SendMessageW(h,LVM_INSERTITEMW,0,(LPARAM)i);}
API BOOL ListView_SetItemW(HWND h,LVITEMW*i){return (BOOL)SendMessageW(h,LVM_SETITEMW,0,(LPARAM)i);}
API BOOL ListView_GetItemW(HWND h,LVITEMW*i){return (BOOL)SendMessageW(h,LVM_GETITEMW,0,(LPARAM)i);}
API BOOL ListView_DeleteItem(HWND h,int i){return (BOOL)SendMessageW(h,LVM_DELETEITEM,i,0);}
API BOOL ListView_DeleteAllItems(HWND h){return (BOOL)SendMessageW(h,LVM_DELETEALLITEMS,0,0);}
API int ListView_InsertColumnW(HWND h,int i,LVCOLUMNW*c){return (int)SendMessageW(h,LVM_INSERTCOLUMNW,i,(LPARAM)c);}
API BOOL ListView_DeleteColumn(HWND h,int i){return (BOOL)SendMessageW(h,LVM_DELETECOLUMN,i,0);}
API BOOL ListView_GetColumnW(HWND h,int i,LVCOLUMNW*c){return (BOOL)SendMessageW(h,LVM_GETCOLUMNW,i,(LPARAM)c);}
API BOOL ListView_SetColumnW(HWND h,int i,LVCOLUMNW*c){return (BOOL)SendMessageW(h,LVM_SETCOLUMNW,i,(LPARAM)c);}
API int ListView_GetSelectedCount(HWND h){return (int)SendMessageW(h,LVM_GETSELECTEDCOUNT,0,0);}
API BOOL ListView_EnsureVisible(HWND h,int i,BOOL partial){return (BOOL)SendMessageW(h,LVM_ENSUREVISIBLE,i,partial);}
API int ListView_GetItemTextW(HWND h,int i,int sub,WCHAR*t,int cap){LVITEMW x={0};x.iItem=i;x.iSubItem=sub;x.pszText=t;x.cchTextMax=cap;return (int)SendMessageW(h,LVM_GETITEMTEXTW,0,(LPARAM)&x);}
API BOOL ListView_SetItemTextW(HWND h,int i,int sub,WCHAR*t){LVITEMW x={0};x.iItem=i;x.iSubItem=sub;x.pszText=t;return (BOOL)SendMessageW(h,LVM_SETITEMTEXTW,0,(LPARAM)&x);}
API int TabCtrl_GetItemCount(HWND h){return (int)SendMessageW(h,TCM_GETITEMCOUNT,0,0);}
API int TabCtrl_InsertItemW(HWND h,int i,TCITEMW*t){return (int)SendMessageW(h,TCM_INSERTITEMW,i,(LPARAM)t);}
API BOOL TabCtrl_DeleteItem(HWND h,int i){return (BOOL)SendMessageW(h,TCM_DELETEITEM,i,0);}
API int TabCtrl_GetCurSel(HWND h){return (int)SendMessageW(h,TCM_GETCURSEL,0,0);}
API int TabCtrl_SetCurSel(HWND h,int i){return (int)SendMessageW(h,TCM_SETCURSEL,i,0);}
API BOOL TabCtrl_GetItemW(HWND h,int i,TCITEMW*t){return (BOOL)SendMessageW(h,TCM_GETITEMW,i,(LPARAM)t);}
API BOOL TabCtrl_SetItemW(HWND h,int i,TCITEMW*t){return (BOOL)SendMessageW(h,TCM_SETITEMW,i,(LPARAM)t);}
API void*TreeView_InsertItemW(HWND h,TVINSERTSTRUCTW*i){return (void*)SendMessageW(h,TVM_INSERTITEMW,0,(LPARAM)i);}
API int TreeView_GetCount(HWND h){return (int)SendMessageW(h,TVM_GETCOUNT,0,0);}
API BOOL TreeView_DeleteItem(HWND h,void*i){return (BOOL)SendMessageW(h,TVM_DELETEITEM,0,(LPARAM)i);}
API BOOL TreeView_Expand(HWND h,void*i,UINT a){return (BOOL)SendMessageW(h,TVM_EXPAND,a,(LPARAM)i);}
API void*TreeView_GetSelection(HWND h){return (void*)SendMessageW(h,TVM_GETNEXTITEM,TVGN_CARET,0);}
API BOOL TreeView_SelectItem(HWND h,void*i){return (BOOL)SendMessageW(h,TVM_SELECTITEM,TVGN_CARET,(LPARAM)i);}
API BOOL TreeView_GetItemW(HWND h,TVITEMW*i){return (BOOL)SendMessageW(h,TVM_GETITEMW,0,(LPARAM)i);}
API BOOL TreeView_SetItemW(HWND h,TVITEMW*i){return (BOOL)SendMessageW(h,TVM_SETITEMW,0,(LPARAM)i);}
API int Header_GetItemCount(HWND h){return (int)SendMessageW(h,HDM_GETITEMCOUNT,0,0);}
API int Header_InsertItemW(HWND h,int i,HDITEMW*t){return (int)SendMessageW(h,HDM_INSERTITEMW,i,(LPARAM)t);}
API BOOL Header_DeleteItem(HWND h,int i){return (BOOL)SendMessageW(h,HDM_DELETEITEM,i,0);}
API BOOL Header_GetItemW(HWND h,int i,HDITEMW*t){return (BOOL)SendMessageW(h,HDM_GETITEMW,i,(LPARAM)t);}
API BOOL Header_SetItemW(HWND h,int i,HDITEMW*t){return (BOOL)SendMessageW(h,HDM_SETITEMW,i,(LPARAM)t);}
API int ToolBar_ButtonCount(HWND h){return (int)SendMessageW(h,TB_BUTTONCOUNT,0,0);}
API BOOL ToolBar_GetButton(HWND h,int i,TBBUTTON*b){return (BOOL)SendMessageW(h,TB_GETBUTTON,i,(LPARAM)b);}
API BOOL ToolBar_EnableButton(HWND h,int id,BOOL b){return (BOOL)SendMessageW(h,TB_ENABLEBUTTON,id,b);}
API BOOL ToolBar_CheckButton(HWND h,int id,BOOL b){return (BOOL)SendMessageW(h,TB_CHECKBUTTON,id,b);}
API BOOL ToolBar_HideButton(HWND h,int id,BOOL b){return (BOOL)SendMessageW(h,TB_HIDEBUTTON,id,b);}
API int TrackBar_GetPos(HWND h){return (int)SendMessageW(h,TBM_GETPOS,0,0);}
API void TrackBar_SetPos(HWND h,BOOL redraw,int pos){(void)redraw;SendMessageW(h,TBM_SETPOS,0,pos);}
API void TrackBar_SetRange(HWND h,BOOL redraw,short a,short b){(void)redraw;SendMessageW(h,TBM_SETRANGE,(WPARAM)(((uint16_t)a)|((uint32_t)(uint16_t)b<<16)),0);}
API BOOL ToolTip_AddToolW(HWND h,TOOLINFOW*t){return (BOOL)SendMessageW(h,TTM_ADDTOOLW,0,(LPARAM)t);}
API BOOL ToolTip_DelToolW(HWND h,TOOLINFOW*t){return (BOOL)SendMessageW(h,TTM_DELTOOLW,0,(LPARAM)t);}
API void ToolTip_TrackActivate(HWND h,BOOL b,TOOLINFOW*t){SendMessageW(h,TTM_TRACKACTIVATE,b,(LPARAM)t);}
API void ToolTip_Pop(HWND h){SendMessageW(h,TTM_POP,0,0);}
API void ToolTip_Update(HWND h){SendMessageW(h,TTM_UPDATE,0,0);}
API int UpDown_GetPos(HWND h){return (int)SendMessageW(h,UDM_GETPOS,0,0);}
API int UpDown_SetPos(HWND h,int pos){return (int)SendMessageW(h,UDM_SETPOS,0,pos);}
