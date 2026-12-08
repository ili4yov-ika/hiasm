"""Read-only Delphi inventory; name matches never imply behavioral parity."""
import argparse
import json
import re
import sqlite3
from collections import Counter
from pathlib import Path


PARTIAL = {
    "MainForm": ("MainForm", "GtkFixed window, Caption/Resizable/onCreate/doShow/doClose/doCaption; Delphi BorderStyle, Icon, Position, transparency, minimize/restore remain"),
    "Button": ("Button", "Caption, Data, click, geometry/visibility/enabled/hint points; Flat, DefaultBtn, colour and font remain"),
    "Label": ("Label", "Caption, alignment, click and common points; AutoSize, Transparent, ColorHover, Underline remain"),
    "Edit": ("Edit", "Text, Password, ReadOnly, onChange/onEnter, doText2; selection, masks, colour and font remain"),
    "Memo": ("Memo", "Strings, ReadOnly, add/load/save/clear/replace selection, Text/Count; scrolling options and font remain"),
    "CheckBox": ("CheckBox", "Checked/onCheck/doCheck/caption; tri-state and styling remain"),
    "RadioButton": ("RadioButton", "Checked/onCheck; one group per form instead of per-parent groups"),
    "ListBox": ("ListBox", "Strings, add/insert/delete/select, Index/Text/Count/Array, onClick; multi-select, ItemData and owner draw remain"),
    "ComboBox": ("ComboBox", "Strings, add/clear/select, Index/EditText, onClick; uses deprecated GtkComboBoxText"),
    "ProgressBar": ("ProgressBar", "Text and Value in percent; Delphi Max, orientation and styling remain"),
    "TrackBar": ("TrackBar", "Min/Max/Position, onPosition, CurPos; ticks and page size remain"),
    "GroupBox": ("GroupBox", "Captioned frame that is not a parent: controls sit next to it, not inside"),
    "Panel": ("Panel", "Captioned frame and the parent of the nested scheme of ChildPanel (hidden in the palette); bevels, border styles and docking remain"),
    "ChildPanel": ("ChildPanel", "Container: its Panel holds the elements of the nested scheme; a double click enters it and events cross the frame both ways; Delphi colours and dynamic points remain"),
    "ChildForm": ("ChildForm", "Additional window owned by the main window: its elements live in the window, Visible shows it at start, hiding on close; Delphi position and docking remain"),
    "Application": ("Application", "Qt event processing and nested loop, aboutToQuit, executable path, program arguments and display name"),
    "BaloonToolTips": ("BaloonToolTips", "Qt tooltip with title, icon and tracking coordinates; uses Qt widgets as targets"),
    "ClipboardHook": ("ClipboardHook", "Qt text and image clipboard notifications, write and paste into application widgets; Win32 viewer-chain controls remain"),
    "DragText": ("DragText", "Qt text drag with copy, move, link and notifications of action changes and completion"),
    "DropFile": ("DropFile", "Qt file drop with per-file and start/end events, drag of a list of file paths and allowed actions"),
    "HiAsmSDK": ("HiAsmSDK", "Embedded Qt scheme and source editor, file round-trip, layer navigation, positioning and common commands; legacy hiasm.dll command ABI remains"),
    "IconAnimation": ("IconAnimation", "Qt bitmap/alpha frame output, explicit index sequence and cycle timer"),
    "IconGraph": ("IconGraph", "16-pixel histogram, line graph, numeric and bar views with bitmap/alpha outputs; differences in pixel rendering remain"),
    "MinMaxSize": ("MinMaxSize", "Qt window size constraints and Windows maximize positioning; window managers control placement elsewhere"),
    "MMTimer": ("MMTimer", "Qt precise timer, start/stop, auto-stop, run-time interval and status; scheduling uses Qt timer precision"),
    "PopupMenu": ("PopupMenu", "Qt menu with dynamic items, separators, images, end and selection events; no Windows HMENU is exposed"),
    "StyleXP": ("StyleXP", "Classic Qt Windows style; XP theme drawing remains"),
    "TaskProgressBar": ("TaskProgressBar", "Windows taskbar progress through ITaskbarList3; state and current position are retained on other platforms"),
    "TrayIcon": ("TrayIcon", "Qt system tray, notifications, activation and window hooks; raw mouse-down and move events are unavailable"),
    "UseActiveX": ("UseActiveX", "Windows ActiveQt host with method/property access and scalar event arguments; needs a compatible installed COM control"),
    "Timer": ("Timer", "Qt timer with dynamic interval and auto-stop, reentrant Ignore/Defer behavior, stop-all and status"),
    "Message": ("Message", "Qt dialog with Delphi button/icon choices, dynamic option points, response codes and individual button events"),
    "WinTools": ("WinTools", "Qt widget and Win32 window actions, state and titles. Native messages and color-key transparency require Windows."),
    "WinEnum": ("WinEnum", "Top-level and child enumeration with stop, foreground handle and search by title. Non-Windows targets are local to the application."),
    "WinInfo": ("WinInfo", "Window and client geometry, title, icon and state. Native device context, process/thread IDs and input language are Windows-specific."),
    "FindWindow": ("FindWindow", "Unicode title/class search with skip flags, parent and child cursor. Non-Windows targets are local to the application."),
    "MoveWindow": ("MoveWindow", "Delegates interactive movement to the Qt platform or the Windows system menu."),
    "SizeWindow": ("SizeWindow", "Reads and changes one dimension at a time. Qt widgets use logical pixels."),
    "PosWindow": ("PosWindow", "Reads and changes the normal position of windows. Behavior depends on the window manager."),
    "ScreenShort": ("ScreenShort", "Qt widget or screen capture with optional region clipping. System permissions and pixel density affect screen captures."),
    "SendMessage": ("SendMessage", "Pointer-width message parameters on Windows with a timeout. Qt widget close is available on other platforms."),
    "SysMenu": ("SysMenu", "Native Windows system menu and Qt window hints on other platforms."),
    "SetParent": ("SetParent", "Reparents Qt widgets and native Windows windows. Emits success/error and retains the previous parent handle."),
    "WindowAnimation": ("WindowAnimation", "Qt mask animation with a completion event and a native Windows fallback for foreign windows. Timing and visual effects differ from Delphi."),
    "RGN_Rect": ("RGN_Rect", "Qt region from signed packed coordinates. Exposes a QRegion value."),
    "RGN_RoundRect": ("RGN_RoundRect", "Qt rounded region from packed coordinates. GDI boundary rasterization may differ."),
    "RGN_Elliptic": ("RGN_Elliptic", "Qt elliptical region from packed coordinates. GDI boundary rasterization may differ."),
    "RGN_Combine": ("RGN_Combine", "Union, intersection, exclusion, xor and copy with the Delphi result classification."),
    "RGN_Offset": ("RGN_Offset", "Relative and absolute translation of a Qt region with signed packed coordinates."),
    "RGN_Rotate": ("RGN_Rotate", "Qt transform around the selected corner or center; GDI rounding may differ."),
    "RGN_Transform": ("RGN_Transform", "Qt scaling, skew, reflection and six-value affine transform; GDI rounding may differ."),
    "RGN_GetData": ("RGN_GetData", "Region bounds, rectangle count and sizes in the RGNDATA encoding."),
    "RGN_File": ("RGN_File", "Reads and writes RGNDATA rectangles and emits completion events for successful operations."),
    "RGN_SetToWindow": ("RGN_SetToWindow", "Reads, applies and resets a Qt or native Windows window mask. Other window managers control mask support."),
    "RGN_PointXY": ("RGN_PointXY", "Qt region point containment with signed packed coordinates and result events."),
    "RGN_InRect": ("RGN_InRect", "Qt region rectangle intersection with packed or separate coordinates and result events."),
    "RGN_Convertor": ("RGN_Convertor", "Round-trip between a Qt region and a binary RGNDATA stream."),
    "RGN_OutlinePicture": ("RGN_OutlinePicture", "Qt image outline using the selected or first-pixel color and transparent pixels. Updates the region when the image or key changes."),
    "RGN_Text": ("RGN_Text", "Qt font metrics, glyph outlines and stencil mode. Font substitution and rasterization depend on the platform."),
    "RGN_Script": ("RGN_Script", "Combines rect, ellipse, round and poly commands from Delphi region scripts. Skips malformed commands."),
    "RGN_Path": ("RGN_Path", "Passes a Qt drawing context through onStartCreate and records vector geometry from Img elements for the region."),
    "RGN_Form": ("RGN_Form", "Combines control geometry and masks using the named Qt ControlManager and can apply the result."),
    "RGN_MultiCombine": ("RGN_MultiCombine", "Combines the dynamic Region1 through RegionN inputs in their declaration order."),
    "RGN_Array": ("RGN_Array", "Region array with ArrayRW access and length-prefixed RGNDATA persistence compatible with Delphi."),
    "RGN_Draw": ("RGN_Draw", "Qt bitmap and widget painting, patterns, outlines and inversion. External HWND and HDC targets use native GDI on Windows."),
    "RGN_Collision": ("RGN_Collision", "Region intersections, first/all matching indexes, and exclusion of a selected region-array entry."),
    "DoData": ("hcDoData", "Constant or linked input; Delphi event fallback and conversion details differ"),
    "Math": ("hcMath", "All 44 operations, dynamic operands, result/default/clear, angle units and errors; point names/conversions differ"),
    "If_else": ("hcIf_else", "Dynamic numeric comparison; Delphi string and heterogeneous type semantics remain"),
    "Hub": ("hcHub", "Three fixed outputs; Delphi dynamic point count remains (hcHub has dynamic points)"),
    "For": ("hcFor", "Dynamic range, descending steps, stop and nested invocation; end is exclusive unlike Delphi"),
    "StrCat": ("hcStrCat", "Dynamic UTF-8 operands, stored result and clear; Delphi conversion details remain"),
    "Memory": ("hcMemory", "Typed scalar/string state, default, clear and event snapshots; MT/resource variants remain"),
    "Counter": ("Counter", "Signed 32-bit boundaries, direction, reset and dynamic setters; legacy string conversion differs"),
    "ArrayEnum": ("hcArrayEnum", "Enumerates an array view with stop, Item and Index"),
    "ArrayRead": ("hcArrayRead", "Reads one item by index"),
    "Convertor": ("hcConvertor", "Eleven conversions of the Core combo (IntToStr...StrToReal); stream, Roman and ternary modes remain"),
    "Copy": ("hcCopy", "UTF-8 aware, 1-based positions and RightToLeft as in Delphi"),
    "Delete": ("hcDelete", "UTF-8 aware, 1-based positions and RightToLeft as in Delphi"),
    "Insert": ("hcInsert", "UTF-8 aware, 1-based positions and RightToLeft as in Delphi"),
    "Replace": ("hcReplace", "Replaces every occurrence of Source"),
    "FormatStr": ("hcFormatStr", "%N and %% as in Delphi, dynamic StrN points"),
    "Random": ("hcRandom", "Integer range with a shared generator; Delphi real/gaussian modes and seeds remain"),
    "StrList": ("hcStrList", "Add/text/load/save/clear, Text/Count/Array; sort and search remain"),
    "TimeCounter": ("hcTimeCounter", "Start/Stop with elapsed microseconds"),
    "StringTableMT": ("StringTableMT", "Qt table with Delphi column definitions, packed text and icon streams, Windows-1251 output with a Unicode fallback, custom checkbox images, and explicit commit, cancel and external cell actions"),
    "MST_HTML": ("MST_HTML", "Qt HTML export with cell and section colors, borders, alignment and Delphi font descriptors; exact Delphi markup is not reproduced"),
    "MenuEx": ("MenuEx", "Qt menubar and nested items with XP gradients, glyphs and embossed captions, indexed icons and editable item arrays. The original MenuEx demo builds with the C++ package"),
    "PopupMenuEx": ("PopupMenuEx", "Qt popup with XP gutter, selection frame, check marks, separators and embossed captions, alongside editable item and icon indexes"),
    "CtrlPalette": ("CtrlPalette", "Qt list palette with hover drawing, selection, collapse and BoxDrawManager styling. The original Palette demo builds and uses Windows registry settings when running on Windows"),
    "BoxDrawManager": ("BoxDrawManager", "Qt delegate with selected-state gradients, frame, gutter and configurable text drawing; Delphi pixel parity has not been established"),
    "HilightMemo": ("HilightMemo", "Qt editor with highlighting, search, bookmarks, completion, mouse events and editable lines. The original HilightMemo demo builds with native helper elements"),
    "TreeViewEx": ("TreeViewEx", "Qt tree with editable node icons and filesystem browsing, including mouse and keyboard events used by the original directory example"),
    "DS_UserData": ("DS_UserData", "Qt data source pulls typed tuples by row index with provider input; arbitrary legacy providers require a Qt port"),
    "PageControl": ("PageControl", "Qt tab container with named work, event, data and variable ports; PagePanel can change the tab caption or icon index"),
    "Flash": ("Flash", "Qt Chromium host for Ruffle; numeric seeking and CurrentFrame require a self-hosted build with the HiAsm frame API, and ActionScript ExternalInterface parity remains"),
}


