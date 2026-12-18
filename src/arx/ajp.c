/* Arx Fatalis (1.21, Steam) 日本語化 DLL（dinput.dll の代理）
 *  - utext（UTF-16 の ini）を解析する直前に、Arx_JP\text.tsv の訳で値を差し替えた文を渡す
 *    （[unicode] string="chinese" を足し、ゲームに元からある 1 文字単位の折り返しを使う）
 *  - CreateFontW の書体を同梱の OFL フォントに替え、文字セットを SHIFTJIS にする
 *  ゲームのファイルは書き換えない。DLL を消せば英語に戻る。
 */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <wchar.h>
#define AJP_SIGS_TABLE
#include "ajp.h"

void proxy_init(void);
#ifdef AJP_TEST
void test_init(void);
FARPROC test_getproc(const char *n, FARPROC f);
#endif

char g_dir[MAX_PATH];            /* ...\Arx Fatalis\Arx_JP\ */
static WCHAR g_wdir[MAX_PATH];

#ifdef AJP_TEST
static FILE *g_log;
void glog(const char *fmt, ...)
{
    va_list ap;
    if (!g_log) {
        char p[MAX_PATH]; sprintf(p, "%sajp.log", g_dir);
        g_log = fopen(p, "w");
        if (!g_log) return;
    }
    va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}
#endif

/* ---- メモリ書き換え ---- */
void ajp_wr(uint32_t a, const void *p, int n)
{
    DWORD old;
    VirtualProtect((void *)a, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy((void *)a, p, n);
    VirtualProtect((void *)a, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void *)a, n);
}
void ajp_wr32(uint32_t a, uint32_t v) { ajp_wr(a, &v, 4); }

uint8_t *read_all(const char *path, int *n)
{
    FILE *f = fopen(path, "rb"); long sz; uint8_t *b;
    if (!f) return 0;
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    b = (uint8_t *)malloc(sz + 2); fread(b, 1, sz, f); b[sz] = 0; b[sz + 1] = 0; fclose(f);
    if (n) *n = sz;
    return b;
}

/* ---- 訳の表（"section\x01field" の小文字 → 訳） ---- */
typedef struct Ent { struct Ent *next; uint32_t h; WCHAR *k, *v; } Ent;
static Ent *g_tab[1 << 14];
static int g_ntr;
static uint32_t hashw(const WCHAR *s, int n)
{
    uint32_t h = 2166136261u; int i;
    for (i = 0; i < n; i++) { h ^= (uint32_t)towlower(s[i]); h *= 16777619u; }
    return h;
}
static int keyeq(const WCHAR *a, const WCHAR *b, int n)
{
    int i;
    for (i = 0; i < n; i++) if (towlower(a[i]) != towlower(b[i])) return 0;
    return b[n] == 0;
}
static void tab_put(const WCHAR *k, const WCHAR *v)
{
    int n = (int)wcslen(k); uint32_t h = hashw(k, n);
    Ent *e = (Ent *)malloc(sizeof(Ent));
    e->h = h; e->k = _wcsdup(k); e->v = _wcsdup(v);
    e->next = g_tab[h & 0x3fff]; g_tab[h & 0x3fff] = e;
    g_ntr++;
}
static const WCHAR *tab_get(const WCHAR *k, int n)
{
    uint32_t h = hashw(k, n); Ent *e;
    for (e = g_tab[h & 0x3fff]; e; e = e->next)
        if (e->h == h && keyeq(k, e->k, n)) return e->v;
    return 0;
}

/* text.tsv: section<TAB>field<TAB>訳（UTF-8）。# で始まる行は注釈 */
static void load_tsv(void)
{
    char p[MAX_PATH]; int n, wn, i; uint8_t *b; WCHAR *w, *line;
    sprintf(p, "%stext.tsv", g_dir);
    b = read_all(p, &n);
    if (!b) { glog("no text.tsv"); return; }
    i = (n >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF) ? 3 : 0;
    wn = MultiByteToWideChar(CP_UTF8, 0, (char *)b + i, n - i, 0, 0);
    w = (WCHAR *)malloc((wn + 1) * 2);
    MultiByteToWideChar(CP_UTF8, 0, (char *)b + i, n - i, w, wn); w[wn] = 0;
    free(b);
    for (line = w; line && *line; ) {
        WCHAR *nl = wcschr(line, L'\n'), *t1, *t2, *e;
        if (nl) *nl = 0;
        e = line + wcslen(line); if (e > line && e[-1] == L'\r') e[-1] = 0;
        if (*line != L'#' && (t1 = wcschr(line, L'\t')) && (t2 = wcschr(t1 + 1, L'\t'))) {
            WCHAR key[512];
            *t1 = 0; *t2 = 0;
            if (wcslen(line) + wcslen(t1 + 1) < 500) {
                /* 値の名前が sub の行は、utext に文の無いムービーの台詞（音声ファイル名＝節名）の字幕 */
                if (!_wcsicmp(t1 + 1, L"sub")) sub_put(line, (int)wcslen(line), t2 + 1, (int)wcslen(t2 + 1));
                else {
                    swprintf(key, 512, L"%s\x01%s", line, t1 + 1);
                    tab_put(key, t2 + 1);
                }
            }
        }
        line = nl ? nl + 1 : 0;
    }
    free(w);
    glog("text.tsv: %d entries", g_ntr);
}

