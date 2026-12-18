/* シネマティック（挿絵と語りの場面）の字幕
 *  - シネマティックが音声（speech\...\名前.wav）を鳴らす call を差し替え、名前と音の番号を覚える
 *  - 画面を出す直前（Flip、窓モードでは主面への Blt）に、その音が鳴っている間だけ字幕を描く
 *  字幕の文は utext の [名前] の string（訳があれば訳）。
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <wchar.h>
#include <ddraw.h>
#include "ajp.h"

/* ---- 字幕の文（utext の節名 → 文）。ajp.c の merge から登録される ---- */
typedef struct SubEnt { struct SubEnt *next; WCHAR *k, *v; } SubEnt;
static SubEnt *g_sub[4096];
static unsigned subhash(const WCHAR *s, int n)
{
    unsigned h = 5381; int i;
    for (i = 0; i < n; i++) h = h * 33 + towlower(s[i]);
    return h & 4095;
}
void sub_put(const WCHAR *k, int kn, const WCHAR *v, int vn)
{
    unsigned h = subhash(k, kn); SubEnt *e;
    for (e = g_sub[h]; e; e = e->next) if ((int)wcslen(e->k) == kn && !_wcsnicmp(e->k, k, kn)) return;   /* 最初の値（String）だけ */
    e = (SubEnt *)malloc(sizeof(SubEnt));
    e->k = (WCHAR *)malloc((kn + 1) * 2); memcpy(e->k, k, kn * 2); e->k[kn] = 0;
    e->v = (WCHAR *)malloc((vn + 1) * 2); memcpy(e->v, v, vn * 2); e->v[vn] = 0;
    e->next = g_sub[h]; g_sub[h] = e;
}
static const WCHAR *sub_get(const WCHAR *k)
{
    int kn = (int)wcslen(k); SubEnt *e;
    for (e = g_sub[subhash(k, kn)]; e; e = e->next) if ((int)wcslen(e->k) == kn && !_wcsnicmp(e->k, k, kn)) return e->v;
    return 0;
}

/* ---- いま出している字幕 ---- */
static WCHAR g_cur[2048];
static long g_curid = -1;
static DWORD g_curt, g_curlen;   /* 鳴り始めの時刻、音の長さ（ミリ秒、分からなければ 0） */
typedef unsigned char (__cdecl *IsPlaying_t)(const long *id);
static IsPlaying_t p_IsPlaying;
typedef int (__cdecl *GetLength_t)(const long *id, unsigned long *len, const int *unit);   /* unit 0 = ミリ秒 */
static GetLength_t p_GetLength;

typedef long (__cdecl *CineSnd_t)(const char *path);
static CineSnd_t o_CineSnd;
static long __cdecl hk_CineSnd(const char *path)
{
    long id = o_CineSnd(path);
    const char *s = path, *b, *e; char low[512]; int i;
    for (i = 0; s[i] && i < 511; i++) low[i] = (char)tolower((unsigned char)s[i]);
    low[i] = 0;
    if (strstr(low, "speech\\") && id != -1) {
        WCHAR key[260]; const WCHAR *t; int n;
        b = strrchr(path, '\\'); b = b ? b + 1 : path;
        e = strrchr(b, '.'); if (!e) e = b + strlen(b);
        n = MultiByteToWideChar(CP_ACP, 0, b, (int)(e - b), key, 259); key[n] = 0;
        t = sub_get(key);
        glog("cine speech %s id=%ld -> %ls", path, id, t ? t : L"(none)");
        if (t) {
            unsigned long len = 0; int unit = 0;
            wcsncpy(g_cur, t, 2047); g_cur[2047] = 0; g_curid = id; g_curt = GetTickCount();
            g_curlen = (p_GetLength && p_GetLength(&id, &len, &unit) == 0 && len > 300 && len < 600000) ? len : 0;
            glog("  length %lu ms", g_curlen);
        }
    }
    return id;
}

/* ---- 描画 ---- */
extern WCHAR g_face[64];
static HFONT g_font; static int g_fonth;

static int is_noline_start(WCHAR c) { return wcschr(L"、。，．・：；？！ー）」』】〕〉》…‥ぁぃぅぇぉっゃゅょァィゥェォッャュョ", c) != 0 || c == L',' || c == L'.' || c == L'!' || c == L'?'; }

