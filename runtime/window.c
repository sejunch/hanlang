/* 한랭 런타임 (C): 창 그리기 (X11 + Xft). 창을 쓰는 프로그램에만 붙는다 (-lX11 -lXft).
 * Makefile 이 gcc -S 로 구워 runtime/runtime-window.s 로 (지역 라벨 .L -> .Lwn). */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xft/Xft.h>
#include <X11/keysym.h>
#include <X11/XKBlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
__attribute__((noreturn)) void __han_fail_msg(long line, const char *msg);

static Display *dpy;
static Window win;
static Pixmap pm;
static GC gc;
static XftDraw *xd;
static XftFont *font;
static XftColor xcol;
static int W, H, scr;
static unsigned long pix;

/* 실시간 창 (다시그리다 · 눌린키들 · 창닫힘) */
static int mapped, closed, frames;
static Atom wmDelete;
#define KEYMAX 64
static const char *keyq[KEYMAX];      /* 눌린 키 이름 (고정 문자열) — 눌린키들 이 꺼내 감 */
static char keybuf[KEYMAX][4];        /* 글자 키는 여기에 */
static int nkeys;
#define HELDMAX 32
static char held[HELDMAX][12];        /* 지금 누르고 있는 키 이름 — (누른키들)·("위"를 누르고있나) */
static int nheld;
static int resizable, newW, newH;      /* 늘어나게 열었나 · 창이 바뀐 크기 (ConfigureNotify) */
/* 마우스 가두기 (1인칭 게임): 커서를 숨기고 창에 가둔 뒤, 움직일 때마다 창 가운데로 되돌리며 움직인 양을 모은다 */
static int grabbed, wantgrab;
static long reldx, reldy;
static Cursor blankCursor;
static int mousex, mousey, mousedown;   /* (마우스위치)·(마우스눌림) — 창 안 좌표, 왼쪽 버튼 */
void *__han_lnew(long cap);
void __han_lpush(void *list, long v);
char *__han_strdup(const char *s);
void *__han_vnew(long dim, long x, long y, long z);

static void werr(long line, const char *msg) {
    fflush(stdout);
    __han_fail_msg(line, msg);        /* thread.c: 해보다 안이면 잡히고 아니면 찍고 끝냄 */
}
static void need(long line) {
    if (!dpy) werr(line, "창을 먼저 열어야 함 (예: 창 640과 480을 열다.)");
}

static const struct { const char *n; unsigned c; } NAMES[] = {
    {"검정", 0x000000}, {"하양", 0xFFFFFF}, {"흰색", 0xFFFFFF}, {"검은색", 0x000000},
    {"빨강", 0xE53935}, {"주황", 0xFB8C00}, {"노랑", 0xFDD835}, {"초록", 0x43A047},
    {"파랑", 0x1E88E5}, {"남색", 0x3949AB}, {"보라", 0x8E24AA}, {"분홍", 0xF06292},
    {"갈색", 0x6D4C41}, {"회색", 0x9E9E9E}, {"연회색", 0xE0E0E0}, {"하늘", 0x4FC3F7},
};

static void setrgb(unsigned c) {
    XColor x;
    x.red = ((c >> 16) & 255) * 257; x.green = ((c >> 8) & 255) * 257; x.blue = (c & 255) * 257;
    x.flags = DoRed | DoGreen | DoBlue;
    XAllocColor(dpy, DefaultColormap(dpy, scr), &x);
    pix = x.pixel;
    XSetForeground(dpy, gc, pix);
    XRenderColor rc = { x.red, x.green, x.blue, 0xFFFF };
    XftColorFree(dpy, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr), &xcol);
    XftColorAllocValue(dpy, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr), &rc, &xcol);
}