/* ---- utext の差し替え ---- */
typedef void (__cdecl *LocParse_t)(WCHAR *buf, int len);
static LocParse_t o_LocParse;
static int g_nrep;

static WCHAR *merge(const WCHAR *src, int len, int *outlen)
{
    int cap = len * 2 + 4096, o = 0, i = 0;
    WCHAR *out = (WCHAR *)malloc(cap * 2);
    WCHAR sec[256]; int secn = 0;
    WCHAR seen[32][64]; int seenc[32], nseen = 0;   /* 節の中で同じ名前の値が何度目か（string が 3 回並ぶ節がある） */
    g_nrep = 0;
#define PUT(p, n) do { int _n = (n); if (o + _n + 8 > cap) { cap = (o + _n) * 2 + 4096; out = (WCHAR *)realloc(out, cap * 2); } memcpy(out + o, (p), _n * 2); o += _n; } while (0)
    while (i < len) {
        int s = i, e, q1 = -1, q2 = -1, k, done = 0;
        while (i < len && src[i] != L'\n') i++;
        e = i;                       /* [s, e) が 1 行（\r を含むことがある） */
        if (i < len) i++;
        {
            int ee = e; if (ee > s && src[ee - 1] == L'\r') ee--;
            k = s; while (k < ee && (src[k] == L' ' || src[k] == L'\t')) k++;
            if (k < ee && src[k] == L'[') {
                int c = k + 1;
                while (c < ee && src[c] != L']') c++;
                secn = c - k - 1; if (secn > 200) secn = 200;
                nseen = 0;
                memcpy(sec, src + k + 1, secn * 2);
            } else if (k < ee && iswalpha(src[k]) && secn) {
                int f0 = k, f1, j;
                while (k < ee && (iswalnum(src[k]) || src[k] == L'_')) k++;
                f1 = k;
                while (k < ee && (src[k] == L' ' || src[k] == L'\t')) k++;
                if (k < ee && src[k] == L'=') {
                    for (j = k; j < ee; j++) if (src[j] == L'"') { if (q1 < 0) q1 = j; else q2 = j; }
                    if (q1 >= 0 && f1 - f0 < 64) {
                        WCHAR key[300]; const WCHAR *v;
                        memcpy(key, sec, secn * 2); key[secn] = 1;
                        int kl = secn + 1 + (f1 - f0), occ = 1, z;
                        memcpy(key + secn + 1, src + f0, (f1 - f0) * 2);
                        for (z = 0; z < nseen; z++) if ((int)wcslen(seen[z]) == f1 - f0 && !_wcsnicmp(seen[z], src + f0, f1 - f0)) { occ = ++seenc[z]; break; }
                        if (z == nseen && nseen < 32) { memcpy(seen[nseen], src + f0, (f1 - f0) * 2); seen[nseen][f1 - f0] = 0; seenc[nseen++] = 1; }
                        if (occ > 1) kl += swprintf(key + kl, 16, L"#%d", occ);
                        v = tab_get(key, kl);
                        if (f1 - f0 == 6 && !_wcsnicmp(src + f0, L"string", 6)) {
                            if (v) sub_put(sec, secn, v, (int)wcslen(v));
                            else sub_put(sec, secn, src + q1 + 1, (q2 > q1 ? q2 : ee) - q1 - 1);
                        }
                        if (v) {
                            PUT(src + s, q1 + 1 - s);
                            PUT(v, (int)wcslen(v));
                            PUT(L"\"\r\n", 3);
                            done = 1; g_nrep++;
                        }
                    }
                }
            }
        }
        if (!done) PUT(src + s, i - s);
    }
    /* 中国語向けの 1 文字単位の折り返しとフォントの扱いを使う */
    PUT(L"\r\n[unicode]\r\nstring=\"chinese\"\r\n", 31);
    out[o] = 0;
    *outlen = o;
    return out;
#undef PUT
}