GRAPHICS_PORTS = (
    ("Img_Point Img_Line Img_Arc Img_Rectangle Img_Gradient Img_Ellipse Img_Polygon Img_Edge "
     "Img_Text Img_TextInRect Img_MultiText Img_GetPoint Img_FloodFill Img_Bmp Img_Diagram Img_SetTransform "
     "Img_UseTransform Img_UseScale Img_UseFlip Img_UseOffset Img_UseRotate Img_UseSkew",
     "Qt raster drawing, packed coordinates and transforms. Win32 device-context drawing and exact GDI layout remain."),
    ("AlphaBitmap AlphaCopy AlphaResize AlphaRotate AlphaShadow Img_AlphaBmp Bitmap Resize Img_Copy Img_Shift Img_Rotate Img_Tween",
     "Qt image creation, compositing, transforms and editable bitmap streams. Exact resampling and blending can differ."),
    ("Img_Loader PictureStream BitmapStream Jpeg Icon Gif PNG",
     "Qt image decoding, encoding and bitmap output with the installed image codecs. Codec and metadata differences remain."),
    ("BitmapArray", "Qt bitmap array with named entries and native save/load. External KOL array files use a different format."),
    ("Img_ButEff VectorFields WaveProcessor PBlur Sharpened Negative GrayScale Gamma Glow",
     "Qt raster filters and visual effects. Numerical and pixel-level parity with the original algorithms has not been established."),
    ("RGB ToRGB ColorDialog ColorShade SelectColor",
     "Qt color conversion and selection with Delphi BGR values. System colors and dialog rendering follow Qt."),
    ("Font FontsList TempFont TempFontProc",
     "Qt font selection, enumeration and application-local temporary font installation. Win32 font notifications and full charset parity remain."),
    ("DocumentTemplate Print_Text Print_Shape Print_Table Print_Image Print_GradientRect PC_Text PC_TextParameters "
     "PC_Image PC_TableSetCell PC_TableRow PC_TableCellStyle PC_Position PC_Size",
     "Nested document layout, named controls and rendering into a Qt image. The legacy printer/device context and exact typography remain."),
    ("ActionSkin AS_Control AS_DrawRect",
     "Qt image-based skin, named regions, mouse events and drawing layers. Win32 skin handles and exact rendering remain."),
)
for names, note in GRAPHICS_PORTS:
    PARTIAL.update((name, (name, note)) for name in names.split())

