/* Arx Libertatis 日本語化：挿絵の場面（.cin）の字幕と、固定の英語 5 語の差し替え（x64）
 *
 * dbghelp.dll の代理として bin\x64 に置く。訳文とフォントは Arx Libertatis 自身が読む
 * （localisation\utext_japanese.ini、misc\arx_japanese.ttf）。この DLL は次だけをする。
 *   1. ARX_SOUND_PlayCinematic の呼び出しを横取りし、台詞の名前（= utext の節名）から字幕を出す。
 *      関数は文字列 "Cannot load sound for cinematic: " を参照する lea から .pdata で先頭を求め、
 *      それを call している所をすべて近くの中継に向ける（exe の位置は起動のたびに探す）。
 *   2. 字幕は SDL_GL_SwapWindow の直前に、GDI で描いた絵を glDrawPixels で重ねる。
 *      長さは ArxJP\cine.tsv（台詞の名前とミリ秒）。音を止めたら（飛ばしたら）OpenAL の状態で消す。
 *   3. 音声の設定などに出る固定の英語（Auto-Select など 5 語）を、メモリの中だけで日本語にする。
 */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <wchar.h>

void proxy_init(void);

static HMODULE g_self;
static uint8_t *g_base;
static WCHAR g_root[MAX_PATH];   /* ゲームのフォルダ（\ で終わる） */
static WCHAR g_dir[MAX_PATH];    /* この DLL の ArxJP フォルダ（\ で終わる） */

#ifdef AJP_TEST
static FILE *g_log;
static void glog(const char *f, ...)
{
    va_list a;
    if (!g_log) return;
    va_start(a, f); vfprintf(g_log, f, a); va_end(a);
    fputc('\n', g_log); fflush(g_log);
}
#else
#define glog(...) ((void)0)
#endif

/* ---- exe の中を探す ---- */
static IMAGE_SECTION_HEADER *sect(const char *name)
{
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(g_base + ((IMAGE_DOS_HEADER *)g_base)->e_lfanew);
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++)
        if (!strncmp((char *)s[i].Name, name, 8)) return &s[i];
    return NULL;
}

static uint8_t *find_bytes(uint8_t *p, size_t n, const void *pat, size_t m, uint8_t *from)
{
    uint8_t *e = p + n - m;
    for (uint8_t *q = from ? from : p; q <= e; q++)
        if (*q == *(const uint8_t *)pat && !memcmp(q, pat, m)) return q;
    return NULL;
}

/* .pdata から、アドレスを含む関数の先頭（連鎖した断片なら親）を求める */
static uint8_t *func_start(uint8_t *a)
{
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(g_base + ((IMAGE_DOS_HEADER *)g_base)->e_lfanew);
    IMAGE_DATA_DIRECTORY *d = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    RUNTIME_FUNCTION *rf = (RUNTIME_FUNCTION *)(g_base + d->VirtualAddress);
    DWORD n = d->Size / sizeof(RUNTIME_FUNCTION), rva = (DWORD)(a - g_base);
    for (DWORD i = 0; i < n; i++) {
        if (rf[i].BeginAddress <= rva && rva < rf[i].EndAddress) {
            RUNTIME_FUNCTION *f = &rf[i];
            for (int k = 0; k < 8; k++) {
                uint8_t *u = g_base + (f->UnwindData & ~1u);
                if (!((u[0] >> 3) & UNW_FLAG_CHAININFO)) break;
                int cnt = u[2];
                f = (RUNTIME_FUNCTION *)(u + 4 + ((cnt + 1) & ~1) * 2);
            }
            return g_base + f->BeginAddress;
        }
    }
    return NULL;
}

