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
    ("SQLite_DB SQLite_Query SQLite_Exec SQLite_QueryScalar DS_SQLite DS_ODBC DS_MySQL "
     "DSC_Query DSC_Exec DSC_QueryScalar",
     "Qt SQL with real database connections and typed results. ODBC and MySQL require their own drivers; live tests use SQLite."),
    ("Position RE_Search RE_Check RE_Replace", "Unicode search and Qt regular expressions. The legacy regular expression engine has dialect differences."),
    ("MultiBlockFind", "Delimiter chains, inclusion and exclusion of delimiters, and one result tuple per configured chain."),
    ("FileStream MemoryStream DataToFile StreamCopy", "Qt byte streams with Delphi value formats for typed I/O."),
    ("DirectoryChanges", "Qt file watching; rename notifications are emitted as removal and creation."),
    ("Random", "Native Simple and Xorshift128 generators, seeded ranges and permutations. Floating-point details can differ from Delphi x87."),
    ("MathParse FastMathParse", "Native arithmetic and common functions, dynamic arguments and angle units. Legacy parser diagnostics and extension callbacks are partial."),
    ("Matrix MatrixRW", "Typed Qt matrix with resizing, reads and writes."),
    ("Rect EnvVars", "Native rectangle values and process environment operations."),
    ("Version", "Sets runtime application version and metadata for a Qt form."),
    ("COM COMEX EnumCOM", "Qt Serial Port. COMEX обрабатывает запись и изменения линий DSR, CTS, DCD и RI; физические линии требуют проверки с оборудованием"),
    ("KeyHook", "Перехват в приложении Qt; глобальный режим доступен в Windows"),
    ("CallDLL", "Индексные точки и экспорт doWork, GetVar, DllInit. Библиотека должна совпадать по архитектуре с приложением"),
    ("UseHiDLL DynamicHiDLL UseLoadDLL", "Именованные точки и нативный C ABI; бинарный интерфейс Delphi _hi_DllInit не поддерживается"),
    ("LPT PortIO", "Windows с InpOut, Linux x86 с доступом к ioperm либо файловое устройство. Физические порты требуют проверки с оборудованием"),
    ("GamePort", "Опрос WinMM и Linux joystick; отдельный бэкенд для macOS не реализован"),
)
for names, note in PACKAGE_PORTS:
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

    group_by_name = {}
    database = root / "Elements.db"
    if database.exists():
        with sqlite3.connect(database.resolve().as_uri() + "?mode=ro", uri=True) as db:
            db.text_factory = decode_bytes
            for name, group in db.execute("SELECT e.name,g.name FROM elements e LEFT JOIN groups g ON g.id=e.tab"):
                group_by_name[name.casefold()] = group or "Unassigned"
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
    write_report(audit(args.legacy_pack, args.native_pack), args.output)


if __name__ == "__main__":
    main()
