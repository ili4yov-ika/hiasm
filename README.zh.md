# HiAsm Studio

[Русский](README.md) · [English](README.en.md) · 简体中文 · [日本語](README.ja.md)

HiAsm Studio 是用 C++ 和 Qt 开发的可视化编程 IDE。项目以纯文本 `.sha` 方案保存。可以从元件面板添加元件，在属性面板中配置元件，并用窗体设计器编辑界面。按 **Ctrl+N** 选择项目模板，按 **F7** 构建，按 **F9** 构建并运行，按 **Shift+F9** 停止。尚未保存的方案可以在临时目录中运行。

## Windows

安装适用于 LLVM-MinGW x64 的 Qt 6.9.3、配套编译器、Qt SDK 中的 CMake 和 Ninja，以及用于生成包目录的 Python 3。

```bat
tools\build_windows.bat release
```

脚本会构建并运行 `build\Windows_LLVM-MinGW-x64-Release\hiasm.exe`。加上 `build-only` 参数可仅构建。在 Qt Creator 中打开根目录的 `CMakeLists.txt` 或 `HiAsm.pro`，选择 Qt 构建套件并运行 `hiasm` 目标。安装 NSIS 3 后，可执行 `tools\build_windows.bat installer` 生成 `build\HiAsm_Setup-x64.exe`。[Windows 构建指南（俄语）](MARKDOWN/BUILD_WINDOWS.md)

## Linux 和 macOS

安装 CMake、Ninja、C++ 编译器、Python 3，以及 Qt 6.9 或更高版本。Qt 需要包含 Widgets、Sql、SQLite 驱动和 LinguistTools。若 Qt 安装在自定义路径，请设置 `CMAKE_PREFIX_PATH`。包含 `WebBrowser` 或 `Flash` 的方案还需要 Qt WebEngine。

```sh
cmake -S . -B build/qt -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/qt
ctest --test-dir build/qt --output-on-failure
./build/qt/hiasm
```

## 聊天助手和 MCP

聊天助手默认显示在右侧停靠区，自动列出正在运行的本地 Ollama、LM Studio 和 Strata 提供的模型。通过齿轮按钮可添加 OpenAI 或其他兼容端点。支持工具调用的模型可以查看方案和元件，并通过 HiAsm 工具请求编辑、构建和调试。外部客户端也可以独立连接 MCP。[MCP 和聊天助手配置（俄语）](docs/MCP.md)

[完整 README（俄语）](README.md) · [C++ 包](docs/cpp.md) · [HiAsm 4 兼容性](MARKDOWN/X86_CODEGEN_BRIDGE_PLAN.md)