/* exe の近く（±2GB）に中継の場所を取る */
static uint8_t *near_alloc(void)
{
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t g = si.dwAllocationGranularity;
    for (uintptr_t a = ((uintptr_t)g_base - 0x10000000) & ~(g - 1); a > (uintptr_t)g_base - 0x7ff00000; a -= g) {
        void *p = VirtualAlloc((void *)a, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        if (p) return (uint8_t *)p;
    }
    return NULL;
}

static uint8_t *make_thunk(uint8_t *slot, void *to)
{
    slot[0] = 0xff; slot[1] = 0x25; *(int32_t *)(slot + 2) = 0; *(void **)(slot + 6) = to;
    return slot;
}

static void put_rel32(uint8_t *ins, uint8_t *to)
{
    DWORD old;
    VirtualProtect(ins + 1, 4, PAGE_EXECUTE_READWRITE, &old);
    *(int32_t *)(ins + 1) = (int32_t)(to - (ins + 5));
    VirtualProtect(ins + 1, 4, old, &old);
}

/* ---- 固定の英語 5 語 ---- */
static void patch_words(void)
{
    static const struct { const char *en; const char *ja; } W[] = {
        {"Auto-Select", "\xe8\x87\xaa\xe5\x8b\x95"},            /* 自動 */
        {"Default", "\xe6\x97\xa2\xe5\xae\x9a"},                 /* 既定 */
        {"Disabled", "\xe3\x81\xaa\xe3\x81\x97"},                /* なし */
        {"Automatic", "\xe8\x87\xaa\xe5\x8b\x95"},               /* 自動 */
        {"Enabled", "\xe3\x81\x82\xe3\x82\x8a"},                 /* あり */
    };
    IMAGE_SECTION_HEADER *s = sect(".rdata");
    if (!s) return;
    uint8_t *p = g_base + s->VirtualAddress;
    for (int i = 0; i < 5; i++) {
        char pat[32]; size_t n = strlen(W[i].en);
        pat[0] = 0; memcpy(pat + 1, W[i].en, n + 1);
        uint8_t *q = find_bytes(p, s->Misc.VirtualSize, pat, n + 2, NULL);
        if (!q || find_bytes(p, s->Misc.VirtualSize, pat, n + 2, q + 1)) { glog("word %s: %p (skip)", W[i].en, q); continue; }
        DWORD old; size_t m = strlen(W[i].ja);
        if (m > n) continue;
        VirtualProtect(q + 1, n, PAGE_READWRITE, &old);
        memset(q + 1, 0, n); memcpy(q + 1, W[i].ja, m);
        VirtualProtect(q + 1, n, old, &old);
        glog("word %s -> ok", W[i].en);
    }
}

/* ---- 字幕の文と長さ ---- */
typedef struct { char name[64]; WCHAR *text; int ms; } Line;
static Line g_lines[64];
static int g_nlines;

static Line *line_get(const char *name)
{
    for (int i = 0; i < g_nlines; i++) if (!_stricmp(g_lines[i].name, name)) return &g_lines[i];
    return NULL;
}

static void *read_all(const WCHAR *p, DWORD *n)
{
    HANDLE h = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    DWORD sz = GetFileSize(h, NULL), r = 0;
    char *b = (char *)malloc(sz + 4);
    ReadFile(h, b, sz, &r, NULL); CloseHandle(h);
    memset(b + r, 0, 4); *n = r;
    return b;
}

static void load_lines(void)
{
    WCHAR p[MAX_PATH]; DWORD n;
    char *t;
    swprintf(p, MAX_PATH, L"%sArxJP\\cine.tsv", g_dir);
    t = (char *)read_all(p, &n);
    if (!t) return;
    for (char *l = strtok(t, "\r\n"); l && g_nlines < 64; l = strtok(NULL, "\r\n")) {
        char *tab = strchr(l, '\t');
        if (!tab || tab - l >= 63) continue;
        memcpy(g_lines[g_nlines].name, l, tab - l); g_lines[g_nlines].name[tab - l] = 0;
        g_lines[g_nlines].ms = atoi(tab + 1);
        g_nlines++;
    }
    free(t);
    /* 訳文は utext_japanese.ini の [節名] string="..." */
    swprintf(p, MAX_PATH, L"%slocalisation\\utext_japanese.ini", g_root);
    WCHAR *u = (WCHAR *)read_all(p, &n);
    if (!u) return;
    WCHAR *s = u + (u[0] == 0xfeff), *end = u + n / 2;
    char sec[64] = "";
    while (s < end) {
        WCHAR *e = s; while (e < end && *e != L'\n') e++;
        WCHAR *a = s; while (a < e && (*a == L' ' || *a == L'\t')) a++;
        if (a < e && *a == L'[') {
            int k = 0;
            for (WCHAR *c = a + 1; c < e && *c != L']' && k < 63; c++) sec[k++] = (char)*c;
            sec[k] = 0;
        } else if (sec[0] && !_wcsnicmp(a, L"string", 6)) {
            /* string= は節名の台詞、stringN= は「節名N」の台詞（human_guard_dying4 など） */
            char nm[80]; int d = 0;
            WCHAR *c = a + 6;
            while (c < e && *c >= L'0' && *c <= L'9') d = d * 10 + (*c++ - L'0');
            if (d) snprintf(nm, sizeof nm, "%s%d", sec, d); else snprintf(nm, sizeof nm, "%s", sec);
            Line *cur = line_get(nm);
            if (!cur && d == 1) cur = line_get(sec);
            WCHAR *q1 = wcschr(a, L'"');
            if (cur && !cur->text && q1 && q1 < e) {
                WCHAR *q2 = e; while (q2 > q1 && *q2 != L'"') q2--;
                if (q2 > q1) {
                    int m = (int)(q2 - q1 - 1);
                    cur->text = (WCHAR *)malloc((m + 1) * 2);
                    memcpy(cur->text, q1 + 1, m * 2); cur->text[m] = 0;
                }
            }
        }
        s = e + 1;
    }
    free(u);
    for (int i = 0; i < g_nlines; i++) glog("line %s %d ms %s", g_lines[i].name, g_lines[i].ms, g_lines[i].text ? "text" : "(none)");
}

/* ---- OpenAL：台詞の音源を覚えて、止まったら字幕を消す ---- */
typedef void (__cdecl *alSourcePlay_t)(unsigned);
typedef void (__cdecl *alGetSourcei_t)(unsigned, int, int *);
static alSourcePlay_t o_alSourcePlay;
static alGetSourcei_t p_alGetSourcei;
static volatile DWORD g_capthread;
static unsigned g_capsrc;

static void __cdecl hk_alSourcePlay(unsigned s)
{
    if (g_capthread == GetCurrentThreadId()) g_capsrc = s;
    o_alSourcePlay(s);
}

/* ---- 字幕の状態 ---- */
#define MAXPAGE 32
static struct {
    int on;
    const WCHAR *text;
    DWORD t0;
    int ms;
    unsigned src;
    int npage, pstart[MAXPAGE], pend[MAXPAGE];
    int laidw, laidh;    /* 割り付けたときの画面の大きさ */
    int cur;             /* いま描いてある頁（-1 = なし） */
} S;

/* ---- ARX_SOUND_PlayCinematic の横取り ---- */
typedef void *(*PlayCine_t)(void *ret, void *name, uint64_t isSpeech);
static PlayCine_t o_PlayCine;

static const char *path_str(void *p, size_t *len)
{
    /* res::path は std::string ひとつ（MSVC：16 バイトの中身か指し先、+16 が長さ、+24 が容量） */
    uint8_t *b = (uint8_t *)p;
    size_t n = *(size_t *)(b + 16), cap = *(size_t *)(b + 24);
    *len = n;
    return cap >= 16 ? *(const char **)b : (const char *)b;
}

static void *hk_PlayCine(void *ret, void *name, uint64_t isSpeech)
{
    size_t n; const char *s = path_str(name, &n);
    char base[64]; size_t i = n, j;
    while (i > 0 && s[i - 1] != '/' && s[i - 1] != '\\') i--;
    for (j = 0; i + j < n && j < 63 && s[i + j] != '.'; j++) base[j] = s[i + j];
    base[j] = 0;
    g_capsrc = 0;
    g_capthread = GetCurrentThreadId();
    void *r = o_PlayCine(ret, name, isSpeech);
    g_capthread = 0;
    Line *l = line_get(base);
    glog("play %s speech=%d src=%u %s", base, (int)(isSpeech & 0xff), g_capsrc, l && l->text ? "sub" : "-");
    if (l && l->text) {
        S.text = l->text; S.ms = l->ms; S.src = g_capsrc; S.t0 = GetTickCount();
        S.laidw = 0; S.cur = -1; S.on = 1;
    }
    return r;
}

/* ---- 割り付け：禁則を守って行に分け、3 行ずつの頁にする ---- */
static int no_head(WCHAR c)
{
    return c && wcschr(L"、。，．・：；？！ー」』）】〕〉》”’…―ぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮヵヶ々,.!?):;", c) != NULL;
}
static int no_tail(WCHAR c) { return c && wcschr(L"「『（【〔〈《“‘(", c) != NULL; }
static int is_latin(WCHAR c) { return c < 0x3000 && c != L' '; }

static HFONT g_font;
static int g_fonth;

static int text_w(HDC dc, const WCHAR *s, int n)
{
    SIZE z; if (n <= 0) return 0;
    GetTextExtentPoint32W(dc, s, n, &z);
    return z.cx;
}

/* 行の終わり（次の行の始まり）を返す */
static int wrap_line(HDC dc, const WCHAR *t, int st, int len, int maxw)
{
    int e = st;
    while (e < len && text_w(dc, t + st, e - st + 1) <= maxw) e++;
    if (e >= len) return len;
    if (e == st) return st + 1;
    int b = e;
    /* 英数字の語の途中なら語の前で切る */
    if (is_latin(t[b]) && is_latin(t[b - 1])) {
        int k = b; while (k > st && is_latin(t[k - 1])) k--;
        if (k > st) b = k;
    }
    /* 行頭禁則（1〜2 字を前の行に入れる）・行末禁則 */
    if (no_head(t[b]) && b < len) {
        if (no_head(t[b + 1]) && b + 1 < len) b += 2; else b += 1;
    }
    while (b - 1 > st && no_tail(t[b - 1])) b--;
    return b;
}

static void layout(int W, int H)
{
    if (g_font) DeleteObject(g_font);
    g_fonth = H / 22; if (g_fonth < 14) g_fonth = 14;
    g_font = CreateFontW(-g_fonth, 0, 0, 0, FW_MEDIUM, 0, 0, 0, SHIFTJIS_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"BIZ UDMincho");
    HDC dc = CreateCompatibleDC(NULL);
    HGDIOBJ of = SelectObject(dc, g_font);
    int len = (int)wcslen(S.text), maxw = W * 8 / 10;
    int lines[256], nl = 0, st = 0;
    while (st < len && nl < 255) {
        while (st < len && (S.text[st] == L' ' || S.text[st] == L'\u3000')) st++;
        if (st >= len) break;
        lines[nl++] = st;
        st = wrap_line(dc, S.text, st, len, maxw);
    }
    lines[nl] = len;
    SelectObject(dc, of); DeleteDC(dc);
    S.npage = 0;
    for (int i = 0; i < nl && S.npage < MAXPAGE; i += 3) {
        S.pstart[S.npage] = lines[i];
        S.pend[S.npage] = lines[i + 3 < nl ? i + 3 : nl];
        S.npage++;
    }
    S.laidw = W; S.laidh = H; S.cur = -1;
}

/* ---- 描画 ---- */
#define GL_BLEND 0x0BE2
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_BGRA 0x80E1
#define GL_UNSIGNED_BYTE 0x1401
#define GL_ALL_ATTRIB_BITS 0x000fffff
#define GL_CLIENT_ALL_ATTRIB_BITS 0xffffffff
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_PIXEL_UNPACK_BUFFER 0x88EC
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_TEXTURE_2D 0x0DE1
#define GL_DEPTH_TEST 0x0B71
#define GL_SCISSOR_TEST 0x0C11
#define GL_ALPHA_TEST 0x0BC0
#define GL_FOG 0x0B60
#define GL_STENCIL_TEST 0x0B90
#define GL_CULL_FACE 0x0B44
typedef void (WINAPI *glv_t)(unsigned);
typedef void (WINAPI *gl2u_t)(unsigned, unsigned);
typedef void (WINAPI *glpi_t)(unsigned, int);
typedef void (WINAPI *glwp_t)(int, int);
typedef void (WINAPI *gldp_t)(int, int, unsigned, unsigned, const void *);
typedef void (WINAPI *glpz_t)(float, float);
typedef void (WINAPI *glvoid_t)(void);
static struct {
    glv_t PushAttrib, PushClientAttrib, Enable, Disable;
    glvoid_t PopAttrib, PopClientAttrib;
    gl2u_t BlendFunc, BindBuffer, BindFramebuffer;
    glpi_t PixelStorei;
    glwp_t WindowPos2i;
    gldp_t DrawPixels;
    glpz_t PixelZoom;
    int ok;
} GL;

static void gl_load(void)
{
    HMODULE m = GetModuleHandleA("opengl32.dll");
    if (!m) return;
    PROC (WINAPI *wgp)(LPCSTR) = (PROC (WINAPI *)(LPCSTR))GetProcAddress(m, "wglGetProcAddress");
#define L1(f) GL.f = (void *)GetProcAddress(m, "gl" #f)
#define L2(f) GL.f = (void *)wgp("gl" #f)
    L1(PushAttrib); L1(PushClientAttrib); L1(PopAttrib); L1(PopClientAttrib); L1(Enable); L1(Disable);
    L1(BlendFunc); L1(PixelStorei); L1(DrawPixels); L1(PixelZoom);
    L2(WindowPos2i); L2(BindBuffer); L2(BindFramebuffer);
    GL.ok = GL.PushAttrib && GL.DrawPixels && GL.WindowPos2i;
    glog("gl ok=%d", GL.ok);
}

static uint32_t *g_img;
static int g_iw, g_ih;

static void render_page(int pg)
{
    int st = S.pstart[pg], en = S.pend[pg];
    int pad = g_fonth / 6 + 2, lh = g_fonth * 13 / 10;
    HDC dc = CreateCompatibleDC(NULL);
    HGDIOBJ of = SelectObject(dc, g_font);
    /* 行に分け直す（layout と同じ規則） */
    int ls[4], nl = 0, p = st, maxw = S.laidw * 8 / 10, wmax = 0;
    while (p < en && nl < 3) {
        while (p < en && (S.text[p] == L' ' || S.text[p] == L'\u3000')) p++;
        if (p >= en) break;
        ls[nl++] = p;
        p = wrap_line(dc, S.text, p, (int)wcslen(S.text), maxw);
        if (p > en) p = en;
    }
    ls[nl] = en;
    for (int i = 0; i < nl; i++) {
        int e = ls[i + 1]; while (e > ls[i] && S.text[e - 1] == L' ') e--;
        int w = text_w(dc, S.text + ls[i], e - ls[i]); if (w > wmax) wmax = w;
    }
    int W = wmax + pad * 2, H = lh * nl + pad * 2;
    BITMAPINFO bi = {0};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader); bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    uint32_t *bo, *bt;
    HBITMAP ho = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&bo, NULL, 0);
    HBITMAP ht = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&bt, NULL, 0);
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(255, 255, 255));
    /* 縁（影）用：8 方向にずらして描く */
    SelectObject(dc, ho);
    int r = g_fonth / 14 + 1;
    for (int i = 0; i < nl; i++) {
        int e = ls[i + 1]; while (e > ls[i] && S.text[e - 1] == L' ') e--;
        int w = text_w(dc, S.text + ls[i], e - ls[i]), x = (W - w) / 2, y = pad + lh * i;
        for (int dy = -r; dy <= r; dy++) for (int dx = -r; dx <= r; dx++)
            TextOutW(dc, x + dx, y + dy, S.text + ls[i], e - ls[i]);
    }
    SelectObject(dc, ht);
    for (int i = 0; i < nl; i++) {
        int e = ls[i + 1]; while (e > ls[i] && S.text[e - 1] == L' ') e--;
        int w = text_w(dc, S.text + ls[i], e - ls[i]), x = (W - w) / 2, y = pad + lh * i;
        TextOutW(dc, x, y, S.text + ls[i], e - ls[i]);
    }
    GdiFlush();
    free(g_img);
    g_img = (uint32_t *)malloc((size_t)W * H * 4); g_iw = W; g_ih = H;
    for (int y = 0; y < H; y++) {
        uint32_t *d = g_img + (size_t)(H - 1 - y) * W;   /* GL は下から */
        for (int x = 0; x < W; x++) {
            uint32_t a = bo[y * W + x] & 0xff, c = bt[y * W + x] & 0xff;
            uint32_t al = a * 220 / 255; if (c > al) al = c;
            uint32_t col = 0xf0 * c / 255;
            d[x] = (al << 24) | (col << 16) | (col << 8) | (col * 0xe0 / 0xf0);
        }
    }
    DeleteObject(ho); DeleteObject(ht);
    SelectObject(dc, of); DeleteDC(dc);
}