static void __cdecl hk_LocParse(WCHAR *buf, int len)
{
    int n; WCHAR *m;
    if (!g_ntr) { o_LocParse(buf, len); return; }
    m = merge(buf, len, &n);
    glog("utext: %d chars, %d values replaced -> %d chars", len, g_nrep, n);
    o_LocParse(m, n);
    /* 解析結果は別に複製されるはずだが、念のため解放しない（言語の読み直しは稀） */
}

/* ---- フォント ---- */
WCHAR g_face[64] = L"BIZ UDMincho";
typedef HFONT (WINAPI *CreateFontW_t)(int, int, int, int, int, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, LPCWSTR);
static CreateFontW_t o_CreateFontW;
static HFONT WINAPI hk_CreateFontW(int h, int w, int esc, int ori, int wt, DWORD it, DWORD ul, DWORD so, DWORD cs, DWORD op, DWORD cp, DWORD q, DWORD pf, LPCWSTR face)
{
    HFONT f = o_CreateFontW(h, w, esc, ori, wt, it, ul, so, SHIFTJIS_CHARSET, op, cp, q, pf, g_face);
    glog("CreateFontW h=%d face=%ls -> %ls %p", h, face ? face : L"(null)", g_face, f);
    return f;
}
static void load_font(void)
{
    WCHAR p[MAX_PATH]; char tp[MAX_PATH]; int n; uint8_t *b;
    swprintf(p, MAX_PATH, L"%sfont.ttf", g_wdir);
    n = AddFontResourceExW(p, FR_PRIVATE, 0);
    glog("AddFontResourceEx font.ttf -> %d", n);
    sprintf(tp, "%sfont.txt", g_dir);   /* 1 行目に書体名を書けば替えられる */
    b = read_all(tp, &n);
    if (b) {
        int i = (n >= 3 && b[0] == 0xEF) ? 3 : 0, k;
        k = MultiByteToWideChar(CP_UTF8, 0, (char *)b + i, -1, g_face, 63); g_face[63] = 0;
        for (k = 0; g_face[k]; k++) if (g_face[k] == L'\r' || g_face[k] == L'\n') { g_face[k] = 0; break; }
        free(b);
    }
}

/* ---- 折り返し ----
 * 中国語モードでは、行からはみ出した文字の前で必ず改行する。そこで改行位置だけを直す：
 *  - 英単語（ルーン名やキー名）は途中で切らず、単語の前で改行する
 *  - 行頭に来てはいけない文字（、。」！？ーっ など）は前の文字と一緒に次の行へ送る
 *  - 行末に来てはいけない文字（「（ など）は次の行へ送る
 * 高さを測る側（A）と描く側（B）で同じ規則を使う。B は行の始まりを持っているが、A は持っていないので覚えておく。 */
