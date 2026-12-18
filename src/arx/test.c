/* テスト用（build.bat test のときだけ）
 *  - ウィンドウ名を "ArxJP TEST" にする
 *  - TextOutW で描いた文字列を Arx_JP\drawn.txt に記録（UTF-8）
 *  - Arx_JP\cmd.txt のコマンドを毎フレーム読む:
 *      tap <DIK十進> [ms]      キーを押す
 *      down <DIK> / up <DIK>
 *      mabs <x> <y>             マウスを画面の (x,y) へ（左上へ大きく動かしてから相対移動）
 *      mrel <dx> <dy>
 *      click [ms] / rclick [ms] / dclick
 *      shot <ファイル名.bmp>    画面を保存
 *      wait <ms>
 *  - 非アクティブでも動くよう、非アクティブ化の通知を握りつぶす
 */
#ifdef AJP_TEST
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define DIRECTINPUT_VERSION 0x0700
#include <ddraw.h>
#include <dinput.h>
#include "ajp.h"

extern void *pf_DirectInputCreateEx;

static HWND g_wnd;
static char g_cmdpath[MAX_PATH];
static uint8_t g_keys[256];
static DWORD g_keyhold[256]; static uint8_t g_keyon[256];
static char g_shot[MAX_PATH];
static DWORD g_until;
static char *g_cmdbuf; static int g_spos;
/* マウス注入 */
static int g_mdx, g_mdy;           /* まだ渡していない移動量 */
static int g_mbtn[2]; static DWORD g_mbtnup[2];
static void *g_mouse;

/* ---- drawn.txt ---- */
static FILE *g_drawn;
static uint32_t g_seen[1 << 16];
static void test_drawn(const WCHAR *s, int n, int x, int y)
{
    uint32_t h = 2166136261u; int i; char u[8192]; int nb;
    for (i = 0; i < n; i++) { h ^= s[i]; h *= 16777619u; }
    if (g_seen[h & 0xffff] == h) return;
    g_seen[h & 0xffff] = h;
    if (!g_drawn) {
        char path[MAX_PATH]; sprintf(path, "%sdrawn.txt", g_dir);
        g_drawn = fopen(path, "ab");
        if (!g_drawn) return;
    }
    nb = WideCharToMultiByte(CP_UTF8, 0, s, n, u, sizeof u, 0, 0);
    fprintf(g_drawn, "%d,%d\t", x, y);
    fwrite(u, 1, nb, g_drawn); fputc('\n', g_drawn); fflush(g_drawn);
}
typedef BOOL (WINAPI *TextOutW_t)(HDC, int, int, LPCWSTR, int);
static TextOutW_t o_TextOutW;
static BOOL WINAPI hk_TextOutW(HDC dc, int x, int y, LPCWSTR s, int n)
{
    if (s && n > 0) test_drawn(s, n, x, y);
    return o_TextOutW(dc, x, y, s, n);
}

/* ---- 画面保存 ---- */
static void save_surface(IDirectDrawSurface7 *s, const char *file)
{
    DDSURFACEDESC2 d; FILE *f; int y, x;
    memset(&d, 0, sizeof d); d.dwSize = sizeof d;
    if (s->lpVtbl->Lock(s, 0, &d, DDLOCK_WAIT | DDLOCK_READONLY, 0) != DD_OK) { glog("shot: lock failed"); return; }
    f = fopen(file, "wb");
    if (f) {
        BITMAPFILEHEADER fh; BITMAPINFOHEADER ih; int W = d.dwWidth, H = d.dwHeight, bpp = d.ddpfPixelFormat.dwRGBBitCount;
        uint8_t *row = (uint8_t *)malloc(W * 3 + 4);
        memset(&fh, 0, sizeof fh); memset(&ih, 0, sizeof ih);
        fh.bfType = 0x4d42; fh.bfOffBits = sizeof fh + sizeof ih; fh.bfSize = fh.bfOffBits + ((W * 3 + 3) & ~3) * H;
        ih.biSize = sizeof ih; ih.biWidth = W; ih.biHeight = -H; ih.biPlanes = 1; ih.biBitCount = 24;
        fwrite(&fh, sizeof fh, 1, f); fwrite(&ih, sizeof ih, 1, f);
        for (y = 0; y < H; y++) {
            uint8_t *src = (uint8_t *)d.lpSurface + y * d.lPitch;
            for (x = 0; x < W; x++) {
                uint32_t v;
                if (bpp == 32) v = ((uint32_t *)src)[x];
                else { uint16_t c = ((uint16_t *)src)[x]; v = ((c >> 11) & 31) * 255 / 31 << 16 | ((c >> 5) & 63) * 255 / 63 << 8 | (c & 31) * 255 / 31; }
                row[x * 3] = (uint8_t)v; row[x * 3 + 1] = (uint8_t)(v >> 8); row[x * 3 + 2] = (uint8_t)(v >> 16);
            }
            fwrite(row, 1, (W * 3 + 3) & ~3, f);
        }
        free(row); fclose(f);
        glog("shot %s %dx%d bpp %d", file, W, H, bpp);
    }
    s->lpVtbl->Unlock(s, 0);
}