/* 창 가로와 세로를 [늘어나게] 열다. — 늘어나게(flag 1) 가 아니면 창 관리자에 크기 고정을 알림 */
void __han_wopen(long w, long h, long line, long flag) {
    if (w < 1 || h < 1 || w > 8000 || h > 8000) werr(line, "창 크기는 1~8000 이어야 함");
    if (dpy) werr(line, "창은 하나만 열 수 있음 (보여주다 로 닫은 뒤 다시 열기)");
    mapped = closed = frames = nkeys = nheld = 0;
    mousex = mousey = mousedown = 0;
    grabbed = wantgrab = 0; reldx = reldy = 0; blankCursor = 0;
    dpy = XOpenDisplay(NULL);
    if (!dpy) werr(line, "창을 띄울 화면이 없음 (DISPLAY 가 없음)");
    scr = DefaultScreen(dpy);
    W = newW = (int)w; H = newH = (int)h;
    resizable = flag != 0;
    win = XCreateSimpleWindow(dpy, RootWindow(dpy, scr), 0, 0, W, H, 0, 0, 0xFFFFFF);
    XSizeHints *hint = XAllocSizeHints();
    if (hint) {
        hint->flags = PSize | PMinSize;
        hint->width = hint->min_width = W; hint->height = hint->min_height = H;
        if (resizable) hint->min_width = hint->min_height = 1;
        else { hint->flags |= PMaxSize; hint->max_width = W; hint->max_height = H; }
        XSetWMNormalHints(dpy, win, hint);
        XFree(hint);
    }
    XStoreName(dpy, win, "한랭");
    Xutf8SetWMProperties(dpy, win, "한랭", "한랭", NULL, 0, NULL, NULL, NULL);
    pm = XCreatePixmap(dpy, win, W, H, DefaultDepth(dpy, scr));
    gc = XCreateGC(dpy, pm, 0, NULL);
    xd = XftDrawCreate(dpy, pm, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr));
    font = XftFontOpenName(dpy, scr, "sans-serif:pixelsize=15:lang=ko");
    memset(&xcol, 0, sizeof xcol);
    XRenderColor black = {0, 0, 0, 0xFFFF};
    XftColorAllocValue(dpy, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr), &black, &xcol);
    setrgb(0xFFFFFF);                                /* 하얀 도화지 */
    XFillRectangle(dpy, pm, gc, 0, 0, W, H);
    setrgb(0x000000);
}

void __han_wcolor(const char *name, long line) {
    need(line);
    for (size_t i = 0; i < sizeof NAMES / sizeof NAMES[0]; i++)
        if (strcmp(name, NAMES[i].n) == 0) { setrgb(NAMES[i].c); return; }
    if (name[0] == '#' && strlen(name) == 7) {
        char *end; unsigned long v = strtoul(name + 1, &end, 16);
        if (*end == 0) { setrgb((unsigned)v); return; }
    }
    char m[300];
    snprintf(m, sizeof m, "'%s' 는 모르는 색 (검정 하양 빨강 주황 노랑 초록 파랑 남색 보라 분홍 갈색 회색 연회색 하늘, 또는 \"#ff8800\")", name);
    werr(line, m);
}

void __han_wrect(long x, long y, long w, long h, long line) {
    need(line);
    if (w < 0) { x += w; w = -w; }
    if (h < 0) { y += h; h = -h; }
    XFillRectangle(dpy, pm, gc, (int)x, (int)y, (unsigned)w, (unsigned)h);
}
void __han_wline(long x1, long y1, long x2, long y2, long line) {
    need(line);
    XDrawLine(dpy, pm, gc, (int)x1, (int)y1, (int)x2, (int)y2);
}
void __han_wpoint(long x, long y, long line) {
    need(line);
    XDrawPoint(dpy, pm, gc, (int)x, (int)y);
}
/* 채운 삼각형 (3D 면 그리기용). 인자가 6개라 줄 번호는 못 받는다 */
void __han_wtri(long x1, long y1, long x2, long y2, long x3, long y3) {
    need(0);
    XPoint p[3] = { {(short)x1, (short)y1}, {(short)x2, (short)y2}, {(short)x3, (short)y3} };
    XFillPolygon(dpy, pm, gc, p, 3, Convex, CoordModeOrigin);
}