static void draw(int W, int H)
{
    DWORD now = GetTickCount(), el = now - S.t0;
    if (S.laidw != W || S.laidh != H) layout(W, H);
    if (!S.npage) return;
    /* 頁は文字数に比例した時間で替える */
    int total = (int)wcslen(S.text), acc = 0, pg = S.npage - 1;
    int ms = S.ms > 0 ? S.ms : total * 150;
    for (int i = 0; i < S.npage; i++) {
        acc += S.pend[i] - S.pstart[i];
        if ((int64_t)el * total < (int64_t)acc * ms) { pg = i; break; }
    }
    if (pg != S.cur) { render_page(pg); S.cur = pg; }
    if (!g_img) return;
    GL.PushAttrib(GL_ALL_ATTRIB_BITS);
    GL.PushClientAttrib(GL_CLIENT_ALL_ATTRIB_BITS);
    if (GL.BindBuffer) GL.BindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    GL.Disable(GL_DEPTH_TEST); GL.Disable(GL_SCISSOR_TEST); GL.Disable(GL_ALPHA_TEST);
    GL.Disable(GL_FOG); GL.Disable(GL_STENCIL_TEST); GL.Disable(GL_CULL_FACE); GL.Disable(GL_TEXTURE_2D);
    GL.Enable(GL_BLEND); GL.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    GL.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (GL.PixelZoom) GL.PixelZoom(1.f, 1.f);
    int x = (W - g_iw) / 2, y = H / 14;
    GL.WindowPos2i(x < 0 ? 0 : x, y);
    GL.DrawPixels(g_iw, g_ih, GL_BGRA, GL_UNSIGNED_BYTE, g_img);
    GL.PopClientAttrib();
    GL.PopAttrib();
}