/* ---- コマンド ---- */
static void poll_cmd(void)
{
    if ((int)(GetTickCount() - g_until) < 0 || g_shot[0]) return;
    if (!g_cmdbuf) {
        int n; char *b = (char *)read_all(g_cmdpath, &n);
        if (!b) return;
        DeleteFileA(g_cmdpath);
        g_cmdbuf = b; g_spos = 0;
    }
    while (g_cmdbuf && (int)(GetTickCount() - g_until) >= 0 && !g_shot[0]) {
        char line[512]; int k = 0; char *p = g_cmdbuf + g_spos;
        if (!*p) { free(g_cmdbuf); g_cmdbuf = 0; break; }
        while (p[k] && p[k] != '\n' && k < 511) { line[k] = p[k]; k++; }
        g_spos += k + (p[k] == '\n');
        line[k] = 0; if (k && line[k - 1] == '\r') line[k - 1] = 0;
        if (!strncmp(line, "tap ", 4)) {
            int dik = 0, ms = 120; sscanf(line + 4, "%d %d", &dik, &ms);
            if (ms < 30) ms = 120;
            if (dik > 0 && dik < 256) { g_keyhold[dik] = GetTickCount() + ms; g_keyon[dik] = 1; }
            g_until = GetTickCount() + ms + 100;
        } else if (!strncmp(line, "down ", 5)) { int dik = atoi(line + 5); if (dik > 0 && dik < 256) g_keyon[dik] = 2; }
        else if (!strncmp(line, "up ", 3)) { int dik = atoi(line + 3); if (dik > 0 && dik < 256) g_keyon[dik] = 0; }
        else if (!strncmp(line, "mabs ", 5)) { int x = 0, y = 0; sscanf(line + 5, "%d %d", &x, &y); g_mdx = -4000; g_mdy = -4000; g_until = GetTickCount() + 150; g_cmdbuf[g_spos - 1] = '\n';
            /* 2 段階：まず左上へ、次の行で目的地へ */
            { static char nx[64]; sprintf(nx, "mrel %d %d", x, y); glog("mabs %d %d", x, y);
              /* 次に実行する行として差し込む */
              { int L = (int)strlen(nx); char *nb = (char *)malloc(strlen(g_cmdbuf) + L + 4);
                memcpy(nb, g_cmdbuf, g_spos); memcpy(nb + g_spos, nx, L); nb[g_spos + L] = '\n'; strcpy(nb + g_spos + L + 1, g_cmdbuf + g_spos);
                free(g_cmdbuf); g_cmdbuf = nb; } } }
        else if (!strncmp(line, "mrel ", 5)) { int x = 0, y = 0; sscanf(line + 5, "%d %d", &x, &y); g_mdx += x; g_mdy += y; g_until = GetTickCount() + 150; }
        else if (!strncmp(line, "click", 5) || !strncmp(line, "rclick", 6)) {
            int b = line[0] == 'r', ms = 120; sscanf(line + (b ? 6 : 5), "%d", &ms); if (ms < 30) ms = 120;
            g_mbtn[b] = 1; g_mbtnup[b] = GetTickCount() + ms; g_until = GetTickCount() + ms + 150;
        }
        else if (!strncmp(line, "wm ", 3) || !strncmp(line, "wclick ", 7) || !strncmp(line, "wrclick ", 8)) {
            /* 窓メッセージでマウスを送る（クライアント座標） */
            int x = 0, y = 0; LPARAM lp;
            sscanf(strchr(line, ' ') + 1, "%d %d", &x, &y); lp = MAKELPARAM(x, y);
            if (g_wnd) {
                PostMessageA(g_wnd, WM_MOUSEMOVE, 0, lp);
                if (line[1] == 'c') { PostMessageA(g_wnd, WM_LBUTTONDOWN, MK_LBUTTON, lp); PostMessageA(g_wnd, WM_LBUTTONUP, 0, lp); }
                if (line[1] == 'r') { PostMessageA(g_wnd, WM_RBUTTONDOWN, MK_RBUTTON, lp); PostMessageA(g_wnd, WM_RBUTTONUP, 0, lp); }
            }
            g_until = GetTickCount() + 200;
        }
        else if (!strncmp(line, "shot ", 5)) { sprintf(g_shot, "%s%s", g_dir, line + 5); }
        else if (!strncmp(line, "wait ", 5)) g_until = GetTickCount() + atoi(line + 5);
        else if (!strncmp(line, "log ", 4)) glog("cmd: %s", line + 4);
        else if (!strncmp(line, "cine ", 5) && A_CINE_NAME) { strcpy((char *)A_CINE_NAME, line + 5); glog("cine %s", line + 5); }
    }
}

