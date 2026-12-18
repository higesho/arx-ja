# 検索式フックのパターンを Steam 版 arx.exe（1.21）の .text から作り、src/sigs.h に書く
#   python mksig.py <arx.exe のパス>   （sigs.h をこのフォルダに書く）
# 各パターンは「伏せ字付きバイト列」「一致位置からの距離」「種類」。実行時は DLL が .text を検索して位置を得る。
#   種類 0: 一致位置+距離がその位置（関数の先頭や call 命令）
#   種類 1: 一致位置+距離にある 4 バイトの値（命令の即値＝データのアドレス）
#   種類 2: 一致位置+距離にある call（e8 rel32）の行き先
#   伏せる: arx.exe には再配置表がないので、イメージ内を指す 4 バイト値はすべて伏せる。call/jmp/jcc の rel32 も伏せる
import os, struct, sys
import pefile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
EXE = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, '..', 'arx.exe')
HERE = os.path.dirname(os.path.abspath(__file__))

pe = pefile.PE(EXE)
BASE = pe.OPTIONAL_HEADER.ImageBase
IMG_END = BASE + pe.OPTIONAL_HEADER.SizeOfImage
for s in pe.sections:
    if s.Name.rstrip(b'\0') == b'.text':
        CVA = BASE + s.VirtualAddress
        CODE = s.get_data()[:s.Misc_VirtualSize]

MASKED = bytearray(len(CODE))
for i in range(len(CODE) - 3):
    v = struct.unpack_from('<I', CODE, i)[0]
    if BASE <= v < IMG_END:
        for k in range(4): MASKED[i + k] = 1
for i in range(len(CODE) - 5):
    b = CODE[i]
    if b in (0xe8, 0xe9):
        t = CVA + i + 5 + struct.unpack_from('<i', CODE, i + 1)[0]
        if CVA <= t < CVA + len(CODE):
            for k in range(1, 5): MASKED[i + k] = 1
    if b == 0x0f and 0x80 <= CODE[i + 1] <= 0x8f and i + 6 <= len(CODE):
        t = CVA + i + 6 + struct.unpack_from('<i', CODE, i + 2)[0]
        if CVA <= t < CVA + len(CODE):
            for k in range(2, 6): MASKED[i + k] = 1

def hits(lo, hi, limit=2):
    pat = CODE[lo:hi]; m = [not MASKED[j] for j in range(lo, hi)]
    k = next((j for j in range(len(m) - 3) if all(m[j:j + 4])), None)
    if k is None: return None
    key = pat[k:k + 4]; out = []; i = CODE.find(key)
    while i >= 0:
        s = i - k
        if s >= 0 and s + len(pat) <= len(CODE) and all(not mm or CODE[s + j] == pat[j] for j, mm in enumerate(m)):
            out.append(s)
            if len(out) >= limit: break
        i = CODE.find(key, i + 1)
    return out

def make(va, pres=(0, 8, 16, 24, 32), minpost=16):
    t = va - CVA
    for post in range(minpost, 161, 4):
        for pre in pres:
            lo, hi = t - pre, t + post
            if lo < 0: continue
            if sum(1 for j in range(lo, hi) if not MASKED[j]) < 12: continue
            if hits(lo, hi) == [lo]:
                s = ' '.join('??' if MASKED[j] else '%02x' % CODE[j] for j in range(lo, hi))
                return s, pre
    return None

def calls_to(target):
    out = []
    for i in range(len(CODE) - 5):
        if CODE[i] == 0xe8 and CVA + i + 5 + struct.unpack_from('<i', CODE, i + 1)[0] == target: out.append(CVA + i)
    return out

# (名前, Steam 版の位置, 種類)
#   種類 0 はその位置で探す（見つからなければ失敗）
#   種類 2 は call 命令の位置で探し、その行き先を得る
SIGS = [
    ('LOCPARSE_CALL', 0x46df94, 0),   # utext の解析関数 (wchar_t *buf, int len) を呼ぶ call（ローカライズ初期化内）
    ('CINESND_CALL',  0x437d78, 0),   # シネマティックの音を鳴らす call（引数は wav のパス、戻り値は音の番号）
    ('WRAP_A',        0x50f8a3, 0),   # 折り返し（高さを測る側）：行からはみ出した所の cmp [中国語フラグ],0
    ('WRAP_B',        0x50f9c2, 0),   # 折り返し（描く側）：同上
    ('RFIX_PUSH',     0x47df8d, 0),   # 映像設定の push L"Enable Rendering Fix"（utext に無い項目名。見つからなくても動く）
]
TEST_SIGS = [
    ('CINE_NAME',     0x5158d5, 1),   # mov edx, <保留中のシネマティック名のバッファ>（+1 が即値）
]

if __name__ == '__main__':
    out = []
    for name, va, kind in SIGS + TEST_SIGS:
        r = make(va, (0, 4, 8, 12, 16, 24, 32))
        if not r: raise SystemExit('not unique: %s %08x' % (name, va))
        s, pre = r
        if kind == 1: pre += 1          # 一致位置から即値までの距離（命令の 1 バイト目の次）
        out.append((name, s, pre, kind, va))
        print('%-14s kind=%d site=%08x pre=%2d len=%d' % (name, kind, va, pre, len(s.split())))
    lines = ['    { "%s", "%s", %d, %d },   /* Steam %08x */' % (n, s, pre, k, site) for n, s, pre, k, site in out[:len(SIGS)]]
    lines += ['#ifdef AJP_TEST'] + ['    { "%s", "%s", %d, %d },   /* Steam %08x（テスト用） */' % (n, s, pre, k, site) for n, s, pre, k, site in out[len(SIGS):]] + ['#endif']
    hdr = ('/* 検索式フックのパターン（tools/mksig.py が Steam 版 arx.exe 1.21 の .text から作る。手で直さない）\n'
           '   pat: 伏せ字付きバイト列、off: 一致位置から目的の位置までの距離\n'
           '   kind 0: その位置、1: その位置の 4 バイト値（即値のアドレス）、2: その位置の call の行き先 */\n'
           '#pragma once\n'
           'typedef struct { const char *name, *pat; int off, kind; } Sig;\n'
           'enum { ' + ', '.join('S_' + e[0] for e in SIGS + TEST_SIGS) + ', S_COUNT, S_TEST_FIRST = %d };\n' % len(SIGS) +
           '#ifdef AJP_SIGS_TABLE\n'
           'static const Sig g_sigs[S_COUNT] = {\n' + '\n'.join(lines) + '\n};\n'
           '#endif\n')
    d = HERE
    if not os.path.isdir(d): d = os.path.dirname(os.path.abspath(__file__))
    open(os.path.join(d, 'sigs.h'), 'w', encoding='utf-8', newline='\r\n').write(hdr)
    print(os.path.join(d, 'sigs.h'))