/* ---- SDL_GL_SwapWindow の横取り ---- */
typedef void (__cdecl *Swap_t)(void *);
typedef void (__cdecl *GetSize_t)(void *, int *, int *);
static Swap_t o_Swap;
static GetSize_t p_GetDrawableSize;

#ifdef AJP_TEST
void test_frame(void *win);
#endif

static void __cdecl hk_Swap(void *win)
{
#ifdef AJP_TEST
    test_frame(win);
#endif
    if (S.on) {
        DWORD el = GetTickCount() - S.t0;
        int st = 0x1014;   /* AL_STOPPED（音源が消えて読めないときも止まったとみなす） */
        if (S.src && p_alGetSourcei) p_alGetSourcei(S.src, 0x1010, &st);
        if (el > (DWORD)(S.ms > 0 ? S.ms : 4000) + 400 || (S.src && st == 0x1014 && el > 300)) {
            glog("sub end el=%lu st=%x", el, st);
            S.on = 0;
        }
    }
    if (S.on) {
        if (!GL.ok) gl_load();
        int W = 0, H = 0;
        if (p_GetDrawableSize) p_GetDrawableSize(win, &W, &H);
        if (GL.ok && W > 0 && H > 0) draw(W, H);
    }
    o_Swap(win);
}

#ifdef AJP_TEST
void test_play(const char *name)
{
    /* 確認用：台詞を直接流す（res::path を std::string の形で作る） */
    static char buf[128]; static uint8_t path[32]; static uint8_t ret[16];
    size_t n = strlen(name);
    memset(path, 0, 32);
    if (n < 16) memcpy(path, name, n + 1), *(size_t *)(path + 24) = 15;
    else { strcpy(buf, name); *(char **)path = buf; *(size_t *)(path + 24) = n; }
    *(size_t *)(path + 16) = n;
    hk_PlayCine(ret, path, 1);
}
#endif