static void tick(void)
{
    int i;
    poll_cmd();
    for (i = 0; i < 256; i++) {
        if (g_keyon[i] == 1 && (int)(GetTickCount() - g_keyhold[i]) >= 0) g_keyon[i] = 0;
        g_keys[i] = g_keyon[i] ? 0x80 : 0;
    }
    for (i = 0; i < 2; i++) if (g_mbtn[i] && (int)(GetTickCount() - g_mbtnup[i]) >= 0) g_mbtn[i] = 0;
}

/* ---- 画面保存（sub.c の before_present から毎フレーム呼ばれる） ---- */
void test_frame(struct IDirectDrawSurface7 *src)
{
    static int nb;
    if (g_shot[0] && src && ++nb >= 2) { nb = 0; save_surface((IDirectDrawSurface7 *)src, g_shot); g_shot[0] = 0; }
}
static void vt_patch(void **vt, int idx, void *fn, void **orig)
{
    DWORD old;
    if (vt[idx] == fn) return;
    VirtualProtect(&vt[idx], 4, PAGE_READWRITE, &old);
    *orig = vt[idx]; vt[idx] = fn;
    VirtualProtect(&vt[idx], 4, old, &old);
}

/* ---- DirectInput ---- */
typedef HRESULT (WINAPI *DICreateEx_t)(HINSTANCE, DWORD, REFIID, LPVOID *, LPUNKNOWN);
typedef HRESULT (STDMETHODCALLTYPE *CreateDevEx_t)(void *, REFGUID, REFIID, LPVOID *, LPUNKNOWN);
typedef HRESULT (STDMETHODCALLTYPE *GetState_t)(void *, DWORD, LPVOID);
typedef HRESULT (STDMETHODCALLTYPE *GetData_t)(void *, DWORD, LPDIDEVICEOBJECTDATA, LPDWORD, DWORD);
typedef HRESULT (STDMETHODCALLTYPE *Acquire_t)(void *);
typedef HRESULT (STDMETHODCALLTYPE *SetCoop_t)(void *, HWND, DWORD);
static DICreateEx_t o_DICreateEx; static CreateDevEx_t o_CreateDevEx; static GetState_t o_GetState; static GetData_t o_GetData;
static Acquire_t o_Acquire; static SetCoop_t o_SetCoop;
static void *g_kbd;
static uint8_t g_prev[256]; static int g_prevbtn[2];
static DWORD g_seq;