PACKAGE_PORTS = (
    ("Clipboard", "Qt clipboard text, images and file lists. Text is Unicode."),
    ("MediaPlayer PlaySound", "Qt Multimedia playback with file sources and embedded WAV for PlaySound. Supported codecs depend on the Qt multimedia backend."),
    ("BASS_Init BASS_Device BASS_Volume BASS_Version BASS_CPU BASS_StreamCreateFile "
     "BASS_ChannelPlay BASS_ChannelPause BASS_ChannelStop BASS_ChannelPosition BASS_ChannelAttribute",
     "Uses a separately installed BASS 2.4 library matching the runtime architecture. Device and audio playback require verification on target hardware."),
    ("Host HTTP_Get HTTP_PostBuilder URLBuilder NetInterfaces",
     "Qt networking and request encoding. Interface rate is available from sysfs on Linux where the driver reports it."),
    ("Ping TimeOnHost NetworkLocator NetInterfaceInfo TCPStat ModemDial",
     "Native network diagnostics: Win32 ICMP, RAS, network discovery and remote time where applicable; POSIX ping and NTP, and Linux interface counters and IPv4 socket tables. Windows RAS profiles and hardware are platform dependent."),
    ("TCP_Server TCP_Client UDP",
     "Qt socket events, TCP integer/real/string/stream values, and UDP datagrams with sender details. Text uses UTF-8."),
    ("TCP_ServerEx",
     "Qt TCP listener with public work and event points. Original nested TCP_Connection handlers require adapting."),
    ("SMTP POP3 POP3_Parse",
     "SMTP and POP3 over TLS, with UTF-8 MIME headers, text, HTML and attachments. SMTP and POP3 use bounded synchronous commands."),
    ("DynDNS", "Dynamic DNS updates over HTTPS with a configurable endpoint and same-origin redirects"),
    ("HTTP_FileUpload", "Builds a multipart HTTP request including the file and form fields"),
    ("Proxy", "Forwards HTTP GET and HEAD through the configured destination port"),
    ("JB_Base JB_XMLConsole JB_RosterList JB_Messages JB_Subscribe",
     "XMPP with certificate verification, TLS, SASL PLAIN, resource binding, contacts, messages and subscriptions."),
    ("WinFTP FTP_Client FTPC_DirAction FTPC_FileSearch FTPC_ReadWrite FTPC_Rename FTPC_DeleteFile",
     "FTP commands via curl, named client selection and UNIX/DOS directory listing metadata. Available file dates depend on the listing."),
    ("SQLite_DB SQLite_Query SQLite_Exec SQLite_QueryScalar DS_SQLite",
     "Qt SQLite, typed query results and a DataGrid result port. The SQLite data source closes synchronously"),
    ("DSC_Query DSC_Exec DSC_QueryScalar",
     "Typed queries through named SQLite, ODBC, MySQL and Windows OLE DB connections"),
    ("DS_ODBC ODBC",
     "Qt ODBC with driver/DSN enumeration, per-column UTF-8 or binary streams, and prepared BLOB writes. DSN creation uses the Windows driver installer"),
    ("dbMySQL DS_MySQL",
     "Qt MySQL/MariaDB connection via QMYSQL or an explicit ODBC connection, including schema selection. Native client drivers are required"),
    ("dbMySQL_Query dbMySQL_Exec dbMySQL_Databases dbMySQL_Tables dbMySQL_ShowQuery",
     "Typed results, matrix and field access, prepared BLOB substitution, catalog operations and Qt StringTable display"),
    ("OLEdb OLEdb_Session OLEdb_Query DS_OLEDB",
     "Windows ADO with an installed architecture-matched OLE DB provider. Session points reference the active connection and become invalid when it closes"),
    ("MSSQL",
     "Opens SQL Server with an explicit ODBC/OLE DB connection string and opens legacy Access files with ACE or 32-bit Jet"),
    ("DataGrid", "Qt read-only table with native query results from MSSQL or SQLite_Query"),
    ("Copy Delete Insert Length StrPad Position",
     "Позиции и длины считаются в кодовых точках Unicode. Position поддерживает повторный поиск и сброс позиции"),
    ("StrList",
     "Массив строк, редактирование, поиск, файлы и потоки. Читает UTF-8, UTF-16 с BOM и Windows-1251. Записывает UTF-8 с CRLF"),
    ("Charset",
     "OEM, Windows и KOI8-R, раскладка клавиатуры, UTF-8/16, Base64 и кодирование URL. Для произвольных кодовых страниц используется системный конвертер"),
    ("StrCat StrCatDelim FormatStr", "Строковые данные, переменные результата, смена маски FormatStr и динамические аргументы"),
    ("StrPart MultiStrData MultiStrPart Str_Enum",
     "Прямой и обратный разбор, переменные частей, динамические точки и остановка перечисления"),
    ("SearchInFile BlockFind MultiBlockFind StrMask",
     "Поиск в текстовых файлах, блоки с заменой и цепочками разделителей, маски с символами *, ? и #"),
    ("StrCase Replace MultiReplace Trim",
     "Регистр Unicode, проверка Skip на каждом совпадении, каскадные и независимые замены, обрезка и нормализация"),
    ("RE_Search RE_Check RE_Replace",
     "Регулярные выражения Qt (PCRE2), захваты и подстановки. Некоторые шаблоны и подстановки TRegExpr требуют адаптации"),
    ("Dir DirTools FileTools FilePartElm",
     "Файловые операции Qt с Unicode, шаблонами имён, корзиной и разбором пути. Системные диалоги хода операций DirTools не воспроизводятся"),
    ("DirectoryChanges",
     "Наблюдение Qt с рекурсией и переименованием по идентификатору файла. При неоднозначном совпадении приходят удаление и создание"),
    ("FileSearch FileAttributes",
     "Поиск с остановкой, масками и метаданными, даты и значки. Версия PE, короткие имена и дополнительные атрибуты доступны в Windows"),
    ("ShortCut Browse FilesContextMenu",
     "В Windows используются ярлыки и меню Проводника, а также выбор компьютеров и принтеров. На Unix доступны символьные ссылки и действия Qt с файлами"),
    ("ODialog SDialog", "Выбор файлов через Qt с фильтрами, начальной папкой и обработкой отмены"),
    ("Ini GVarContainer", "Разделы, ключи и сохранение глобальных переменных через QSettings в формате INI Qt"),
    ("FileStream MemoryStream DataToFile StreamCopy TempFileStream",
     "Потоки Qt, типизированная запись и чтение, копирование и временные файлы с автоматической очисткой"),
    ("StreamConvertor StreamArray",
     "Строки, hex и байты, чтение встроенных ZIP-значений, адресация массива по имени или индексу. Текстовый файл массива хранит Base64"),
    ("SharedStream", "Отображение файлов Qt и именованная общая память без файла. Именованный Win32 mapping для обычного файла заменён отображением Qt"),
    ("ZLIB LZH LZMA", "Форматы потоков Delphi с little-endian длиной или заголовком LZMA-Alone. LZMA использует встроенный кодек 7-Zip"),
    ("StreamPack StreamUnPack", "Типы потока Delphi и динамические поля. Строки при записи кодируются в UTF-8"),
    ("FileSecurity ChangeFileSecurity FSOwner SIDConvertor SIDInfo",
     "Владелец и DACL Windows. На Unix поддерживаются POSIX-права, UID и идентификаторы S-1-22-1"),
    ("SStorage_DS STG_Enumerator STG_Pack STG_Merge STG_CreateFolder STG_Rename STG_MoveTo STG_CopyTo "
     "STG_Delete STG_GetSize STG_Exists STG_AddFileTo STG_ExtractFileFrom",
     "Новые контейнеры переносимы между ОС. Существующий OLE CFB открывается и сохраняется в исходном формате в Windows"),
    ("Math", "Все 44 операции, единицы измерения углов, целый и вещественный результаты, точки сброса и ошибок. Вещественные расчёты выполняются в double"),
    ("CounterEx", "Прямой и обратный счёт, динамические границы, шаг, направление, сброс и события перехода через границу"),
    ("Random", "Simple и Xorshift128, начальное состояние, целое, равномерное вещественное и нормальное распределения, перестановка без повторов. doRandomize использует системную энтропию"),
    ("MathParse", "Динамические аргументы, %0, массивы, матрицы, функции через точки данных и ExtNames. Ошибки вычисления и синтаксиса доступны через onError, PosErr и LenErr"),
    ("FastMathParse", "Кэширует переносимые инструкции формулы. Proc и onDebugStrings возвращают их текстовый листинг; байты машинного кода Delphi x86 имеют другой формат"),
    ("If_else Between", "Сравнение чисел и строк, выбор границ и передача входных данных в события. Сравнение строк использует Unicode Qt"),
    ("For Repeat", "Цикл с настраиваемым шагом, границами и ранней остановкой. Repeat поддерживает проверку до итерации и завершение по условию после итерации"),
    ("IntToBits BitsToInt", "Порядок обхода, данные для нулевых и единичных битов, остановка, 32-битный целый результат и вещественный результат для больших значений"),
    ("IntegerArray RealArray",
     "Изменяемые массивы с индексами и именами, бинарные записи Int32 и double в little-endian. Текст сохраняется в UTF-8. При чтении поддерживаются UTF-8, UTF-16 с BOM и Windows-1251"),
    ("CharArray", "Чтение и замена по индексу Unicode-символа, добавление текста целиком. В Delphi индекс относится к байту ANSI"),
    ("ArrayEnum ArrayRW", "Чтение массивов из элементов и виджетов Qt, запись и добавление через изменяемые массивы, сохранение MT-данных и прерывание обхода"),
    ("Matrix MatrixRW", "Целая, вещественная и строковая матрицы. Изменение размера сохраняет общую область, очистка сохраняет размеры"),
    ("ArrayFilterRepeats ArrayCountRepeats", "Строки, целые и вещественные числа. Порядок первых вхождений, доступ к результату и пары MT со счётчиками"),
    ("ArraySort ArrayFind", "Сортировка и поиск строк, целых и вещественных чисел. Регистр и подстроки обрабатывает Unicode Qt"),
    ("ArraySum", "Суммы чисел и соединение строк с изменяемым разделителем. Точка Sum хранит последнее вычисление"),
    ("ArrayMathStat", "Восемь функций Delphi, включая выборочную дисперсию, асимметрию, эксцесс и интерполированный процентиль"),
    ("Hub GetIndexData DoData EventFromData Memory ChanelToIndex IndexToChanel Case Switch Stack SampleDelta "
     "ChangeMon GlobalVar TimeCounter KeyMask Informer VisualStrings MultiSetParam EnvVars",
     "Маршрутизация, хранение и обработка данных Qt. KeyMask читает состояние модификаторов из Win32 или Qt; VisualStrings редактируется на схеме"),
    ("Project", "Сохраняет свойства схемы. Уровни ProtectLevel и ErrorLevel относятся к генератору Delphi"),
    ("PointXY Rect PointInRect PointInRectParam CrossLine",
     "Упакованные 16-битные координаты, прямоугольники Qt, проверка попадания и пересечения, включая общую границу"),
    ("Convertor ConvertorEx DateConvertor",
     "Преобразования чисел, текста, кодировок, цветов и дат. Форматирование использует Qt и поддерживает шаблоны даты Delphi"),
    ("MultiElement MultiElementEx FTCG_Tools",
     "Именованные точки вложенной схемы и нативный RTCG. MultiElementEx поддерживает постоянные экземпляры Dynamic и краткоживущие OnlyOnce"),
    ("PolymorphMulti PolyGate",
     "Экземпляры именованных классов, базовая схема и переопределение её точек. PolyGate передаёт события и данные внутри экземпляра"),
    ("VBScript", "Обработчики и именованные точки используют Windows Active Scripting; нужен установленный движок VBScript"),
    ("VBJScript", "VBScript через Windows Active Scripting и JavaScript через Qt Qml. Точки читаются по имени или индексу. JScript использует ECMAScript Qt; COM-расширения JScript не перенесены"),
    ("InlineCode", "Динамические точки и встроенный обработчик на C++ с доступом к данным и событиям. Код Delphi переписывается для C++"),
    ("Gentee", "Скрипты через внешний 32-битный процесс и движок Gentee 3.6.3. Именованные точки, обмен скалярными данными и обновление кода. На Linux используется Wine"),
    ("EnCrypt DeCrypt EnumKeyContainers KeyContainer GenKeyPairs ExportSessionKey ImportSessionKey CreateSignature VerifySignature",
     "Шифрование, ключевые контейнеры, экспорт и импорт сессионного ключа, подписи через Windows CryptoAPI. Требуется Windows"),
    ("Cryptography Hashsum CRC16_32 RSRepair",
     "Побайтовый XOR, хеширование данных и файлов, CRC и байтовая коррекция Рида — Соломона. Двоичный формат старого RSRepair не сверялся"),
    ("Version", "Метаданные приложения Qt и ресурс VERSIONINFO при сборке под Windows"),
    ("Debug", "Окно Qt для событий, запросов и прочитанных значений. Счётчики, подсветка, ограниченный журнал и синхронная задержка"),
    ("Translator", "Выбор словаря по настройкам приложения и перевод строковых свойств с MakeTrans. Внешние .lng читаются в UTF-8 и Windows-1251"),
    ("LineBreak LineBreakEx HubEx GetDataEx", "Перенаправление событий и запросов данных внутри схемы"),
    ("Check", "Пропускает событие по состоянию флажка. Двойной щелчок на схеме меняет состояние"),
    ("PointHint", "Сноска с переходом к связанному элементу и сквозной передачей события или значения"),
    ("InfoTip PictureTip LinkTip Shape", "Общие элементы оформления Core. Поддерживают текст, рамки, изображения, цвета и открытие ссылок HTTP(S)"),
    ("ViewSHA ImageMulti", "Миниатюры вложенных схем, встроенное изображение и навигация. ImageMulti также открывает локальный файл SHA"),
    ("SDKBtn ScriptEvents", "Действия редактора и обработчики Click, Load, SaveBefore и Save через общий интерпретатор команд Core. Для скриптов с другими API требуется адаптация"),
    ("AccessFTP", "Диалог Qt с каталогом FTP/FTPS через curl, скачиванием, переходом на сайт и шаблоном столбцов. Серверы без MLSD возвращают имена через NLST"),
    ("COM COMEX EnumCOM", "Qt Serial Port. COMEX обрабатывает запись и изменения линий DSR, CTS, DCD и RI; физические линии требуют проверки с оборудованием"),
    ("KeyHook", "Перехват в приложении Qt; глобальный режим доступен в Windows"),
    ("CallDLL", "Индексные точки и экспорт doWork, GetVar, DllInit. Библиотека должна совпадать по архитектуре с приложением"),
    ("UseHiDLL DynamicHiDLL UseLoadDLL", "Именованные точки и нативный C ABI; бинарный интерфейс Delphi _hi_DllInit не поддерживается"),
    ("LPT PortIO", "Windows с InpOut, Linux x86 с доступом к ioperm либо файловое устройство. Физические порты требуют проверки с оборудованием"),
    ("GamePort", "Опрос WinMM и Linux joystick; отдельный бэкенд для macOS не реализован"),
)
for names, note in PACKAGE_PORTS:
    PARTIAL.update((name, (name, note)) for name in names.split())
