# Сборка и установка HiAsm на Windows

## Комплект разработки

Скрипты запускаются из PowerShell или cmd.exe. Нужны Python 3 с модулем sqlite3 и Qt SDK. В Windows проверяется следующая конфигурация.

| Компонент | Каталог или файл по умолчанию | Переменная окружения |
|---|---|---|
| Qt Widgets, Sql, Xml, Serial Port и LinguistTools | `C:/Qt/6.9.3/llvm-mingw_64` | `HIASM_QT_DIR` |
| LLVM-MinGW x64 | `C:/Qt/Tools/llvm-mingw1706_64/bin` | `HIASM_QT_COMPILER_DIR` |
| Ninja | `C:/Qt/Tools/Ninja/ninja.exe` | `HIASM_NINJA` |
| CMake и CTest | `C:/Qt/Tools/CMake_64/bin/cmake.exe` | `HIASM_CMAKE` |
| NSIS 3, только для упаковки | `makensis.exe` из PATH или Program Files (x86) | `HIASM_MAKENSIS` |

## Сборка и проверки

При сборке примеров из установленной папки `packs/<пакет>/example/` HiAsm проверяет права на запись в каталог сборки. Если для записи нужны повышенные права, компилятор работает во временной папке, а Windows запрашивает UAC при копировании готовых файлов в `build/` рядом со схемой. При отмене копирования команда сборки завершается, и приложение не запускается. Изменения открытой схемы можно собрать из редактора, сохраняя исходный файл примера в прежнем виде.

```bat
tools\build_windows.bat debug
tools\build_windows.bat release build-only
tools\build_windows_run-debug.bat check
tools\build_rtcg.bat
powershell -NoProfile -ExecutionPolicy Bypass -File tools/run_all_checks.ps1
```

После сборки и проверок BAT-скрипт запускает `hiasm.exe`. Аргумент `build-only` пропускает запуск. Общая проверка запускает тесты баз, CTest и старт IDE для Debug и Release, затем проверяет установленный Release с системным PATH. Ключ `-Python ПУТЬ` выбирает Python для проверки баз. Ключ `-SkipBuild` использует уже собранные деревья, `-SkipPortable` пропускает проверку установки. Старый аргумент `qt` в BAT-командах и `-QtOnly` в общей проверке принимаются для совместимости.

Скрипты и пресеты CMake `qt69-native-debug` и `qt69-native-release` создают `hiasm.exe` в каталогах `build/Windows_LLVM-MinGW-x64-Debug/` и `build/Windows_LLVM-MinGW-x64-Release/` соответственно. Профили VS Code и Zed используют эти же каталоги. Для нестандартного Qt SDK используйте переменные окружения в скрипте сборки. Абсолютные пути к комплекту в пресетах и профилях отладчика при этом меняются отдельно.

В Qt Creator можно открыть корневой `CMakeLists.txt` или `HiAsm.pro`. Для `HiAsm.pro` выберите комплект Desktop Qt LLVM-MinGW x64 и конфигурацию Debug или Release. В настройках сборки укажите `build/Windows_LLVM-MinGW-x64-Debug/qmake` и `build/Windows_LLVM-MinGW-x64-Release/qmake` соответственно. В этих подпапках qmake размещает `hiasm.exe`, библиотеку Core, RTCG и базы пакетов. Подпапки позволяют использовать обе системы сборки независимо. qmake вызывает `python` из `PATH` для генерации баз, выбрать другой интерпретатор можно через `HIASM_PYTHON`. Установка и тесты определены в CMake.

## Схемы с WebBrowser и Flash