/* 격자를 그림으로그리다: 칸마다 0xRRGGBB 정수가 든 격자를 (0, 0) 부터 한꺼번에 (픽셀 버퍼).
 * 목록 핸들 {개수, 용량, 자료, 열 수} 를 그대로 읽는다 */
void __han_wimage(long *grid, long line) {
    need(line);
    long cols = grid[3];
    if (cols == 0) werr(line, "'그림으로그리다' 에는 격자를 줘야 함 (예: (480행 640열을 0으로 채우다))");
    long rows = grid[0] / cols;
    long *cells = (long *)grid[2];
    int w = cols < W ? (int)cols : W, h = rows < H ? (int)rows : H;
    if (w <= 0 || h <= 0) return;
    unsigned int *buf = malloc((size_t)w * h * 4);
    if (!buf) werr(line, "그림을 만들 메모리가 모자람");
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            buf[y * w + x] = (unsigned int)(cells[y * cols + x] & 0xFFFFFF);
    XImage *im = XCreateImage(dpy, DefaultVisual(dpy, scr), DefaultDepth(dpy, scr), ZPixmap, 0, (char *)buf, w, h, 32, 0);
    if (!im) { free(buf); werr(line, "그림을 만들 수 없음"); }
    XPutImage(dpy, pm, gc, im, 0, 0, 0, 0, w, h);
    XDestroyImage(im);                                 /* buf 도 같이 풀림 */
}

/* 그려내다 배율 (퍼센트, 10~100): GPU 는 도화지보다 작게 그리고, 올릴 때 쌍선형 보간으로 도화지 크기로 늘린다.
 * 칸마다 하는 계산(광선추적·레이마칭)이 배율의 제곱만큼 준다 (50% 면 1/4). 창을 열기 전에 정해도 된다 */
static int scalePct = 100;
static void scaledDims(int *rw, int *rh) {
    if (scalePct >= 100) { *rw = W; *rh = H; return; }
    int w = (int)((long)W * scalePct / 100), h = (int)((long)H * scalePct / 100);
    *rw = w < 1 ? 1 : w;
    *rh = h < 1 ? 1 : h;
}
void __han_wsetscale(long pct, long line) {
    if (pct < 10 || pct > 100) {
        char m[160];
        snprintf(m, sizeof m, "그리기배율은 10 부터 100 까지 (퍼센트) — %ld 는 안 됨", pct);
        werr(line, m);
    }
    scalePct = (int)pct;
}
long __han_wgetscale(void) { return scalePct; }

/* GPU 의 그려내다 가 쓰는 것: 그릴 크기 (너비<<32 | 높이) — 배율이 100 이 아니면 줄인 크기 */
long __han_wdims(long line) {
    need(line);
    int rw, rh;
    scaledDims(&rw, &rh);
    return ((long)rw << 32) | (long)rh;
}

/* 작게 그린 sw×sh 칸들을 W×H 버퍼로 쌍선형 보간해 늘린다. 칸 가운데끼리 맞추고 가장자리는 끝 칸을 늘린다.
 * 가중치는 0~256 고정소수점 (줄·칸마다 한 번만 셈) */