/* ---- IAT ---- */
static void **iat_slot(const char *dll, const char *fn)
{
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(g_base + ((IMAGE_DOS_HEADER *)g_base)->e_lfanew);
    IMAGE_DATA_DIRECTORY *d = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (IMAGE_IMPORT_DESCRIPTOR *im = (IMAGE_IMPORT_DESCRIPTOR *)(g_base + d->VirtualAddress); im->Name; im++) {
        if (_stricmp((char *)g_base + im->Name, dll)) continue;
        IMAGE_THUNK_DATA *on = (IMAGE_THUNK_DATA *)(g_base + im->OriginalFirstThunk), *ft = (IMAGE_THUNK_DATA *)(g_base + im->FirstThunk);
        for (; on->u1.AddressOfData; on++, ft++) {
            if (IMAGE_SNAP_BY_ORDINAL(on->u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME *ib = (IMAGE_IMPORT_BY_NAME *)(g_base + on->u1.AddressOfData);
            if (!strcmp((char *)ib->Name, fn)) return (void **)&ft->u1.Function;
        }
    }
    return NULL;
}

static void *iat_hook(const char *dll, const char *fn, void *hk)
{
    void **s = iat_slot(dll, fn);
    HMODULE m = GetModuleHandleA(dll);
    void *real = m ? (void *)GetProcAddress(m, fn) : NULL;
    if (!s || !real) return NULL;
    DWORD old;
    VirtualProtect(s, 8, PAGE_READWRITE, &old);
    *s = hk;
    VirtualProtect(s, 8, old, &old);
    return real;
}

static DWORD WINAPI late_init(LPVOID p)
{
    (void)p;
    /* 読み込み元の IAT が埋まった後で差し替える（DllMain の中では埋まっていないことがある） */
    o_Swap = (Swap_t)iat_hook("SDL2.dll", "SDL_GL_SwapWindow", (void *)hk_Swap);
    o_alSourcePlay = (alSourcePlay_t)iat_hook("OpenAL32.dll", "alSourcePlay", (void *)hk_alSourcePlay);
    HMODULE al = GetModuleHandleA("OpenAL32.dll"), sdl = GetModuleHandleA("SDL2.dll");
    if (al) p_alGetSourcei = (alGetSourcei_t)GetProcAddress(al, "alGetSourcei");
    if (sdl) p_GetDrawableSize = (GetSize_t)GetProcAddress(sdl, "SDL_GL_GetDrawableSize");
    glog("iat swap=%p alplay=%p", o_Swap, o_alSourcePlay);
    return 0;
}

static void init(void)
{
    WCHAR p[MAX_PATH];
    g_base = (uint8_t *)GetModuleHandleW(NULL);
    GetModuleFileNameW(g_self, p, MAX_PATH);
    WCHAR *s = wcsrchr(p, L'\\'); if (s) s[1] = 0;
    wcscpy(g_dir, p);
    /* bin\x64\ の二つ上がゲームのフォルダ */
    wcscpy(g_root, p);
    for (int k = 0; k < 2; k++) { size_t n = wcslen(g_root); if (n > 1) { g_root[n - 1] = 0; s = wcsrchr(g_root, L'\\'); if (s) s[1] = 0; } }
#ifdef AJP_TEST
    swprintf(p, MAX_PATH, L"%sArxJP\\log.txt", g_dir);
    g_log = _wfopen(p, L"w");
#endif
    glog("base %p root %ls", g_base, g_root);

    /* 字幕用のフォント（ゲームと同じ BIZ UD明朝） */
    swprintf(p, MAX_PATH, L"%smisc\\arx_japanese.ttf", g_root);
    glog("font %d", AddFontResourceExW(p, FR_PRIVATE, 0));
    load_lines();
    patch_words();

    /* ARX_SOUND_PlayCinematic を探す */
    IMAGE_SECTION_HEADER *rd = sect(".rdata"), *tx = sect(".text");
    if (!rd || !tx) return;
    static const char key[] = "Cannot load sound for cinematic: ";
    uint8_t *str = find_bytes(g_base + rd->VirtualAddress, rd->Misc.VirtualSize, key, sizeof key, NULL);
    uint8_t *t = g_base + tx->VirtualAddress, *te = t + tx->Misc.VirtualSize - 8, *lea = NULL;
    if (str)
        for (uint8_t *q = t; q < te; q++)
            if ((q[0] == 0x48 || q[0] == 0x4c) && q[1] == 0x8d && (q[2] & 0xc7) == 0x05 && q + 7 + *(int32_t *)(q + 3) == str) { lea = q; break; }
    uint8_t *fs = lea ? func_start(lea) : NULL;
    glog("str %p lea %p func %p", str, lea, fs);
    if (!fs || !g_nlines) return;
    uint8_t *thunk = near_alloc();
    if (!thunk) return;
    o_PlayCine = (PlayCine_t)fs;
    make_thunk(thunk, (void *)hk_PlayCine);
    int nc = 0;
    for (uint8_t *q = t; q < te; q++)
        if (q[0] == 0xe8 && q + 5 + *(int32_t *)(q + 1) == fs) { put_rel32(q, thunk); nc++; }
    glog("callers patched %d", nc);
    CloseHandle(CreateThread(NULL, 0, late_init, NULL, 0, NULL));
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD r, LPVOID p)
{
    (void)p;
    if (r == DLL_PROCESS_ATTACH) {
        g_self = h;
        DisableThreadLibraryCalls(h);
        proxy_init();
        init();
    }
    return TRUE;
}
