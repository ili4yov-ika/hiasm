# x86 CodeGen bridge для пакетов HiAsm 4

Пункт CHECKLIST: «Реализовать отдельный x86 CodeGen bridge и подключение внешнего Delphi formedit; Wine не заменяет этот протокол».

## Проверенные факты (2026-11-05)

- Delphi-пакет HiAsm 4 (`Elements/delphi/CodeGen.dll`, `make/make_*.dll`) собран как PE32 i386. x64 IDE не может загрузить эти DLL.
- CGT содержит 85 функций. Их порядок в `Elements/CGTShare.pas` HiAsm 4 совпадает с таблицей `CGT[]` в [src/CodeGen.cpp](../src/CodeGen.cpp). Функции CGT используют `stdcall`, точки входа CodeGen и make используют `cdecl`.
- `buildMakePrj` и `buildCompliteProc` получают указатель на запись. Это видно в дизассемблированном `make_exe.dll`: `mov eax,[ebp+8]`.
- `buildProcessProc` возвращает в `result` Delphi-запись `MainForm: string; Units, IBody: PStrList` (списки KOL). Её читает только `make_*.dll`, поэтому CodeGen и make работают в одном x86-процессе.
- CodeGen записывает `def.inc` и `hi<Name>.pas` в каталог `GetParam(PARAM_CODE_PATH)`. Внешний пакет в IDE доступен только для чтения, поэтому мост возвращает там рабочий каталог.
- 9 модулей пакета подключают `def.inc` через `{$include}`, а Delphi ищет его рядом с исходником. Поэтому сборка идёт в копии всего каталога `code` (11 МБ, 894 файла).
- `IS_EDIT` стоит у элементов с секцией `[Edit]` в INI. `CodeGen.dpr` передаёт им родителя (`THIMainForm.Create(nil)`) и вызывает `Init`; без флага вызов не компилируется. `EditMulti` и `EditMultiEx` секции `[Edit]` не имеют, их `Create` без параметров.
- Ресурсы (по коду `HiAsm.exe`, методы ресурсов около `0x5697c0`, `resAddIcon` около `0x554768`). Пустая иконка даёт имя `ASMA`. Строка `ASMA ICON "..\int\main.ico"` попадает в `allres.rc`, только если у главного элемента нет иконки; иначе форма получает `LoadIcon(hInstance,'')` и падает с Access violation. Остальные строки: `<pref>ICON<n> ICON`, `<pref>BITMAP<n> BITMAP`, `<pref>WAVE<n> 100 LOADONCALL`, `<pref>STREAM<n> 100`, `<pref>Str<n> 100` (счётчик строк начинается с 1). `Share.pas` читает тип 100 как сырые байты.
- Данные ресурсов в `.sha` записаны как `[ZIP<размер LE, 4 байта><zlib>]` или `[<hex>]`. Внутри лежит готовый файл (`.ico`, `.bmp` с заголовком `BM`).
- Сопоставление проектов с make-DLL и команды компиляторов хранятся в `Int/hiasm.db` HiAsm 4 (таблицы `projects`, `compilers`, `pack_compilers`). `MainForm` → `make_exe.dll`, расширение результата `exe`; активный компилятор — `compiler\delphi\dcc32.exe "%fname%" "-U%opath%." -Q`. Расширение в `Elements.db` пакета не хранится, его читают из `Int/hiasm.db`.
- dcc32 из HiAsm 4 не загружает `RLINK32.DLL`, если его запускать через glib spawn. При запуске через `CreateProcess` с рабочим каталогом компилятора он работает.
- FTCG-элементы: CodeGen загружает `GetStartDir + 'Elements\Delphi\FTCG_CodeGen.dll'`, где `GetStartDir` — каталог процесса-хоста.
- x86-инструменты: MinGW i686 не установлен, встроенный в HiAsm 4 FPC 1.9.6 урезан под KOL. Мост написан на FPC 3.2.2 i386-win32, который `tools/setup_fpc_windows.ps1` ставит в `build/deps`; MSYS2 не меняется. Таблица CGT описана заново в `src/hiasm4_cgbridge/Cgt.pas`: в `src/FTCG/CGTShare.pas` порядок полей тот же, но соглашение `cdecl`.
- Установленный Delphi-пакет использует встроенный редактор HiAsm 4. В `Elements/delphi/make` нет `formedit.exe`. В Qt IDE формы Delphi также можно редактировать во встроенном режиме.

## Архитектура