static HRESULT STDMETHODCALLTYPE hk_GetState(void *dev, DWORD n, LPVOID buf)
{
    HRESULT r = o_GetState(dev, n, buf);
    { static int c; if (c < 8 && dev == g_mouse) { c++; glog("mouse GetState n=%lu r=%08lx", n, r); } }
    if (dev == g_kbd && n == 256) {
        int i;
        tick();
        memset(buf, 0, 256); r = DI_OK;            /* 実キーは渡さない */
        for (i = 0; i < 256; i++) ((uint8_t *)buf)[i] |= g_keys[i];
    } else if (dev == g_mouse && (n == sizeof(DIMOUSESTATE) || n == sizeof(DIMOUSESTATE2))) {
        DIMOUSESTATE *m = (DIMOUSESTATE *)buf;
        memset(buf, 0, n); r = DI_OK;
        m->lX = g_mdx; m->lY = g_mdy; g_mdx = g_mdy = 0;
        m->rgbButtons[0] = g_mbtn[0] ? 0x80 : 0; m->rgbButtons[1] = g_mbtn[1] ? 0x80 : 0;
    }
    return r;
}
static HRESULT STDMETHODCALLTYPE hk_GetData(void *dev, DWORD sz, LPDIDEVICEOBJECTDATA d, LPDWORD n, DWORD fl)
{
    HRESULT r; DWORD cap = n ? *n : 0, got = 0; int peek = (fl & DIGDD_PEEK) != 0;
    if (dev != g_kbd && dev != g_mouse) return o_GetData(dev, sz, d, n, fl);
    r = o_GetData(dev, sz, d, n, fl);
    { static int c; if (c < 8 && dev == g_mouse) { c++; glog("mouse GetData sz=%lu cap=%lu d=%p fl=%lx r=%08lx", sz, cap, d, fl, r); } }
    r = DI_OK; if (n) *n = 0;                       /* 実入力は捨てる */
    if (!d || !n) return r;
    if (dev == g_kbd) {
        int i;
        tick();
        for (i = 0; i < 256 && got < cap; i++) if ((g_keys[i] & 0x80) != (g_prev[i] & 0x80)) {
            LPDIDEVICEOBJECTDATA e = (LPDIDEVICEOBJECTDATA)((char *)d + got * sz);
            memset(e, 0, sz);
            e->dwOfs = i; e->dwData = g_keys[i]; e->dwTimeStamp = GetTickCount(); e->dwSequence = ++g_seq;
            if (!peek) g_prev[i] = g_keys[i];
            got++;
        }
    } else {
        int b;
        tick();
        if (g_mdx && got < cap) { LPDIDEVICEOBJECTDATA e = (LPDIDEVICEOBJECTDATA)((char *)d + got * sz); memset(e, 0, sz); e->dwOfs = DIMOFS_X; e->dwData = (DWORD)g_mdx; e->dwTimeStamp = GetTickCount(); e->dwSequence = ++g_seq; got++; if (!peek) g_mdx = 0; }
        if (g_mdy && got < cap) { LPDIDEVICEOBJECTDATA e = (LPDIDEVICEOBJECTDATA)((char *)d + got * sz); memset(e, 0, sz); e->dwOfs = DIMOFS_Y; e->dwData = (DWORD)g_mdy; e->dwTimeStamp = GetTickCount(); e->dwSequence = ++g_seq; got++; if (!peek) g_mdy = 0; }
        for (b = 0; b < 2; b++) if (g_mbtn[b] != g_prevbtn[b] && got < cap) {
            LPDIDEVICEOBJECTDATA e = (LPDIDEVICEOBJECTDATA)((char *)d + got * sz); memset(e, 0, sz);
            e->dwOfs = DIMOFS_BUTTON0 + b; e->dwData = g_mbtn[b] ? 0x80 : 0; e->dwTimeStamp = GetTickCount(); e->dwSequence = ++g_seq; got++;
            if (!peek) g_prevbtn[b] = g_mbtn[b];
        }
    }
    *n = got;
    return r;
}
static HRESULT STDMETHODCALLTYPE hk_SetCoop(void *dev, HWND w, DWORD fl)
{
    fl = (fl & ~(DISCL_FOREGROUND | DISCL_EXCLUSIVE)) | DISCL_BACKGROUND | DISCL_NONEXCLUSIVE;
    return o_SetCoop(dev, w, fl);
}
static HRESULT STDMETHODCALLTYPE hk_Acquire(void *dev) { HRESULT r = o_Acquire(dev); return (dev == g_kbd || dev == g_mouse) ? DI_OK : r; }
static HRESULT STDMETHODCALLTYPE hk_CreateDevEx(void *di, REFGUID g, REFIID iid, LPVOID *o, LPUNKNOWN u)
{
    HRESULT r = o_CreateDevEx(di, g, iid, o, u);
    if (r == DI_OK) {
        void **vt = *(void ***)*o;
        if (IsEqualGUID(g, &GUID_SysKeyboard)) g_kbd = *o;
        else if (IsEqualGUID(g, &GUID_SysMouse)) g_mouse = *o;
        else return r;
        vt_patch(vt, 9, hk_GetState, (void **)&o_GetState);
        vt_patch(vt, 10, hk_GetData, (void **)&o_GetData);
        vt_patch(vt, 7, hk_Acquire, (void **)&o_Acquire);
        vt_patch(vt, 13, hk_SetCoop, (void **)&o_SetCoop);
        glog("device %p %s", *o, *o == g_kbd ? "keyboard" : "mouse");
    }
    return r;
}
static HRESULT WINAPI hk_DICreateEx(HINSTANCE h, DWORD v, REFIID iid, LPVOID *o, LPUNKNOWN u)
{
    HRESULT r = o_DICreateEx(h, v, iid, o, u);
    glog("DirectInputCreateEx %08lx -> %08lx", v, r);
    if (r == DI_OK) vt_patch(*(void ***)*o, 9, hk_CreateDevEx, (void **)&o_CreateDevEx);
    return r;
}

