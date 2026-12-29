# HiAsm Studio

[Русский](README.md) · English · [简体中文](README.zh.md) · [日本語](README.ja.md)

HiAsm Studio is a visual programming IDE built with C++ and Qt. Projects are stored as plain-text `.sha` schemes. Use the element palette to assemble a scheme, the property inspector to configure it, and the form designer to edit its interface. Press **Ctrl+N** to choose a project template, **F7** to build, **F9** to build and run, and **Shift+F9** to stop. Unsaved schemes can run from a temporary directory.

## Windows

Install Qt 6.9.3 for LLVM-MinGW x64, the matching compiler, CMake and Ninja from the Qt SDK, and Python 3 for building package catalogs.

```bat
tools\build_windows.bat release
```

The script builds and launches `build\Windows_LLVM-MinGW-x64-Release\hiasm.exe`. Add `build-only` to skip launching the IDE. In Qt Creator, open the root `CMakeLists.txt` or `HiAsm.pro`, select your Qt kit, and run the `hiasm` target. With NSIS 3 installed, `tools\build_windows.bat installer` creates `build\HiAsm_Setup-x64.exe`. [Windows build guide](MARKDOWN/BUILD_WINDOWS.md)

## Linux and macOS

Install CMake, Ninja, a C++ compiler, Python 3, and Qt 6.9 or later with Widgets, Sql and its SQLite driver, and LinguistTools. If Qt is installed in a custom location, set `CMAKE_PREFIX_PATH` to that kit. Schemes with `WebBrowser` or `Flash` also require Qt WebEngine.

```sh
cmake -S . -B build/qt -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/qt
ctest --test-dir build/qt --output-on-failure
./build/qt/hiasm
```

## Chatbot and MCP

The **Chatbot** opens in the right dock and automatically lists models from running local Ollama, LM Studio, and Strata servers. Use the gear button to add OpenAI or another compatible endpoint. Models with tool support can inspect elements and schemes and request edits, builds, and debugging through HiAsm tools. External MCP clients can connect separately. [MCP and chatbot setup (Russian)](docs/MCP.md)

[Full README (Russian)](README.md) · [C++ package](docs/cpp.md) · [HiAsm 4 compatibility](MARKDOWN/X86_CODEGEN_BRIDGE_PLAN.md)