PARTIAL["MemFIFO"] = ("MemFifo", "Очередь FIFO с типизированными значениями, выходом вытесненного значения и динамическими точками ValueN")

SYSTEM_PORTS = (
    ("WinExec", "Запуск процессов через Qt с ожиданием, перенаправлением ввода и вывода и кодом завершения. Действия оболочки Windows используют ShellExecuteEx, в других ОС открытие выполняет приложение по умолчанию"),
    ("ExitWindows", "Управление питанием и сеансом Windows с правами запущенного приложения"),
    ("Events WaitObject", "Системные события и ожидание по дескриптору в Windows. В других ОС события Qt доступны внутри процесса"),
    ("Sleep DeferredEvent Synchronize", "Задержка и доставка типизированных событий в потоке формы"),
    ("MemoryStatus CPUUsage ComputerInfo CPU", "Системные счётчики и сведения об оборудовании. Набор доступных данных зависит от платформы"),
    ("CDROM", "Лоток и воспроизведение через Windows MCI, блокировка извлечения через Win32. Требуется проверка с физическим приводом"),
    ("HardDisk FSMonitor", "Сведения о томах и отслеживание их подключения через Qt. Метки и извлечение носителей используют Win32"),
    ("LedKey KeyboardLayout", "Индикаторы клавиатуры и управление раскладкой через Win32"),
    ("MouseEvent Keyboard KeyEvent GHotKey", "Системный ввод и сочетания клавиш в Windows. В других ОС их область действия ограничена окнами Qt и возможностями композитора"),
    ("Printer", "Печать текста и форматированных документов через Qt Print Support. Во время onPrint точка Context предоставляет растровую страницу Qt для элементов рисования"),
    ("TWAIN", "Получение изображения через WIA в Windows или scanimage из SANE в Unix. Драйверы только с TWAIN требуют исходного пакета"),
    ("WebCam", "Предпросмотр, снимки и запись через Qt Multimedia. Форматы и доступ к камере зависят от системы"),
    ("DeviceInfo", "Сведения об устройствах и их включение или отключение через Windows PnP. На других ОС Qt перечисляет сетевые интерфейсы и тома. Значки соответствуют классам устройств"),
    ("Desktop SCR Screen", "Обои, заставка и режимы экрана через Win32. Qt предоставляет геометрию и DPI на остальных платформах"),
    ("Registry", "Чтение и запись реестра Windows, проверка наличия, перечисление и удаление"),
    ("EnumProcess", "Перечисление и завершение процессов, сведения об учётной записи, приоритете, памяти, командной строке и загрузке CPU. Доступ к маске процессоров и форсированию приоритета зависит от ОС"),
    ("ServiceTools", "Управление службами и чтение состояния через Windows SCM. Установка и удаление вызывают указанный исполняемый файл службы"),
    ("Zipper", "Упаковка и распаковка ZIP и 7z через 7-Zip. Поддерживаются AES, создание и чтение томов, проверка целостности и архивный атрибут Windows. Изменения многотомного архива сохраняются через перепаковку в новый архив"),
    ("DefragMemory", "Освобождает память текущего процесса, сообщает о ходе операции и позволяет отменить её до вызова системной функции"),
    ("DSKSwitch", "Пять переключаемых наборов окон текущего приложения Qt. Сочетания клавиш обрабатывает GHotKey"),
    ("ProcInfo AdapterInfo DiskInfo ProcessInfo MotherBoardInfo MemoryInfo",
     "Запросы CIM в Windows и сведения о локальной системе из доступных интерфейсов Linux и macOS. Удалённые запросы используют поставщик CIM Windows"),
    ("MailSlot_Server MailSlot_Client", "Почтовые слоты Win32 и локальный обмен через Qt в Unix"),
    ("DDEServer DDEClient", "Обмен текстом, обновления и выполнение команд через DDEML в сеансе Windows"),
    ("Thread MutexThread", "Одиночные и повторяющиеся обработчики в потоке формы Qt. MutexThread поддерживает именованную блокировку и сообщает о входе в ожидание"),
    ("SafeMode Mutex", "Локальная синхронизация и именованные блокировки через дескриптор Win32 или файл блокировки на Unix"),
    ("Time MonthCalendar DateDiff", "Форматирование местного времени, совместимое числовое представление дат, календарь и разбивка интервала на компоненты"),
    ("BenchmarkCPU BenchmarkRAM BenchmarkHDD", "Асинхронные измерения процессора, памяти и диска с временным файлом. Результаты зависят от ОС и её кэша"),
)
for names, note in SYSTEM_PORTS:
    PARTIAL.update((name, (name, note)) for name in names.split())

