# アークス・ファタリス 日本語化プロジェクト

アークス・ファタリス（Arx Fatalis）を日本語で遊べるようにする、非公式のファンメイド日本語化プロジェクトです。
Steam で販売されている版と、オープンソースのエンジン Arx Libertatis の両方に対応しています。
開発元・販売元とは関係ありません。

- サイト（作品の紹介・入れ方）: https://higesho.github.io/arx-ja/
- ダウンロード: [リリース](https://github.com/higesho/arx-ja/releases)

## 作品一覧

| 作品 | 状態 | ダウンロード |
|---|---|---|
| アークス・ファタリス（Arx Fatalis） | 公開中 | [Arx_JP.zip](https://github.com/higesho/arx-ja/releases/tag/arx-v1.0) |
| アークス・ファタリス Arx Libertatis 版（Arx Libertatis 1.2.1） | 公開中 | [ArxLibertatis_JP.zip](https://github.com/higesho/arx-ja/releases/tag/libertatis-v1.0) |

入れ方と外し方は、サイトの作品のページをご覧ください。
パッチは、ゲームのファイルを書き換えません。配布物には原作のプログラムやデータは入っていません。

## ソース

`src/arx/` は、日本語化 DLL（`dinput.dll`）のソースです。Visual Studio 2022 の `build.bat` でビルドします（`build.bat test` は確認用の版）。

DLL は exe の中の位置を固定値で持たず、起動時に `sigs.h` のパターンで探します。`sigs.h` は `mksig.py`（Python と pefile が必要）が Steam 版の `arx.exe`（v1.21）から作ります。`proxy.c` と `dinput.def` は `gen_proxy.py` が Windows の `dinput.dll` から作ります。

`src/libertatis/` は、Arx Libertatis 版で挿絵の場面の字幕を出す DLL（`bin\x64\dbghelp.dll`）のソースです。文章は Arx Libertatis 自身が訳文ファイル（`localisation\utext_japanese.ini` など）とフォントから読むので、この DLL は字幕と、exe の中に英語で書かれた 5 語の置き換えだけをします。Visual Studio 2022 の `build.bat` でビルドします（`build.bat test` は確認用の版）。exe の中の位置は起動のたびに探します。`proxy.c`・`dbghelp.def`・`proxy_jmp.asm` は `gen_proxy.py` が Windows の `dbghelp.dll` から作ります。

## ご意見・誤訳の報告

誤訳や不自然な訳に気づいたら、Issues で教えてください。

## クレジット・権利

- Arx Fatalis の権利は Arkane Studios（ZeniMax Media）にあります。ゲームの画像・文章の権利は原作の権利者にあります。
- Arx Libertatis は、Arx Libertatis の開発者たちによるオープンソースのソフトウェアです。このプロジェクトは Arx Libertatis の開発者とは関係ありません。
- 文字の表示には BIZ UD明朝（Copyright 2022 The BIZ UDMincho Project Authors、SIL Open Font License 1.1）を使っています。
