/* Arx Fatalis 日本語化 DLL の共通宣言 */
#pragma once
#include <windows.h>
#include <stdint.h>
#include "sigs.h"

extern char g_dir[MAX_PATH];
extern uint32_t g_addr[S_COUNT];
#define A_LOCPARSE_CALL g_addr[S_LOCPARSE_CALL]
#define A_CINESND_CALL  g_addr[S_CINESND_CALL]
#define A_CINE_NAME     g_addr[S_CINE_NAME]
#define A_WRAP_A        g_addr[S_WRAP_A]
#define A_WRAP_B        g_addr[S_WRAP_B]
#define A_RFIX_PUSH     g_addr[S_RFIX_PUSH]
extern WCHAR g_face[64];
void sub_put(const WCHAR *k, int kn, const WCHAR *v, int vn);
void sub_init(void);
#ifdef AJP_TEST
struct IDirectDrawSurface7;
void test_frame(struct IDirectDrawSurface7 *src);
#endif

void ajp_wr(uint32_t a, const void *p, int n);
void ajp_wr32(uint32_t a, uint32_t v);
uint8_t *read_all(const char *path, int *n);
uint32_t iat_slot(HMODULE exe, const char *dll, const char *fn);

#ifdef AJP_TEST
void glog(const char *fmt, ...);
#else
#define glog(...) ((void)0)
#endif