MEDIA_PORTS = (
    ("MediaPlayer DirectShowPlayer", "Воспроизведение и вывод видео через Qt Multimedia, пауза, позиционирование и уведомление о завершении. Позиция и длительность DirectShowPlayer возвращаются в секундах, у MediaPlayer в миллисекундах"),
    ("PlaySound WaveArray", "Qt Multimedia воспроизводит встроенные звуки и WAV. Поддерживаются блокирующий, асинхронный и циклический режимы, а у WaveArray выбор по имени или индексу"),
    ("Beep", "Графическая схема воспроизводит синтезированный тон указанной частоты и длительности через Qt Multimedia"),
    ("PlayMIDI", "Синтез стандартных MIDI-файлов формата 0 и 1 с базовыми тембрами, изменением темпа, паузой и остановкой"),
    ("Volume VolControl", "Управление громкостью и отключением звука в текущем приложении. Выход Qt использует среднее значение громкости двух каналов"),
    ("Record", "Захват с устройства Qt Audio или запись подключённого потока PCM/WAV, пауза, продолжение и сохранение WAV"),
    ("MP3_Info", "Чтение ID3v1.1 и основных текстовых тегов ID3v2.2–2.4"),
    ("VolumeDetector", "Детектор порога с накоплением сигнала между блоками и задержкой после затихания"),
    ("VolumeSummator VolumeSmoothing VolumeEdge", "Усреднение по блоку или скользящему окну, экспоненциальное сглаживание и огибающая пиков для WAV и PCM"),
    ("VolumeComparator", "Сравнение длительности, профиля громкости и переходов через ноль с образцами из схемы или папки"),
    ("SoundBuffer", "Буфер с ограничением размера, чтением через поток Qt и вычислением процента заполнения"),
)
for names, note in MEDIA_PORTS:
    PARTIAL.update((name, (name, note)) for name in names.split())