static int is_latin(WCHAR c) { return (c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || c == L'\'' || c == L'-' || (c >= 0xC0 && c < 0x250); }
static int no_start(WCHAR c) { return c && wcschr(L"、。，．・：；？！ー－）」』】〕〉》…‥ゝゞぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮヵヶ々〜～,.!?:;)", c) != 0; }
static int no_end(WCHAR c) { return c && wcschr(L"（「『【〔〈《(", c) != 0; }
static int brk(const WCHAR *t, int start, int idx)
{
    int j;
    if (idx <= start + 1) return idx;
    if (t[idx] == L' ') return idx + 1;                     /* 空白は前の行の末尾に置く */
    if (is_latin(t[idx]) && is_latin(t[idx - 1])) {
        for (j = idx - 1; j > start && is_latin(t[j - 1]) && idx - j < 24; j--) ;
        if (j > start + 1 && !is_latin(t[j - 1])) return j;
        return idx;
    }
    for (j = idx; j > start + 1 && j > idx - 3 && no_start(t[j]); j--) ;
    if (j != idx) return j;
    if (no_end(t[idx - 1]) && idx - 1 > start + 1) return idx - 1;
    return idx;
}
static const WCHAR *g_wa_t; static int g_wa_last;
static uint32_t g_cnflag;
static int __cdecl brk_a(const WCHAR *t, int idx)
{
    int r;
    if (t != g_wa_t || idx <= g_wa_last) { g_wa_t = t; g_wa_last = 0; }
    r = brk(t, g_wa_last, idx);
    g_wa_last = r;
    return r;
}
static int __cdecl brk_b(const WCHAR *t, int start, int idx) { return brk(t, start, idx); }
/* 元の cmp [フラグ],0（7 バイト）を call に替える。esi（はみ出した位置）を直し、最後に同じ比較をして戻る */
static __declspec(naked) void stub_a(void)
{
    __asm {
        pushad
        mov eax, g_cnflag
        cmp dword ptr [eax], 0
        je a_skip
        push esi
        push dword ptr [ebp + 0Ch]
        call brk_a
        add esp, 8
        mov [esp + 4], eax          ; pushad の ESI
    a_skip:
        popad
        push eax
        mov eax, g_cnflag
        cmp dword ptr [eax], 0
        pop eax
        ret
    }
}
static __declspec(naked) void stub_b(void)
{
    __asm {
        pushad
        mov eax, g_cnflag
        cmp dword ptr [eax], 0
        je b_skip
        push esi
        push dword ptr [ebp - 0Ch]
        push dword ptr [ebp + 0Ch]
        call brk_b
        add esp, 12
        mov [esp + 4], eax
    b_skip:
        popad
        push eax
        mov eax, g_cnflag
        cmp dword ptr [eax], 0
        pop eax
        ret
    }
}
static void patch_wrap(uint32_t a, void *stub)
{
    uint8_t c[7];
    if (!a || *(uint8_t *)a != 0x83 || *(uint8_t *)(a + 1) != 0x3d || *(uint8_t *)(a + 6) != 0) return;
    if (!g_cnflag) g_cnflag = *(uint32_t *)(a + 2);
    if (*(uint32_t *)(a + 2) != g_cnflag) return;
    c[0] = 0xE8; *(int32_t *)(c + 1) = (int32_t)((uint32_t)stub - (a + 5)); c[5] = 0x90; c[6] = 0x90;
    ajp_wr(a, c, 7);
    glog("wrap patched %08x", a);
}

static FARPROC WINAPI hk_GetProcAddress(HMODULE m, LPCSTR n)
{
    FARPROC f = GetProcAddress(m, n);
    if (f && (uintptr_t)n > 0xffff) {
        if (!strcmp(n, "CreateFontW")) { o_CreateFontW = (CreateFontW_t)f; return (FARPROC)hk_CreateFontW; }
#ifdef AJP_TEST
        f = test_getproc(n, f);
#endif
    }
    return f;
}

/* ---- 位置の検索（固定アドレスを持たない） ---- */
uint32_t g_addr[S_COUNT];
static uint32_t g_text_lo, g_text_hi;

static IMAGE_NT_HEADERS *nt_of(HMODULE m)
{
    IMAGE_DOS_HEADER *d = (IMAGE_DOS_HEADER *)m;
    if (!m || d->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    return (IMAGE_NT_HEADERS *)((char *)m + d->e_lfanew);
}

static uint32_t sig_find(const Sig *g)
{
    uint8_t b[200], m[200]; int n = 0, hits = 0, k = -1, i; const char *p = g->pat; uint32_t a, hit = 0, r;
    while (*p && n < 200) {
        if (*p == ' ') { p++; continue; }
        if (p[0] == '?') { b[n] = 0; m[n++] = 0; p += 2; continue; }
        { char h[3]; h[0] = p[0]; h[1] = p[1]; h[2] = 0; b[n] = (uint8_t)strtoul(h, 0, 16); m[n++] = 1; p += 2; }
    }
    for (i = 0; i < n; i++) if (m[i]) { k = i; break; }
    if (k < 0) return 0;
    for (a = g_text_lo; a + n <= g_text_hi; a++) {
        const uint8_t *c = (const uint8_t *)a;
        if (c[k] != b[k]) continue;
        for (i = 0; i < n; i++) if (m[i] && c[i] != b[i]) break;
        if (i < n) continue;
        if (++hits > 1) break;
        hit = a;
    }
    if (hits != 1) { glog("sig %s: %d hits", g->name, hits); return 0; }
    r = hit + g->off;
    if (g->kind == 1) return *(uint32_t *)r;
    if (g->kind == 2) {
        if (*(uint8_t *)r != 0xe8) return 0;
        r = r + 5 + *(int32_t *)(r + 1);
        return (r >= g_text_lo && r < g_text_hi) ? r : 0;
    }
    return r;
}

/* exe のインポート表から dll!fn の IAT の位置を求める */
uint32_t iat_slot(HMODULE exe, const char *dll, const char *fn)
{
    IMAGE_NT_HEADERS *h = nt_of(exe); IMAGE_IMPORT_DESCRIPTOR *d;
    if (!h) return 0;
    d = (IMAGE_IMPORT_DESCRIPTOR *)((char *)exe + h->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    for (; d->Name; d++) {
        IMAGE_THUNK_DATA32 *o, *f;
        if (_stricmp((char *)exe + d->Name, dll)) continue;
        o = (IMAGE_THUNK_DATA32 *)((char *)exe + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        f = (IMAGE_THUNK_DATA32 *)((char *)exe + d->FirstThunk);
        for (; o->u1.AddressOfData; o++, f++) {
            const char *nm;
            if (IMAGE_SNAP_BY_ORDINAL32(o->u1.Ordinal)) continue;
            nm = (const char *)((IMAGE_IMPORT_BY_NAME *)((char *)exe + o->u1.AddressOfData))->Name;
            if (!strcmp(nm, fn)) return (uint32_t)&f->u1.Function;
        }
    }
    return 0;
}

static int resolve(void)
{
    HMODULE exe = GetModuleHandleA(0); IMAGE_NT_HEADERS *h = nt_of(exe); IMAGE_SECTION_HEADER *sec; int i, ok = 1;
    if (!h) return 0;
    sec = IMAGE_FIRST_SECTION(h);
    for (i = 0; i < h->FileHeader.NumberOfSections; i++)
        if (!strncmp((char *)sec[i].Name, ".text", 8)) { g_text_lo = (uint32_t)exe + sec[i].VirtualAddress; g_text_hi = g_text_lo + sec[i].Misc.VirtualSize; }
    if (!g_text_lo) return 0;
    for (i = 0; i < S_COUNT; i++) {
        if (!g_sigs[i].pat) continue;   /* リリース版ではテスト用の式を持たない */
        g_addr[i] = sig_find(&g_sigs[i]);
        glog("sig %-14s %08x", g_sigs[i].name, g_addr[i]);
        if (!g_addr[i] && i < S_TEST_FIRST && i != S_RFIX_PUSH) ok = 0;
    }
    if (ok && *(uint8_t *)A_LOCPARSE_CALL != 0xe8) ok = 0;
    return ok;
}

static void init(void)
{
    char exe[MAX_PATH], *s; uint32_t iat, t;
    GetModuleFileNameA(0, exe, MAX_PATH);
    s = strrchr(exe, '\\'); if (s) s[1] = 0;
    sprintf(g_dir, "%sArx_JP\\", exe);
    MultiByteToWideChar(CP_ACP, 0, g_dir, -1, g_wdir, MAX_PATH);
    {   /* 日本語のパスでも読めるよう、W 版で取り直す */
        WCHAR we[MAX_PATH], *ws;
        GetModuleFileNameW(0, we, MAX_PATH);
        ws = wcsrchr(we, L'\\'); if (ws) ws[1] = 0;
        swprintf(g_wdir, MAX_PATH, L"%sArx_JP\\", we);
    }
    if (!resolve()) { glog("not Arx Fatalis 1.21"); return; }
    load_tsv();
    if (!g_ntr) return;
    load_font();
    /* 解析関数の呼び出しを差し替える */
    t = A_LOCPARSE_CALL;
    o_LocParse = (LocParse_t)(t + 5 + *(int32_t *)(t + 1));
    ajp_wr32(t + 1, (uint32_t)hk_LocParse - (t + 5));
    sub_init();
    patch_wrap(A_WRAP_A, stub_a);
    patch_wrap(A_WRAP_B, stub_b);
    /* utext に無い映像設定の項目名（exe の中の文字列）を差し替える */
    if (A_RFIX_PUSH && *(uint8_t *)A_RFIX_PUSH == 0x68) {
        static const WCHAR rfix[] = L"描画の不具合修正";
        uint32_t v = (uint32_t)rfix;
        ajp_wr(A_RFIX_PUSH + 1, &v, 4);
    }
    iat = iat_slot(GetModuleHandleA(0), "KERNEL32.dll", "GetProcAddress");
    if (iat) ajp_wr32(iat, (uint32_t)hk_GetProcAddress);
    glog("hooks installed (GetProcAddress iat %08x)", iat);
#ifdef AJP_TEST
    test_init();
#endif
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD r, LPVOID p)
{
    (void)p;
    if (r == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        proxy_init();
        init();
    }
    return TRUE;
}
