/* 検索式フックのパターン（tools/mksig.py が Steam 版 arx.exe 1.21 の .text から作る。手で直さない）
   pat: 伏せ字付きバイト列、off: 一致位置から目的の位置までの距離
   kind 0: その位置、1: その位置の 4 バイト値（即値のアドレス）、2: その位置の call の行き先 */
#pragma once
typedef struct { const char *name, *pat; int off, kind; } Sig;
enum { S_LOCPARSE_CALL, S_CINESND_CALL, S_WRAP_A, S_WRAP_B, S_RFIX_PUSH, S_CINE_NAME, S_COUNT, S_TEST_FIRST = 5 };
#ifdef AJP_SIGS_TABLE
static const Sig g_sigs[S_COUNT] = {
    { "LOCPARSE_CALL", "56 89 4d 08 e8 ?? ?? ?? ?? 56 e8 ?? ?? ?? ?? 83 c4 0c c7 45", 4, 0 },   /* Steam 0046df94 */
    { "CINESND_CALL", "b5 ?? ?? ?? ?? 03 05 ?? ?? ?? ?? 50 e8 ?? ?? ?? ?? 83 c4 04 89 04 b5 ?? ?? ?? ?? b8", 12, 0 },   /* Steam 00437d78 */
    { "WRAP_A", "83 3d ?? ?? ?? ?? 00 74 03 4e eb 14 83 f8 20 74", 0, 0 },   /* Steam 0050f8a3 */
    { "WRAP_B", "83 3d ?? ?? ?? ?? 00 74 66 8b fe 2b 7d f4 8d 04", 0, 0 },   /* Steam 0050f9c2 */
    { "RFIX_PUSH", "16 51 c7 04 24 00 00 80 3f 8b c8 68 ?? ?? ?? ?? 83 ec 08 c7 44 24 04 00 00 00 00 f3 0f 11 04 24 68 ?? ?? ?? ?? ff 35 ?? ?? ?? ?? 6a ff e8 ?? ??", 32, 0 },   /* Steam 0047df8d */
#ifdef AJP_TEST
    { "CINE_NAME", "84 c0 75 eb ba ?? ?? ?? ?? 8b f2 ?? ?? ?? ?? 8a 02 42 84 c0", 5, 1 },   /* Steam 005158d5（テスト用） */
#endif
};
#endif