def decode_bytes(raw):
    try:
        return raw.decode("utf-8-sig")
    except UnicodeDecodeError:
        return raw.decode("cp1251")


def parse(path):
    sections = {}
    section = ""
    for line in decode_bytes(path.read_bytes()).splitlines():
        line = line.strip()
        if not line or line.startswith((";", "//", "##")):
            continue
        if line.startswith("[") and line.endswith("]"):
            section = line[1:-1].casefold()
        elif "=" in line:
            key, value = line.split("=", 1)
            sections.setdefault(section, {})[key] = value
    return sections


def members(sections, name):
    return {key.lstrip("+@*"): {"declaration": key, "definition": value}
            for key, value in sections.get(name, {}).items()}


def audit(root, native):
    configs = {p.stem.casefold(): (p.stem, parse(p)) for p in sorted((root / "conf").glob("*.ini"), key=lambda p: p.name.casefold())}
    if not configs:
        raise ValueError("Legacy conf directory is empty or missing")
    group_by_name = {}
    database = root / "Elements.db"
    if database.exists():
        with sqlite3.connect(database.resolve().as_uri() + "?mode=ro", uri=True) as db:
            db.text_factory = decode_bytes
            for name, group in db.execute("SELECT e.name,g.name FROM elements e LEFT JOIN groups g ON g.id=e.tab"):
                group_by_name[name.casefold()] = group or "Unassigned"
    # The Delphi palette lists editor helpers from the shared installation catalog.
    shared = root.parent / "_base" / "conf"
    for path in sorted(shared.glob("*.ini"), key=lambda item: item.name.casefold()):
        key = path.stem.casefold()
        if group_by_name.get(key) == "Helpers" and key not in configs:
            configs[key] = (path.stem, parse(path))
    resolved = {}

    def resolve(key, stack=()):
        if key in resolved:
            return resolved[key]
        if key in stack:
            raise ValueError("Inheritance cycle: " + " -> ".join((*stack, key)))
        if key not in configs:
            raise ValueError("Missing inherited configuration: " + key)
        _, config = configs[key]
        props, methods = {}, {}
        inherit = config.get("type", {}).get("Inherit", "")
        for parent in filter(None, (s.strip().casefold() for s in re.split(r"[,;]", inherit))):
            inherited = resolve(parent, (*stack, key))
            props.update(inherited[0])
            methods.update(inherited[1])
        for prop, declaration in members(config, "property").items():
            if prop in props:
                # ElementConfig preserves inherited type/info/flags and only
                # replaces the default value of a redeclared property.
                inherited = dict(props[prop])
                inherited["default_override"] = declaration["definition"]
                inherited["override_source"] = configs[key][0]
                props[prop] = inherited
            else:
                props[prop] = {**declaration, "source": configs[key][0]}
        for method, declaration in members(config, "methods").items():
            methods[method] = {**declaration, "source": configs[key][0]}
        resolved[key] = props, methods
        return props, methods

    rows = []
    for key, (name, config) in configs.items():
        props, methods = resolve(key)
        missing = ("Mail.ru Agent closed in August 2024" if name.startswith("MRA_")
                   else "No reviewed native C++ implementation")
        native_name, note = PARTIAL.get(name, ("", missing))
        if native_name and not ((native / "conf" / (native_name + ".ini")).exists() or
                                (native.parent / "_base" / "conf" / (native_name + ".ini")).exists()):
            # The application looks for a configuration in the package first, then in Core (packs/_base).
            raise ValueError("Missing mapped native configuration: " + native_name)
        rows.append({"name": name, "group": group_by_name.get(key, config.get("type", {}).get("Tab", "") or "Unassigned"),
                     "class": config.get("type", {}).get("Class", ""), "inherit": config.get("type", {}).get("Inherit", ""),
                     "properties": props, "methods": methods,
                     "native": native_name, "status": "partial" if native_name else "not_ported", "note": note})
    return rows


