# HiAsm Studio

[Русский](README.md) · [English](README.en.md) · [简体中文](README.zh.md) · 日本語

HiAsm Studio は C++ と Qt で開発されたビジュアルプログラミング IDE です。プロジェクトはテキスト形式のスキーム `.sha` として保存されます。パレットで要素を追加し、プロパティパネルで設定を変更し、フォームデザイナーで画面を編集できます。**Ctrl+N** でテンプレートを選択し、**F7** でビルド、**F9** でビルドして実行、**Shift+F9** で停止します。未保存のスキームも一時フォルダーから実行できます。

## Windows

LLVM-MinGW x64 用の Qt 6.9.3、対応するコンパイラー、Qt SDK の CMake と Ninja、パッケージカタログの生成に使う Python 3 をインストールします。

```bat
tools\build_windows.bat release
```

このスクリプトは `build\Windows_LLVM-MinGW-x64-Release\hiasm.exe` をビルドして起動します。起動せずにビルドする場合は `build-only` を追加します。Qt Creator ではルートの `CMakeLists.txt` または `HiAsm.pro` を開き、Qt キットを選んで `hiasm` ターゲットを実行します。NSIS 3 があれば、`tools\build_windows.bat installer` で `build\HiAsm_Setup-x64.exe` を作成できます。[Windows ビルドガイド（ロシア語）](MARKDOWN/BUILD_WINDOWS.md)

## Linux と macOS

CMake、Ninja、C++ コンパイラー、Python 3、および Qt 6.9 以降が必要です。Qt には Widgets、Sql と SQLite ドライバー、LinguistTools を含めます。Qt を別の場所にインストールした場合は `CMAKE_PREFIX_PATH` を設定します。`WebBrowser` または `Flash` を使うスキームには Qt WebEngine も必要です。

```sh
cmake -S . -B build/qt -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/qt
ctest --test-dir build/qt --output-on-failure
./build/qt/hiasm
```

## チャットボットと MCP

チャットボットは右側のドックに表示され、動作中のローカル Ollama、LM Studio、Strata のモデルを自動で一覧に追加します。歯車ボタンから OpenAI や他の互換エンドポイントを追加できます。ツール呼び出しに対応するモデルは、HiAsm のツールで要素やスキームを調べ、編集・ビルド・デバッグを要求できます。外部クライアントも MCP に接続できます。[MCP とチャットボットの設定（ロシア語）](docs/MCP.md)

[README の全文（ロシア語）](README.md) · [C++ パッケージ](docs/cpp.md) · [HiAsm 4 との互換性](MARKDOWN/X86_CODEGEN_BRIDGE_PLAN.md)