static void upscale(unsigned int *dst, const int64_t *src, int sw, int sh) {
    static int *xs, *xf, cap;
    if (cap < W) {
        free(xs); free(xf);
        xs = malloc((size_t)W * sizeof *xs); xf = malloc((size_t)W * sizeof *xf);
        cap = (xs && xf) ? W : 0;
        if (!cap) return;
    }
    for (int x = 0; x < W; x++) {
        long p = (((long)x * 2 + 1) * sw * 256) / ((long)W * 2) - 128;    /* (x + 0.5) * sw / W - 0.5, ×256 */
        if (p < 0) p = 0;
        int i = (int)(p >> 8);
        if (i >= sw - 1) { xs[x] = sw - 1; xf[x] = 0; }
        else { xs[x] = i; xf[x] = (int)(p & 255); }
    }
    for (int y = 0; y < H; y++) {
        long p = (((long)y * 2 + 1) * sh * 256) / ((long)H * 2) - 128;
        if (p < 0) p = 0;
        int j = (int)(p >> 8), fy = (int)(p & 255);
        if (j >= sh - 1) { j = sh - 1; fy = 0; }
        const int64_t *r0 = src + (long)j * sw;
        const int64_t *r1 = fy ? r0 + sw : r0;
        unsigned int *out = dst + (long)y * W;
        for (int x = 0; x < W; x++) {
            int i = xs[x], fx = xf[x], i1 = fx ? i + 1 : i;
            unsigned a = (unsigned)r0[i], b = (unsigned)r0[i1], c = (unsigned)r1[i], d = (unsigned)r1[i1];
            unsigned px = 0;
            for (int s = 0; s <= 16; s += 8) {
                int ta = (a >> s) & 255, tb = (b >> s) & 255, tc = (c >> s) & 255, td = (d >> s) & 255;
                int top = ta * 256 + (tb - ta) * fx, bot = tc * 256 + (td - tc) * fx;   /* ×256 */
                int v = (top * 256 + (bot - top) * fy + 32768) >> 16;
                px |= (unsigned)v << s;
            }
            out[x] = px;
        }
    }
}

/* 그려내다: GPU 가 칸마다 낸 0xRRGGBB(64비트 칸) 를 도화지 (0,0) 에 바로 — 한랭 목록·격자를 안 거친다.
 * XImage 는 크기가 같으면 다시 쓴다 */
void __han_wblit64(const int64_t *vals, long n, long line) {
    need(line);
    static XImage *im;
    static int iw, ih;
    if (!im || iw != W || ih != H) {
        if (im) XDestroyImage(im);
        unsigned int *buf = malloc((size_t)W * H * 4);
        if (!buf) werr(line, "그림을 만들 메모리가 모자람");
        im = XCreateImage(dpy, DefaultVisual(dpy, scr), DefaultDepth(dpy, scr), ZPixmap, 0, (char *)buf, W, H, 32, 0);
        if (!im) { free(buf); werr(line, "그림을 만들 수 없음"); }
        iw = W; ih = H;
    }
    unsigned int *buf = (unsigned int *)im->data;
    int rw, rh;
    scaledDims(&rw, &rh);
    if ((rw != W || rh != H) && n >= (long)rw * rh) {  /* 배율: 작게 그린 걸 늘려서 */
        upscale(buf, vals, rw, rh);
        XPutImage(dpy, pm, gc, im, 0, 0, 0, 0, W, H);
        return;
    }
    long cnt = (long)W * H;
    if (n < cnt) cnt = n;
    for (long i = 0; i < cnt; i++) buf[i] = (unsigned int)(vals[i] & 0xFFFFFF);
    XPutImage(dpy, pm, gc, im, 0, 0, 0, 0, W, H);
}

/* y 는 글자의 위쪽 (기준선이 아니라) — 사각형과 같은 셈법이 헷갈리지 않는다 */
void __han_wtext(const char *s, long x, long y, long line) {
    need(line);
    if (font) XftDrawStringUtf8(xd, &xcol, font, (int)x, (int)y + font->ascent, (const FcChar8 *)s, (int)strlen(s));
}

static void shot(const char *path) {                 /* 픽스맵을 PPM 으로 */
    XImage *im = XGetImage(dpy, pm, 0, 0, W, H, AllPlanes, ZPixmap);
    FILE *f = fopen(path, "wb");
    if (!f || !im) { printf("[실행 오류] 그림을 '%s' 에 저장할 수 없음\n", path); exit(1); }
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            unsigned long p = XGetPixel(im, x, y);
            unsigned char rgb[3] = { (p >> 16) & 255, (p >> 8) & 255, p & 255 };
            fwrite(rgb, 1, 3, f);
        }
    fclose(f);
    XDestroyImage(im);
}