def write_report(rows, output):
    output.mkdir(parents=True, exist_ok=True)
    summary = Counter(row["status"] for row in rows)
    (output / "DELPHI_MIGRATION.json").write_text(json.dumps({"format": 1, "summary": dict(summary), "elements": rows}, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    text = ["# Поэлементный перенос Delphi → C++17", "", "Источник: установленный Delphi-пакет HiAsm 4, только чтение. Перегенерация: `python tools/audit_delphi_migration.py --legacy-pack ПУТЬ --output MARKDOWN`.", "",
            f"Конфигураций: {len(rows)}; частичных функциональных аналогов: {summary['partial']}; без проверенного C++-аналога: {summary['not_ported']}; полностью совместимых: 0.", "",
            "Сопоставление частичных аналогов выполнено явно; одинаковое имя метода не считается доказательством совместимости. Все строки открыты до проверки свойств, событий, данных, сохранения и рабочих примеров на целевых ОС. JSON содержит эффективные объявления с наследованием; исходные определения доступны в INI.", ""]
    for group in sorted({r["group"] for r in rows}, key=str.casefold):
        text += ["## " + group, ""]
        for row in rows:
            if row["group"] != group:
                continue
            if row["name"].startswith("MRA_"):
                mapped = "; сервис «Агент Mail.ru» закрыт в августе 2024 года"
            else:
                mapped = f"; частичный аналог `{row['native']}`: {row['note']}" if row["native"] else "; C++-аналога пока нет"
            text.append(f"- [ ] `{row['name']}` — {len(row['properties'])} свойств, {len(row['methods'])} объявленных методов/точек{mapped}.")
        text.append("")
    (output / "DELPHI_MIGRATION.md").write_text("\n".join(text), encoding="utf-8")
    print(json.dumps({"configurations": len(rows), **summary}, ensure_ascii=False))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--legacy-pack", required=True, type=Path)
    parser.add_argument("--native-pack", type=Path, default=Path(__file__).resolve().parent.parent / "packs/cpp")
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    for package in (args.legacy_pack, args.native_pack):
        if not any((package / "conf").glob("*.ini")):
            parser.error(f"No element configurations found in {package / 'conf'}")
    write_report(audit(args.legacy_pack, args.native_pack), args.output)


if __name__ == "__main__":
    main()