/* 長い台詞は文の切れ目で 3 行ほどのページに分け、音の長さを字数で割って順に出す */
static int is_sent_end(WCHAR c) { return c == L'。' || c == L'！' || c == L'？' || c == L'…' || c == L'.' || c == L'!' || c == L'?'; }
static void pick_page(const WCHAR *t, int n, int lim, int *ps, int *pe)
{
    int starts[64], ends[64], np = 0, i = 0, total = 0, el, acc = 0, k;
    while (i < n && np < 64) {
        int st = i, best = -1, j;
        while (i < n && (t[i] == L' ' || t[i] == L'*' || t[i] == L'\n')) i++;
        st = i;
        if (n - st <= lim) { i = n; }
        else {
            /* lim 字以内で最後の文末（閉じ括弧や続く……も含める）。無ければ最後の読点、それも無ければ lim で切る */
            for (j = st + lim / 3; j < st + lim && j < n; j++) {
                if (is_sent_end(t[j]) && !(j + 1 < n && (is_sent_end(t[j + 1]) || t[j + 1] == L'」' || t[j + 1] == L'』'))) best = j + 1;
            }
            if (best < 0) for (j = st + lim / 3; j < st + lim && j < n; j++) if (t[j] == L'、' || t[j] == L',') best = j + 1;
            i = best > 0 ? best : st + lim;
        }
        starts[np] = st; ends[np] = i; total += i - st; np++;
    }
    if (np <= 1 || total <= 0) { *ps = 0; *pe = n; return; }
    el = (int)(GetTickCount() - g_curt);
    if (!g_curlen) {
        /* 長さが分からないとき：1 字 0.15 秒の目安で送る */
        for (k = 0; k < np; k++) { acc += (ends[k] - starts[k]) * 150; if (el < acc || k == np - 1) { *ps = starts[k]; *pe = ends[k]; return; } }
    }
    for (k = 0; k < np; k++) {
        acc += (ends[k] - starts[k]);
        if ((double)el < (double)g_curlen * acc / total || k == np - 1) { *ps = starts[k]; *pe = ends[k]; return; }
    }
}

static void draw_sub(IDirectDrawSurface7 *s)
{
    DDSURFACEDESC2 d; HDC dc; int W, H, maxw, lh, nl = 0, i, y, ps, pe;
    int starts[16], lens[16]; const WCHAR *t = g_cur; int n = (int)wcslen(t);
    memset(&d, 0, sizeof d); d.dwSize = sizeof d;
    if (s->lpVtbl->GetSurfaceDesc(s, &d) != DD_OK) return;
    W = d.dwWidth; H = d.dwHeight;
    if (W < 320) return;
    if (!g_font || g_fonth != H / 26) {
        if (g_font) DeleteObject(g_font);
        g_fonth = H / 26;
        g_font = CreateFontW(-g_fonth, 0, 0, 0, FW_NORMAL, 0, 0, 0, SHIFTJIS_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, g_face);
    }
    if (s->lpVtbl->GetDC(s, &dc) != DD_OK) return;
    SelectObject(dc, g_font);
    SetBkMode(dc, TRANSPARENT);
    maxw = W * 84 / 100; lh = g_fonth * 13 / 10;
    pick_page(g_cur, n, 3 * maxw / g_fonth - 2, &ps, &pe);
    t = g_cur + ps; n = pe - ps;
    /* 折り返し（1 文字ずつ測る。行頭禁則、英単語は途中で切らない） */
    i = 0;
    while (i < n && nl < 16) {
        int st = i, w = 0, last_sp = -1; SIZE sz;
        while (i < n) {
            if (t[i] == L'\n' || t[i] == L'*') break;
            GetTextExtentPoint32W(dc, t + i, 1, &sz);
            if (w + sz.cx > maxw && i > st) {
                if (iswalpha(t[i]) && t[i] < 0x100 && last_sp > st) i = last_sp + 1;
                else { while (i > st + 1 && is_noline_start(t[i])) i--; }
                break;
            }
            if (t[i] == L' ') last_sp = i;
            w += sz.cx; i++;
        }
        starts[nl] = st; lens[nl] = i - st;
        while (lens[nl] > 0 && t[st + lens[nl] - 1] == L' ') lens[nl]--;
        nl++;
        if (i < n && (t[i] == L'\n' || t[i] == L'*')) i++;
        while (i < n && t[i] == L' ') i++;
    }
    y = H - H / 14 - nl * lh;
    for (i = 0; i < nl; i++) {
        SIZE sz; int x, dx, dy;
        GetTextExtentPoint32W(dc, t + starts[i], lens[i], &sz);
        x = (W - sz.cx) / 2;
        SetTextColor(dc, RGB(0, 0, 0));
        for (dy = -2; dy <= 2; dy++) for (dx = -2; dx <= 2; dx++) if (dx || dy) TextOutW(dc, x + dx, y + dy, t + starts[i], lens[i]);
        SetTextColor(dc, RGB(240, 232, 210));
        TextOutW(dc, x, y, t + starts[i], lens[i]);
        y += lh;
    }
    s->lpVtbl->ReleaseDC(s, dc);
}

static void before_present(IDirectDrawSurface7 *src)
{
    if (g_curid != -1 && src) {
        long id = g_curid;
        /* 鳴り終わったら消す（鳴り始めの直後は再生中と判定されないことがあるので 0.5 秒待つ） */
        if (p_IsPlaying && !p_IsPlaying(&id) && GetTickCount() - g_curt > 500) g_curid = -1;
        else draw_sub(src);
    }
#ifdef AJP_TEST
    test_frame(src);
#endif
}

