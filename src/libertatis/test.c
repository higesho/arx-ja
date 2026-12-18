/* 確認用（build.bat test のときだけ入る）
 *   窓の題名を「ArxJP AL TEST」にする（撮影や操作を、この固有の題名で行うため）
 *   ArxJP\cmd.txt に書いた命令を 1 回ずつ実行して消す
 *     cine <台詞名>   その台詞を流して字幕を出す
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

void test_play(const char *name);

static DWORD g_last;

void test_frame(void *win)
{
    (void)win;
    static int titled;
    if (!titled) {
        HWND h = GetActiveWindow();
        DWORD pid;
        h = NULL;
        for (HWND w = FindWindowExW(NULL, NULL, NULL, NULL); w; w = FindWindowExW(NULL, w, NULL, NULL)) {
            GetWindowThreadProcessId(w, &pid);
            if (pid == GetCurrentProcessId() && IsWindowVisible(w)) { h = w; break; }
        }
        if (h) { SetWindowTextW(h, L"ArxJP AL TEST"); titled = 1; }
    }
    DWORD now = GetTickCount();
    if (now - g_last < 200) return;
    g_last = now;
    WCHAR p[MAX_PATH];
    GetModuleFileNameW(GetModuleHandleW(L"dbghelp.dll"), p, MAX_PATH);
    WCHAR *s = wcsrchr(p, L'\\'); if (s) wcscpy(s + 1, L"ArxJP\\cmd.txt");
    FILE *f = _wfopen(p, L"r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "cine ", 5)) test_play(line + 5);
    }
    fclose(f);
    _wremove(p);
}