static void closeAll(void) {
    XftDrawDestroy(xd);
    if (font) XftFontClose(dpy, font);
    XFreePixmap(dpy, pm);
    XFreeGC(dpy, gc);
    XDestroyWindow(dpy, win);
    XCloseDisplay(dpy);
    dpy = NULL;
}

static void dograb(void);
static void mapWin(void) {                         /* 창을 화면에 처음 띄움 (한 번만) */
    if (mapped) return;
    wmDelete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(dpy, win, &wmDelete, 1);
    XSelectInput(dpy, win, ExposureMask | KeyPressMask | KeyReleaseMask | StructureNotifyMask | FocusChangeMask |
                 PointerMotionMask | ButtonPressMask | ButtonReleaseMask);
    XkbSetDetectableAutoRepeat(dpy, True, NULL);   /* 꾹 누를 때 가짜 '뗌' 사건을 안 받게 */
    XMapWindow(dpy, win);
    for (;;) {
        XEvent e; XNextEvent(dpy, &e);
        if (e.type == ConfigureNotify) { newW = e.xconfigure.width; newH = e.xconfigure.height; }
        if (e.type == MapNotify) break;
    }
    mapped = 1;
    if (wantgrab) dograb();
}

/* 키 이름 — 모르는 키면 0. buf 는 글자 키 이름을 담을 곳 (2바이트 이상) */
static const char *keyName(XKeyEvent *k, char *buf) {
    KeySym s = XLookupKeysym(k, 0);
    switch (s) {
    case XK_Left: return "왼쪽";   case XK_Right: return "오른쪽";
    case XK_Up: return "위";       case XK_Down: return "아래";
    case XK_space: return "스페이스"; case XK_Return: return "엔터";
    case XK_Escape: return "esc";  case XK_BackSpace: return "지우기";
    case XK_Shift_L: case XK_Shift_R: return "시프트";
    case XK_Control_L: case XK_Control_R: return "컨트롤";
    case XK_Tab: return "탭";
    default:
        if ((s >= XK_a && s <= XK_z) || (s >= XK_0 && s <= XK_9)) { buf[0] = (char)s; buf[1] = 0; return buf; }
    }
    return 0;
}

static void pushKey(XKeyEvent *k) {
    char tmp[2];
    const char *n = keyName(k, tmp);
    if (!n) return;
    int i;
    for (i = 0; i < nheld; i++) if (strcmp(held[i], n) == 0) break;
    if (i == nheld && nheld < HELDMAX) strcpy(held[nheld++], n);
    if (nkeys >= KEYMAX) return;
    if (n == tmp) { strcpy(keybuf[nkeys], tmp); n = keybuf[nkeys]; }
    keyq[nkeys++] = n;
}

static void releaseKey(XKeyEvent *k) {
    char tmp[2];
    const char *n = keyName(k, tmp);
    if (!n) return;
    for (int i = 0; i < nheld; i++)
        if (strcmp(held[i], n) == 0) { if (i != --nheld) strcpy(held[i], held[nheld]); break; }
}

static void pump(void) {                            /* 쌓인 창 사건을 처리 (기다리지 않음) */
    if (!dpy || !mapped) return;
    while (XPending(dpy)) {
        XEvent e;
        XNextEvent(dpy, &e);
        if (e.type == Expose) XCopyArea(dpy, pm, win, gc, 0, 0, W, H, 0, 0);
        else if (e.type == ClientMessage && (Atom)e.xclient.data.l[0] == wmDelete) closed = 1;
        else if (e.type == KeyPress) pushKey(&e.xkey);
        else if (e.type == KeyRelease) releaseKey(&e.xkey);
        else if (e.type == FocusOut) {                     /* 다른 창으로 가면 뗀 걸로 (안 그러면 키가 눌린 채로 남음) */
            nheld = 0;
            if (grabbed) { XUngrabPointer(dpy, CurrentTime); grabbed = 0; }   /* 가두기도 잠깐 풂 (돌아오면 다시) */
        }
        else if (e.type == FocusIn) { if (wantgrab && !grabbed) dograb(); }
        else if (e.type == ConfigureNotify) { newW = e.xconfigure.width; newH = e.xconfigure.height; }
        else if (e.type == MotionNotify) {
            mousex = e.xmotion.x; mousey = e.xmotion.y;
            if (grabbed) {                                  /* 가운데에서 움직인 만큼 모으고 다시 가운데로 */
                int cx = (newW > 0 ? newW : W) / 2, cy = (newH > 0 ? newH : H) / 2;
                int dx = mousex - cx, dy = mousey - cy;
                if (dx || dy) {
                    reldx += dx; reldy += dy;
                    XWarpPointer(dpy, None, win, 0, 0, 0, 0, cx, cy);
                }
            }
        }
        else if (e.type == ButtonPress || e.type == ButtonRelease) {
            mousex = e.xbutton.x; mousey = e.xbutton.y;
            if (e.xbutton.button == Button1) mousedown = (e.type == ButtonPress);
        }
    }
}