/* ---- ウィンドウ ---- */
static WNDPROC o_wndproc;
static LRESULT CALLBACK test_wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_ACTIVATEAPP && !w) w = TRUE;
    else if (m == WM_ACTIVATE && LOWORD(w) == WA_INACTIVE) w = WA_ACTIVE;
    else if (m == WM_KILLFOCUS) return 0;
    return CallWindowProcA(o_wndproc, h, m, w, l);
}
static HWND WINAPI hk_CreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR nm, DWORD st, int x, int y, int w, int h, HWND p, HMENU m, HINSTANCE i, LPVOID l)
{
    HWND r = CreateWindowExA(ex, cls, p ? nm : "ArxJP TEST", st, x, y, w, h, p, m, i, l);
    glog("CreateWindowExA '%s' parent %p -> %p", nm ? nm : "", p, r);
    if (!g_wnd && !p && r) {
        g_wnd = r;
        o_wndproc = (WNDPROC)SetWindowLongPtrA(r, GWLP_WNDPROC, (LONG_PTR)test_wndproc);
    }
    return r;
}
static BOOL WINAPI hk_SetWindowTextA(HWND w, LPCSTR s) { return SetWindowTextA(w, w == g_wnd ? "ArxJP TEST" : s); }
static HWND WINAPI hk_GetForegroundWindow(void) { return g_wnd ? g_wnd : GetForegroundWindow(); }

static LONG CALLBACK veh(EXCEPTION_POINTERS *e)
{
    static int cnt;
    DWORD code = e->ExceptionRecord->ExceptionCode;
    if (code == EXCEPTION_ACCESS_VIOLATION && cnt < 6) {
        HMODULE m = 0; char nm[MAX_PATH] = "?"; CONTEXT *c = e->ContextRecord;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)c->Eip, &m);
        if (m) GetModuleFileNameA(m, nm, MAX_PATH);
        cnt++;
        glog("AV eip=%08lx (%s+%lx) addr=%08lx eax=%08lx ecx=%08lx edx=%08lx esi=%08lx edi=%08lx",
             c->Eip, strrchr(nm, '\\') ? strrchr(nm, '\\') + 1 : nm, c->Eip - (DWORD)m,
             (DWORD)e->ExceptionRecord->ExceptionInformation[1], c->Eax, c->Ecx, c->Edx, c->Esi, c->Edi);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

FARPROC test_getproc(const char *n, FARPROC f)
{
    if (!strcmp(n, "TextOutW")) { o_TextOutW = (TextOutW_t)f; return (FARPROC)hk_TextOutW; }
    return f;
}

void test_init(void)
{
    HMODULE exe = GetModuleHandleA(0); uint32_t a;
    AddVectoredExceptionHandler(1, veh);
    sprintf(g_cmdpath, "%scmd.txt", g_dir);
    o_DICreateEx = (DICreateEx_t)pf_DirectInputCreateEx; pf_DirectInputCreateEx = (void *)hk_DICreateEx;
    if ((a = iat_slot(exe, "USER32.dll", "CreateWindowExA"))) ajp_wr32(a, (uint32_t)hk_CreateWindowExA);
    if ((a = iat_slot(exe, "USER32.dll", "SetWindowTextA"))) ajp_wr32(a, (uint32_t)hk_SetWindowTextA);
    if ((a = iat_slot(exe, "USER32.dll", "GetForegroundWindow"))) ajp_wr32(a, (uint32_t)hk_GetForegroundWindow);
    if ((a = iat_slot(exe, "GDI32.dll", "TextOutW"))) { o_TextOutW = *(TextOutW_t *)a; ajp_wr32(a, (uint32_t)hk_TextOutW); }
    glog("test hooks installed");
}
#endif