```
IDE (x64), src/LegacyBuild.cpp          hiasm4_cgbridge.exe (x86, FPC)
1. копия <пакет>/code в work
2. копия моста и FTCG_CodeGen.dll в work\host (раскладка HiAsm 4)
3. sdkSerialize() -> scheme.json  -->  CodeGen.dll + make_<тип>.dll: .dpr, hi*.pas,
                                       файлы ресурсов, allres.rc
4. GoRC /r allres.rc -> allres.res
5. компилятор из hiasm.db (CreateProcess)
6. --complete                     -->  buildCompliteProc: перенос результата
```

Командные строки моста: `--codegen <dll> --make <dll> --scheme <json> --work <dir> --project <файл.dpr> [--rc <allres.rc> --default-icon <main.ico>]` и `--complete --make <dll> --project <файл.dpr> --app <файл>`. Строки stdout используют префиксы `cgt_on_debug`: `!` ошибка, `#` трассировка, `@` информация.

Сериализатор ([src/SdkSerializer.cpp](../src/SdkSerializer.cpp)) заранее вычисляет ответы в семантике HiAsm 4: флаги `IS_*`, признак значения по умолчанию, имена динамических точек, реальные связи через хабы, значения `data`/`array`/`font`. Свойства-ресурсы передаются исходным текстом HiAsm 4.

`buildLegacyProject()` ([src/LegacyBuild.h](../src/LegacyBuild.h)) выполняет всю цепочку; `legacyActiveCompiler()`, `legacyProjectMaker()` и `legacyProjectExtension()` читают `Int/hiasm.db`. Подстановки в команде компилятора: `%fname%` — `.dpr` в work, `%opath%` и `%upath%` — work, `%curdir%` — корень HiAsm 4, `%oname%` — имя результата.

IDE ([src/ProjectBuilder.cpp](../src/ProjectBuilder.cpp)): `ProjectBuilder::build` для схемы legacy-пакета вызывает `buildLegacyScheme` → `buildLegacyProject()`. Корень установки отдаёт `Pack::legacyRoot()`, мост ищется рядом с программой (`dataDir\hiasm4_cgbridge.exe`). Результат `build/<Имя>.exe` лежит рядом со схемой; `ProjectBuilder::run` запускает его. Рабочий каталог удаляется после успешной сборки, после ошибки остаётся для разбора.

## Этапы

1. **Генерация — сделано (2026-11-05).** Сериализатор, мост с 85 функциями CGT, цепочка `buildPrepareProc` → `buildProcessProc` → `buildMakePrj`.
2. **Компиляция — сделано (2026-11-05).** Ресурсы, GoRC, компилятор из `hiasm.db`, `buildCompliteProc`. `cgbridge_test` собирает `new/MainForm.sha` настоящими `CodeGen.dll`, `make_exe.dll`, GoRC и dcc32 из HiAsm 4, запускает exe, проверяет окно с заголовком «Тест» и закрывает его. Второй сценарий задаёт иконку в формате `[ZIP…]` и проверяет `ICON0` в `allres.rc` и в коде, а также побайтное совпадение файла иконки.
3. **IDE — сделано (2026-11-14).** Сборка и запуск legacy-схем через `ProjectBuilder` (см. «Архитектура»). `cgbridge_test` собирает копию `Example/Info.sha` через `ProjectBuilder::build` и запускает `build/Info.exe`.
4. **FTCG и formedit.** Каталог-хост с раскладкой HiAsm 4 даёт `FTCG_CodeGen.dll` для `GetStartDir`. Qt IDE подключает совместимый `formedit` по протоколу прежней IDE.

## Сборка и проверка

FPC 3.2.2 ставится в `build/deps` скриптом `tools/setup_fpc_windows.ps1` (скачивает с freepascal.org, проверяет SHA-256). Мост собирается при `-DHIASM_BUILD_CGBRIDGE=ON` (по умолчанию выключено):

```bash
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/setup_fpc_windows.ps1
cmake -DHIASM_BUILD_CGBRIDGE=ON -DHIASM4_TEST_ROOT="C:/Program Files (x86)/HiAsm" <каталог сборки>
```