/* 다시그리다: 지금까지 그린 것을 창에 보여주고 바로 돌아온다 (보여주다 와 달리 안 멈춤).
 * HAN_SCREENSHOT 이면 창 대신 HAN_FRAMES(기본 1)번째 다시그리다 의 그림을 저장하고 창닫힘 을 참으로 */
void __han_wpresent(long line) {
    need(line);
    fflush(stdout);
    const char *sp = getenv("HAN_SCREENSHOT");
    if (sp && *sp) {
        const char *fe = getenv("HAN_FRAMES");
        long limit = fe ? atol(fe) : 1;
        if (closed) return;
        if (++frames >= limit) { XSync(dpy, False); shot(sp); closed = 1; }
        return;
    }
    if (closed) return;
    mapWin();
    XCopyArea(dpy, pm, win, gc, 0, 0, W, H, 0, 0);
    XFlush(dpy);
    pump();
}

/* (창닫힘): 창의 X 를 눌렀으면 참 */
long __han_wclosed(void) {
    pump();
    return closed;
}

/* (눌린키들): 지난번 뒤로 눌린 키 이름들 (문자 목록) */
void *__han_wkeys(void) {
    pump();
    void *l = __han_lnew(nkeys > 0 ? nkeys : 1);
    for (int i = 0; i < nkeys; i++) __han_lpush(l, (long)__han_strdup(keyq[i]));
    nkeys = 0;
    return l;
}

/* (마우스위치): 마지막으로 본 마우스 자리 (평면벡터, 창 왼쪽 위가 (0, 0)). 창이 뜨기 전엔 (0, 0) */
void *__han_wmouse(void) {
    pump();
    double x = mousex, y = mousey;
    long xb, yb;
    memcpy(&xb, &x, 8); memcpy(&yb, &y, 8);
    return __han_vnew(2, xb, yb, 0);
}

/* (창크기): 지금 도화지 크기 (평면벡터). 늘어나게 연 창이 커지거나 작아졌으면 여기서 도화지를 새 크기로 바꾼다
 * (그리던 중에 바뀌면 반쯤 그린 게 날아가니까, 프로그램이 크기를 물어볼 때만). 겹치는 부분은 옮기고 새 곳은 하양 */
void *__han_wsize(long line) {
    need(line);
    pump();
    if (resizable && newW > 0 && newH > 0 && (newW != W || newH != H)) {
        Pixmap np = XCreatePixmap(dpy, win, newW, newH, DefaultDepth(dpy, scr));
        unsigned long keep = pix;
        XSetForeground(dpy, gc, WhitePixel(dpy, scr));
        XFillRectangle(dpy, np, gc, 0, 0, newW, newH);
        XSetForeground(dpy, gc, keep);
        XCopyArea(dpy, pm, np, gc, 0, 0, W < newW ? W : newW, H < newH ? H : newH, 0, 0);
        XftDrawDestroy(xd);
        XFreePixmap(dpy, pm);
        pm = np;
        W = newW; H = newH;
        xd = XftDrawCreate(dpy, pm, DefaultVisual(dpy, scr), DefaultColormap(dpy, scr));
    }
    double x = W, y = H;
    long xb, yb;
    memcpy(&xb, &x, 8); memcpy(&yb, &y, 8);
    return __han_vnew(2, xb, yb, 0);
}