В Windows используется тот же комплект Qt для LLVM-MinGW, что и для обычных C++-схем. Chromium предоставляется Microsoft Edge WebView2 Runtime. При первой сборке схемы HiAsm загружает зафиксированную версию SDK WebView2 из NuGet и сохраняет её в локальном кэше. Для сборки без сети задайте `HIASM_WEBVIEW2_SDK_DIR` с путём к распакованному пакету SDK, содержащему `build/native/include/WebView2.h`. На компьютере, где запускается собранная схема, нужен установленный Evergreen Runtime. [Развёртывание WebView2](https://learn.microsoft.com/en-us/microsoft-edge/webview2/concepts/distribution)

При запуске собранной схемы `WebBrowser` проверяет Microsoft Edge и WebView2 Runtime. Диалог перечисляет отсутствующие компоненты. При наличии WebView2 Runtime область просмотра может работать после сообщения об отсутствии Edge. Ошибка загрузки `WebView2Loader.dll` выводится отдельно.

На Linux и macOS Chromium входит в Qt WebEngine. Установите расширение Qt WebEngine для используемого комплекта Qt. Для отдельного комплекта с той же архитектурой и ABI укажите `HIASM_WEB_QT_DIR`. Исходники сборки Chromium из SDK Qt находятся в `Src/qtwebengine/src/3rdparty/chromium`. [Требования Qt WebEngine 6.9](https://doc.qt.io/archives/qt-6.9/qtwebengine-platform-notes.html)

Для `Flash` HiAsm ищет `ruffle.js` и файлы WebAssembly в `packs/cpp/thirdparty/ruffle/web/packages/selfhosted/dist/`. Соберите эту папку по инструкции Ruffle или скачайте официальный комплект командой `python tools/fetch_ruffle_web.py build/deps/ruffle`. Для комплекта в другом каталоге задайте `HIASM_RUFFLE_DIR`. Установка HiAsm через CMake включает локальный `dist`, если он доступен. При сборке схемы HiAsm встраивает Ruffle в исполняемый файл. [Сборка Ruffle из исходников](https://github.com/ruffle-rs/ruffle/tree/master/web#building-from-source)

Подключите `doPlay` к событию схемы и задайте `FileName` или подайте значение на одноимённую точку. Относительный путь разрешается от рабочей папки программы. При запуске из IDE это папка схемы. Поддерживаются локальный SWF и HTTP(S), если сервер разрешает загрузку через CORS. Локальный проигрыватель получает доступ к выбранному SWF. Для фильма с отдельными внешними ресурсами используйте доступный по HTTP(S) адрес. `doPause` переключает паузу, `doStop` перезагружает фильм в остановленном состоянии.

Покадровые точки требуют сборки Ruffle из `packs/cpp/thirdparty/ruffle` с расширением HiAsm. Для чистой копии исходников из корня HiAsm выполните `git -c core.autocrlf=false apply tools/patches/ruffle-frame-api.patch`. В текущую копию расширение уже внесено. `doGoToFrame` начинает воспроизведение с заданного кадра главной дорожки. Нумерация начинается с нуля, как у элемента Delphi. `CurrentFrame` обновляется асинхронно и возвращает `-1`, пока номер недоступен. Официальный архив Self-Hosted подходит для воспроизведения. [API проигрывателя Ruffle](https://ruffle.rs/js-docs/master/interfaces/Player.PlayerV1.html)

```powershell
rustup target add wasm32-unknown-unknown
cargo install wasm-bindgen-cli --version 0.2.127 --locked
$env:CC_wasm32_unknown_unknown = 'C:/Qt/Tools/llvm-mingw1706_64/bin/clang.exe'
$env:NODE_ENV = 'development'
cd packs/cpp/thirdparty/ruffle/web
npm.cmd ci --ignore-scripts
npm.cmd run build --workspace=ruffle-core
npm.cmd run build --workspace=ruffle-selfhosted
```

Проверка `tests/qt_web_widgets_test.py --timeline` использует SWF из трёх кадров и проверяет переход и чтение кадра в сгенерированной схеме.

`WebBrowser` возвращает в `Page` снимок HTML после завершения загрузки. Он доступен к моменту `onNavigate`. `CurrentURL` возвращает текущий адрес. `doSavePage` сохраняет HTML без отдельных ресурсов страницы.

F7 и F9 помещают результат в `build/qt-webview2/` в Windows и в `build/qt-webengine/` в Linux и macOS. Эти папки создаются рядом со схемой. В Windows HiAsm копирует туда DLL и плагины Qt, библиотеки LLVM-MinGW и `WebView2Loader.dll`. При вызове `hiasm --build` задайте путь к EXE в отдельной папке. Для распространения используйте Release и передавайте всю папку.

## Каталоги и установка

CMake пересобирает базы четырёх пакетов из `elements.sql` и регистрирует C++ в копии главной базы. Сборка пишет только в выходной каталог. Установка включает эти базы, исходные данные пакетов, RTCG для `cpp`, `web` и `modules`, приложения и плагины Qt.

`tools/validate_databases.ps1` собирает эти же пять баз во временных файлах и проверяет целостность, таблицы и регистрацию пакета C++.

```powershell
.\tools\build_windows.ps1 -Configuration Release -InstallDir C:\Temp\HiAsm
.\tools\smoke_windows.ps1 -InstallDir C:\Temp\HiAsm
```

`hiasm.exe` запускается из корня установки. В том же каталоге находятся DLL Qt, `packs/`, `int/` и папки плагинов, например `platforms/` и `sqldrivers/`. Для сборки схем из переносимой копии нужен Qt SDK с компилятором. Проверка запуска открывает поставляемую схему в режиме offscreen с очищенными путями к SDK и плагинам.

## Установщик NSIS

```bat
tools\build_windows.bat installer
```

Скрипт создаёт отдельный каталог в `build/windows-installer/`, выполняет установку CMake и проверяет её запуск. В `packs/cpp/compiler/` добавляются LLVM-MinGW, Qt SDK, CMake и Ninja для сборки проектов на компьютере пользователя. В комплект LLVM-MinGW входят библиотеки x64 и x86. Библиотеки x86 нужны для сборки помощника Gentee. Перед упаковкой скрипт собирает и запускает пробные программы для обеих архитектур и проверяет JavaScript, если в SDK есть Qt Qml. Каталог `qml/` поставляется вместе с SDK, поскольку конфигурация CMake для Qt Qml ссылается на его плагины. NSIS создаёт `build/HiAsm_Setup-x64.exe`. Вариант для компьютера с уже установленным SDK собирается командой `tools/build_windows_installer.ps1 -RuntimeOnly` и сохраняется в `build/runtime/HiAsm_Setup-x64.exe`.

HiAsm Studio по умолчанию устанавливается в `Program Files\HiAsm Studio`. Ярлык в меню «Пуск» запускает `hiasm.exe` из этой папки. При обновлении установщик убирает прежние файлы программы из `qt/` и удаляет оттуда пустые папки.

NSIS включает подписанный загрузчик `thirdparty/MicrosoftEdgeWebview2Setup.exe`. Если WebView2 Runtime отсутствует, установщик запускает загрузчик Microsoft в тихом режиме. Для загрузки Runtime нужен интернет. Загрузчик остаётся в папке `redist` установленного HiAsm Studio. [Развёртывание WebView2 Runtime](https://learn.microsoft.com/microsoft-edge/webview2/concepts/distribution#online-only-deployment)

## Распространение собранной программы

При сборке нативных схем в Windows HiAsm помещает библиотеки компилятора рядом с EXE. Для графических схем туда же копируются DLL Qt и плагины, в том числе `platforms/qwindows.dll`. Программу можно запустить напрямую на компьютере без Qt SDK и компилятора. Для передачи программы копируйте весь выходной каталог. Дополнительные компоненты, которые загружает сама схема, поставляются отдельно, например WebView2 Runtime или BASS.

Чтобы собрать уже готовую программу в отдельную папку с манифестом, можно использовать скрипт упаковки. В следующей команде `--runtime` указывает на комплект компилятора из полного установщика, а `--output` — на новую папку.

```powershell
py -3 tools/package_cpp_windows.py --executable Project.exe --runtime "C:/Program Files/HiAsm Studio/packs/cpp/compiler" --output Project-portable
```

Для приложения Qt скрипт вызывает `windeployqt`. В результат входят нужные DLL, плагины и `distribution.json` с контрольными суммами. `tools/run_all_checks.ps1 -Package -CppRuntime ПУТЬ` дополнительно проверяет создание и автономный запуск такой поставки.

## Историческая реализация

Код прежней IDE и её тесты сохранены для сверки поведения при переносе. Их отдельная точка конфигурации — `cmake/gtk-reference/`. История платформенных исправлений находится в [отчёте GTK4](GTK4_RUNTIME_FIXES.md). Для повседневной разработки Qt используется корневой CMake-проект.

Сценарии `build_gtk4_runtime.ps1`, `check_gtk4_contract.ps1`, `deploy_gtk_runtime.ps1`, `update_cpp_runtime.ps1`, `setup_cpp_linux.sh` и `test_cpp_package.sh` относятся к прежнему рантайму. Для упаковки старого приложения через `package_cpp_windows.py` укажите `--legacy-gtk4`.

`tools/setup_wsl.ps1 -Gui -QtDir /путь/к/Qt` проверяет комплект Qt 6.9+ и CMake 3.22+ внутри дистрибутива WSL. `-VerifyGui` также компилирует и открывает тестовое окно. `-InstallDependencies` устанавливает системные инструменты сборки, путь к Qt SDK задаётся отдельно. Wine используется для запуска прежних пакетов HiAsm 4.

## Проверенные сценарии Windows

На Windows 21 ноября 2026 года в Debug и Release прошли все 13 тестов CTest. Сквозные тесты вызывают F9 из IDE для консольной программы, формы C++ и формы Core. Редактор форм проверяется перетаскиванием, изменением размера, отменой и переключением темы. Для этих тестов используется платформа Qt `offscreen`. Переключение тёмной и светлой палитр также проверено с плагином `windows`.

В Qt Creator комплект Desktop Qt 6.9.3 LLVM-MinGW x64 собирает `HiAsm.pro` в обеих конфигурациях. Исполняемые файлы находятся в подпапках `qmake/` соответствующих каталогов Debug и Release. Проверка `--check` открывает `QtForm.sha`, а `--build` собирает `hello.sha`.

Проверка переносимой установки также открывает `QtForm.sha`. Отдельная команда `-Package` проверяет запуск собранной программы с DLL из собственной папки.

8 декабря 2026 года полный установщик проверен в Windows Sandbox. Тихая установка в каталог с пробелами и кириллицей зарегистрировала приложение. При системном `PATH` IDE открыла `QtForm.sha`, а компилятор из комплекта собрал и запустил `hello.sha` и Qt-схему с `COMEX`, `VBScript` и 32-битным помощником Gentee. Тихое удаление убрало файлы программы и регистрацию, сохранив отдельный тестовый файл пользователя.