/* ---- DirectDraw ---- */
typedef HRESULT (WINAPI *DDCreateEx_t)(GUID *, LPVOID *, REFIID, IUnknown *);
typedef HRESULT (STDMETHODCALLTYPE *CreateSurface_t)(IDirectDraw7 *, LPDDSURFACEDESC2, LPDIRECTDRAWSURFACE7 *, IUnknown *);
typedef HRESULT (STDMETHODCALLTYPE *Flip_t)(IDirectDrawSurface7 *, LPDIRECTDRAWSURFACE7, DWORD);
typedef HRESULT (STDMETHODCALLTYPE *Blt_t)(IDirectDrawSurface7 *, LPRECT, LPDIRECTDRAWSURFACE7, LPRECT, DWORD, LPDDBLTFX);
static DDCreateEx_t o_DDCreateEx; static CreateSurface_t o_CreateSurface; static Flip_t o_Flip; static Blt_t o_Blt;
static IDirectDrawSurface7 *g_primary, *g_back;

static HRESULT STDMETHODCALLTYPE hk_Flip(IDirectDrawSurface7 *s, LPDIRECTDRAWSURFACE7 t, DWORD f)
{
    if (s == g_primary) {
        IDirectDrawSurface7 *b = g_back;
        if (!b) { DDSCAPS2 c; memset(&c, 0, sizeof c); c.dwCaps = DDSCAPS_BACKBUFFER; if (s->lpVtbl->GetAttachedSurface(s, &c, &b) == DD_OK) g_back = b; }
        before_present(g_back);
    }
    return o_Flip(s, t, f);
}
static HRESULT STDMETHODCALLTYPE hk_Blt(IDirectDrawSurface7 *s, LPRECT dr, LPDIRECTDRAWSURFACE7 src, LPRECT sr, DWORD f, LPDDBLTFX fx)
{
    if (s == g_primary && src) before_present(src);
    return o_Blt(s, dr, src, sr, f, fx);
}
static void vt_patch(void **vt, int idx, void *fn, void **orig)
{
    DWORD old;
    if (vt[idx] == fn) return;
    VirtualProtect(&vt[idx], 4, PAGE_READWRITE, &old);
    *orig = vt[idx]; vt[idx] = fn;
    VirtualProtect(&vt[idx], 4, old, &old);
}
static HRESULT STDMETHODCALLTYPE hk_CreateSurface(IDirectDraw7 *dd, LPDDSURFACEDESC2 d, LPDIRECTDRAWSURFACE7 *out, IUnknown *u)
{
    HRESULT r = o_CreateSurface(dd, d, out, u);
    if (r == DD_OK && d && (d->ddsCaps.dwCaps & DDSCAPS_PRIMARYSURFACE)) {
        g_primary = *out; g_back = 0;
        vt_patch(*(void ***)g_primary, 11, hk_Flip, (void **)&o_Flip);
        vt_patch(*(void ***)g_primary, 5, hk_Blt, (void **)&o_Blt);
        glog("primary surface %p", g_primary);
    }
    return r;
}
static HRESULT WINAPI hk_DDCreateEx(GUID *g, LPVOID *o, REFIID iid, IUnknown *u)
{
    HRESULT r = o_DDCreateEx(g, o, iid, u);
    if (r == DD_OK) vt_patch(*(void ***)*o, 6, hk_CreateSurface, (void **)&o_CreateSurface);
    return r;
}

void sub_init(void)
{
    HMODULE exe = GetModuleHandleA(0); uint32_t a, t;
    if ((a = iat_slot(exe, "Athena.dll", "?aalIsSamplePlaying@ATHENA@@YAEABJ@Z"))) p_IsPlaying = *(IsPlaying_t *)a;
    if ((a = iat_slot(exe, "Athena.dll", "?aalGetSampleLength@ATHENA@@YA?AW4aalError@1@ABJAAKABW4aalUnit@1@@Z"))) p_GetLength = *(GetLength_t *)a;
    if ((a = iat_slot(exe, "DDRAW.dll", "DirectDrawCreateEx"))) { o_DDCreateEx = *(DDCreateEx_t *)a; ajp_wr32(a, (uint32_t)hk_DDCreateEx); }
    t = A_CINESND_CALL;
    if (t && *(uint8_t *)t == 0xe8 && p_IsPlaying) {
        o_CineSnd = (CineSnd_t)(t + 5 + *(int32_t *)(t + 1));
        ajp_wr32(t + 1, (uint32_t)hk_CineSnd - (t + 5));
    }
    glog("sub_init: isplaying %p cinesnd %08x", p_IsPlaying, t);
}