static void dograb(void) {
    if (!mapped) return;                               /* 창이 뜰 때 (mapWin) 다시 한다 */
    if (!blankCursor) {
        char zero = 0;
        Pixmap p = XCreateBitmapFromData(dpy, win, &zero, 1, 1);
        XColor c; memset(&c, 0, sizeof c);
        blankCursor = XCreatePixmapCursor(dpy, p, p, &c, &c, 0, 0);
        XFreePixmap(dpy, p);
    }
    if (XGrabPointer(dpy, win, True, PointerMotionMask | ButtonPressMask | ButtonReleaseMask,
                     GrabModeAsync, GrabModeAsync, win, blankCursor, CurrentTime) == GrabSuccess) {
        grabbed = 1;
        XWarpPointer(dpy, None, win, 0, 0, 0, 0, (newW > 0 ? newW : W) / 2, (newH > 0 ? newH : H) / 2);
        XFlush(dpy);
    }
}

/* 마우스를 가두다. / 마우스를 풀다.  (HAN_SCREENSHOT 이면 아무것도 안 함) */
void __han_wgrab(long line) {
    need(line);
    const char *sp = getenv("HAN_SCREENSHOT");
    if (sp && *sp) return;
    wantgrab = 1;
    if (!grabbed) dograb();
}
void __han_wungrab(long line) {
    need(line);
    wantgrab = 0;
    if (grabbed) { XUngrabPointer(dpy, CurrentTime); grabbed = 0; XFlush(dpy); }
}

/* (마우스움직임): 지난번 뒤로 마우스가 움직인 양 (평면벡터, 픽셀). 가둬 둔 동안만 쌓인다 */
void *__han_wrel(void) {
    pump();
    double x = (double)reldx, y = (double)reldy;
    reldx = reldy = 0;
    long xb, yb;
    memcpy(&xb, &x, 8); memcpy(&yb, &y, 8);
    return __han_vnew(2, xb, yb, 0);
}

/* (마우스눌림): 왼쪽 버튼을 누르고 있으면 참 */
long __han_wmousedown(void) {
    pump();
    return mousedown;
}

/* (누른키들): 지금 누르고 있는 키 이름들 (문자 목록) */
void *__han_wheld(void) {
    pump();
    void *l = __han_lnew(nheld > 0 ? nheld : 1);
    for (int i = 0; i < nheld; i++) __han_lpush(l, (long)__han_strdup(held[i]));
    return l;
}

/* ("위"를 누르고있나): 그 키를 지금 누르고 있으면 참 */
long __han_wisheld(const char *name, long line) {
    need(line);
    pump();
    for (int i = 0; i < nheld; i++) if (strcmp(held[i], name) == 0) return 1;
    return 0;
}

/* 보여주다: 창을 띄우고 닫을 때까지(창의 X, Esc, q) 기다린다 */
void __han_wshow(long line) {
    need(line);
    fflush(stdout);
    const char *sp = getenv("HAN_SCREENSHOT");
    if (sp && *sp) { XSync(dpy, False); shot(sp); closeAll(); return; }
    if (closed) { closeAll(); return; }              /* 다시그리다 쓰다가 이미 창을 닫음 */
    mapWin();
    Atom del = wmDelete;
    XCopyArea(dpy, pm, win, gc, 0, 0, W, H, 0, 0);
    for (;;) {
        XEvent e;
        XNextEvent(dpy, &e);
        if (e.type == Expose) XCopyArea(dpy, pm, win, gc, 0, 0, W, H, 0, 0);
        else if (e.type == ClientMessage && (Atom)e.xclient.data.l[0] == del) break;
        else if (e.type == KeyPress) {
            KeySym k = XLookupKeysym(&e.xkey, 0);
            if (k == XK_Escape || k == XK_q) break;
        }
    }
    closeAll();
}