Тест `cgbridge` требует `-DHIASM4_TEST_ROOT=<каталог HiAsm 4>`; без него он пропускается (код 77). Тест проверяет `new/MainForm.sha` (окно «Тест», иконка), `Example/Info.sha` через мост и через `ProjectBuilder` (окно «Eorm») и `Example/FTCG/SpeedTest.sha` (окно «:(»).

Если бинарника моста нет, IDE сообщает: «The 32-bit CodeGen bridge is not built; configure with -DHIASM_BUILD_CGBRIDGE=ON».

## Исправлено на этапе 4 (2026-11-14)

- `IS_EDIT` ставится только у элементов с секцией `[Edit]`. Раньше его получали `EditMulti`/`EditMultiEx`, и генератор передавал им родительский контрол: `Too many actual parameters` (`src/SdkSerializer.cpp`).
- Методы вида `doStart%Precision%` сериализуются как `doStart<индекс значения>` (`doStart0` при `Precision = Millisecond`). Генератор строит имена `_work_<имя>` по точке (`src/SdkSerializer.cpp`). Раньше имя терялось, и генератор ссылался на несуществующий `_work_doStart`.
- Разбор `%свойство%` в конфиге брал в имя свойства закрывающий `%` (`Precision%`), поэтому индекс не находился (`src/ElementConfig.cpp`).
- Legacy-элементы с `Sub=` (InlineCode и др.) создаются как `ElementDynPoints`; свойство-список (`data_list`) даёт по точке на каждое имя (`syncNamedPoints` в `src/Elements.cpp`). Раньше такие точки не создавались, и схема `TechSpeedReport` не загружалась.
- Расширение результата берётся из `Int/hiasm.db` (`projects.ext`), а не из `Elements.db`, где его нет.

## Сборка и запуск из Qt IDE

В Windows запустите `tools/setup_fpc_windows.ps1`, затем настройте и соберите мост:

```powershell
cmake --preset qt69-native-debug -DHIASM_BUILD_CGBRIDGE=ON "-DHIASM4_TEST_ROOT=C:/Program Files (x86)/HiAsm"
cmake --build --preset qt69-native-debug --target hiasm qt_legacy_build_test qt_external_form_test
ctest --preset qt69-native-debug -R '^qt_(legacy_build|legacy_web|external_form)$'
```

Без `HIASM4_TEST_ROOT` тесты `qt_legacy_build` и `qt_legacy_web` ищут
HiAsm 4 по тем же путям, что и IDE. При отсутствии установки CTest помечает их
как пропущенные. В Windows Release GitHub Actions используется найденная
установка или распакованный AltBuild 2050 с проверенной SHA-256. В копии из
архива активируется каталог из `Int/hiasm_.db`. Установка проверяется
в режиме чтения. Компиляторы и результаты работают во временной папке.

Для Linux нужен Wine с поддержкой 32-битных Windows-приложений. Взяв `hiasm4_cgbridge.exe` из сборки Windows, положите его рядом с `hiasm` или укажите его путь в `HIASM4_CGBRIDGE`. В `HIASM4_ROOTS` укажите каталог установки HiAsm 4, доступный в Linux и в выбранном префиксе Wine. IDE использует `wine` и `winepath` из `PATH`. Их пути можно задать в `HIASM_WINE` и `HIASM_WINEPATH`, а префикс — в стандартной переменной `WINEPREFIX`.

В `packs/_hiasm4/paths.ini` можно указать несколько установок, по одной на строку. IDE также читает `packs/hiasm4/paths.ini` и выбирает его первым, если присутствуют оба файла в одном корне пакетов. Относительные пути считаются от каталога файла. В списке по умолчанию есть стандартные каталоги префикса Wine. Переменная `HIASM4_ROOTS` задаёт свой список путей через точку с запятой.

Под Linux нативная IDE передаёт Windows-инструментам пути выбранного префикса, а Wine запускает мост, GoRC, компилятор из `Int/hiasm.db` и полученный EXE. Мост внутри Wine по-прежнему выполняет вызовы CGT, CodeGen и make. Пакеты Python и VBS без назначенного компилятора публикуют исходный сценарий, созданный make-DLL.

### Отладка Delphi и FlatAsm

Для Delphi поддерживаются проекты `MainForm`, `SimpleForm` и `Console`. Для FlatAsm поддерживается `MainForm`. Меню **Запуск** предлагает пошаговую, анимационную отладку и трассировку. Чтобы увидеть остановку, запустите событие на соединённой точке схемы. Команда «Шаг» пропускает текущее событие до следующей связи. «Продолжить» оставляет запись событий в панели трассировки.

Для каждой сессии Qt IDE открывает локальный UDP-порт. x86-мост передаёт порт генератору и сохраняет соответствие его идентификаторов соединениям схемы. Временная копия рантайма включает трассировку при запуске. FlatAsm передаёт идентификатор конечной точки, поэтому IDE показывает связь у этой точки. Сборка для отладки записывает результат в `build-debug/`.

На Windows `qt_legacy_build` проходит три режима отладки через Qt IDE для Delphi и FlatAsm. На Linux под Wine 9.0 обе схемы собраны через мост. Проверены получение и подтверждение трёх последовательных событий по UDP и завершение обоих приложений.

### Остальные проверенные пакеты

| Пакет | Результат |
| --- | --- |
| FlatAsm | Шаблон `MainForm.sha` открывается в редакторе формы. Сборка через `FASM.EXE` проверена на Windows и под Wine. Файлы включения и ресурсы подготавливаются во временной папке. |
| CNET | Пример `HelloWorld.sha` собирается с MSBuild из .NET Framework. Тест проверяет подпись кнопки в редакторе формы и появление диалога `Hello World!` при нажатии в собранной программе. |
| Web | `qt_legacy_web` берёт 16 схем и `CodeGen.dll` из установленного пакета. Мост получает эталон, а `hiasm --generate` строит нативный результат RTCG. Тест сравнивает содержимое после нормализации кодировки, пробелов по краям строк, пустых строк, версии и имён автоматически пронумерованных переменных. Два исправления передачи аргументов проверяются явно. |
| PocketPC | Шаблон `MainForm.sha` и пример `Simple/Demo.sha` собраны в EXE для ARM Windows CE. Сборка `Demo.sha` также проверена под Wine. Мост передаёт флаг родителя для элемента, заданного в `Sub` владельца вложенной схемы. |
| PDA | Генерация работает. `PDA.his` указывает FPCARM, но `compiler/fpc_arm/ppcrossarm.exe` отсутствует. Активный Delphi отклоняет типы KOL в `Share.pas`. Альтернативный Delphi 2.88 также отсутствует. |
| wxMSW | Каталог и схемы доступны. В проверенном `Int/hiasm.db` отсутствует запись проекта для сборки. |
| QT из HiAsm 4 | Каталог и шаблон доступны. Для `EntryPoint` отсутствует настройка сборки. Готового `CodeGen.dll` нет, а попытка собрать его поставляемым Delphi останавливается на ошибках в `direct.inc`. |

### Внешний редактор форм Delphi

Команда **Вид → Внешний редактор форм Delphi** доступна для схем Delphi при наличии совместимого `formedit.exe` в `Elements/delphi/make`. Под Linux также можно использовать нативный `formedit`. Путь к помощнику можно задать в `HIASM4_FORMEDIT`. Клиент подключается к `127.0.0.1:4588` и обменивается пакетами формы, свойств, выделения и удаления со старой раскладкой полей. В Windows-пакете из проверенной установки отдельного помощника нет. Тест `qt_external_form` использует совместимый клиент и проверяет изменение свойства через сокет, отмену и отправку обновлённого значения в клиент.

### Результаты проверки

- Windows и настоящий HiAsm 4. `qt_legacy_build` собрал и запустил `Info.sha` и три примера FTCG из Delphi, шаблон FlatAsm с кнопкой и `CNET/Example/HelloWorld.sha`. Проверены 4001 замена `abcdef` на `fedcba` в `ReplaceChars`, оба числовых результата `SpeedTest` и восемь типов замеров в `TechSpeedReport`. Примеры Python и VBS проверяются по сгенерированным сценариям.
- Linux, Ubuntu 24.04 и Wine 9.0. По F9 из нативной Qt IDE собрано и открыто окно `Delphi/Example/Info.sha`. Через этот же мост сгенерированы сценарии `Python/Example/HelloWorld.sha` и `vbs/Example/arr.sha`. Контрольные суммы файлов установки совпали до и после запуска.

## Ограничения

- Компиляторы и среды исполнения берутся из установки и выбранного префикса. CNET проверен с MSBuild на Windows, а Python и VBS под Wine проверены на генерации сценариев.
- Меню как ресурс (`resAddMenu`) не поддерживается; Delphi CodeGen эту функцию не вызывает.
- Пути рабочего каталога и результата должны быть представимы в кодовой странице ANSI: KOL в DLL пакета открывает файлы через ANSI API. Если это не так, мост сообщает об ошибке.
- Каталог `code` копируется при каждой сборке.
- Установщик упаковывает всё содержимое `BUILD_DIR`. Мост в корне сборки попадает в установку, но проверено это не было.

## Пробелы IDE, найденные на этапе 1 — исправлены (2026-11-05)

- Legacy-цвета (`clBtnFace` и др.) и пустой шрифт по умолчанию теперь загружаются как в HiAsm 4 ([src/ElementProperty.cpp](../src/ElementProperty.cpp), флаг `legacy` у `DataValue::parse`). CodeGen выводит `_prop_Color := -16777201;` (`clBtnFace` = `$FF00000F`) и `hiCreateFont('MS Sans Serif',8,0,0,1)`; `cgbridge_test` это проверяет.
