"""Verify FASM2 Win64 generation and the HIS/HIZ installation paths."""

import os
import base64
from pathlib import Path
import sqlite3
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import xml.etree.ElementTree as ET
import zipfile
from qt_media_ports_test import read_samples, write_samples
from qt_package_ports_test import Scheme


def write_catalog(path, rows):
    root = ET.Element("TS", version="2.1", language="de", sourcelanguage="en")
    context = ET.SubElement(root, "context")
    ET.SubElement(context, "name").text = "HiAsmProject"
    for source, translation in rows.items():
        message = ET.SubElement(context, "message")
        ET.SubElement(message, "source").text = source
        ET.SubElement(message, "translation").text = translation
    ET.ElementTree(root).write(path, encoding="utf-8", xml_declaration=True)


def main():
    app, source = (Path(arg).resolve() for arg in sys.argv[1:3])
    pack = source / "packs/fasm2"
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen", HIASM4_ROOTS="", HIASM_FASM_LEGACY="0")
    env.pop("HIASM_PACKS_DIR", None)
    env["HIASM_FASM1"] = "unused-fasm1.exe"

    def run(*args, expected=0, message=b"", timeout=30):
        result = subprocess.run([app, *args], env=env, capture_output=True, timeout=timeout)
        assert result.returncode == expected and message in result.stderr, (args, result.stderr, result.stdout)
        return result.stdout.strip()

    with TemporaryDirectory(prefix="hiasm-fasm-package-") as directory:
        work = Path(directory)
        parts = ("include", "fasmg.exe")
        sdk = pack / "compiler/windows-x64"
        database = app.parent / "packs/fasm2/elements.db"
        with sqlite3.connect(database.as_uri() + "?mode=ro", uri=True) as db:
            assert db.execute("SELECT count(*) FROM elements WHERE name='MainForm'").fetchone() == (1,)
            assert db.execute("SELECT count(*) FROM elements WHERE name='MainForm64'").fetchone() == (0,)
            for group, count in (("CrossPlatform", 11), ("Localization", 4), ("Ports", 1)):
                assert db.execute(
                    "SELECT count(*) FROM elements JOIN groups ON tab=groups.id WHERE groups.name=?", (group,)
                ).fetchone() == (count,)
            with sqlite3.connect((app.parent / "packs/cpp/elements.db").as_uri() + "?mode=ro", uri=True) as cpp:
                elements = "SELECT e.name FROM elements e JOIN groups g ON e.tab=g.id WHERE g.name=?"
                for group in ("Controls", "Graphics", "Files", "Internet", "Tools", "Strings", "Arrays", "Media"):
                    assert set(cpp.execute(elements, (group,))) <= set(db.execute(elements, (group,))), group
            widgets = {name for name, in db.execute(elements, ("Widgets",))}
            assert {"ListBox", "CalendarWidget", "Image", "PaintBox", "TreeView", "RichEdit", "ChildForm"} <= widgets
        env["HIASM_USER_PACKS_DIR"] = str(work / "his")
        installed = Path(os.fsdecode(run("--install-package", pack / "fasm2.his")))
        assert installed == work / "his/fasm2"
        assert (installed / "code/codegen.ini").is_file()
        run("--install-package", pack / "fasm2.his", expected=1, message=b"already exists")

        archive = work / "FASM2.hiz"
        with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED) as bundle:
            for path in (pack / "fasm2.his", pack / "code/codegen.ini", *pack.joinpath("conf").glob("*.ini"),
                         *pack.joinpath("new").glob("*.sha"),
                         *(path for path in sdk.rglob("*") if path.is_file() and path.relative_to(sdk).parts[0] in parts
                           and path.name != "hiasm_theme.inc")):
                bundle.write(path, "FASM2/" + path.relative_to(pack).as_posix())
            bundle.write(database, "FASM2/elements.db")
        env["HIASM_USER_PACKS_DIR"] = str(work / "hiz")
        installed_zip = Path(os.fsdecode(run("--install-package", archive)))
        assert installed_zip == work / "hiz/fasm2"
        assert (installed_zip / "fasm2.his").read_bytes() == (pack / "fasm2.his").read_bytes()

        broken = work / "Unsafe.hiz"
        with zipfile.ZipFile(broken, "w") as bundle:
            bundle.writestr("../escaped.txt", "unexpected")
        run("--install-package", broken, expected=1, message=b"HIZ")
        assert not (work / "hiz/escaped.txt").exists()
        script = work / "Bad.his"
        script.write_text('function run() { sys.execute("test"); }', encoding="utf-8")
        run("--install-package", script, expected=1, message=b"Unsupported HIS operation")

        native = work / "Window.sha"
        icon = base64.b64encode((pack / "fasm2.ico").read_bytes()).decode("ascii")
        native.write_text(
            'Make(FASM2)\nAdd(MainForm,1,20,20)\n{\n BorderStyle=5\n'
            f' Icon={icon}\n link(onCreate,5:doEvent1,[])\n}}\n'
            'Add(Button,2,110,40)\n{\n Caption="Закрыть 🚀"\n link(onClick,1:doClose,[])\n}\n'
            'Add(Label,3,200,40)\n{\n}\n'
            'Add(DoData,4,270,40)\n{\n Data=String(Привет)\n link(onEventData,3:doText,[])\n}\n'
            'Add(Hub,5,320,40)\n{\n link(onEvent1,4:doData,[])\n link(onEvent2,6:doTimer,[])\n}\n'
            'Add(Timer,6,390,40)\n{\n Interval=10\n Enable=1\n AutoStop=2\n link(onStop,1:doClose,[])\n}\n'
            'Add(RadioButton,7,450,40)\n{\n Selected=0\n}\n',
            encoding="utf-8",
        )
        native_asm = work / "Window.asm"
        run("--generate", native, native_asm)
        native_text = native_asm.read_text(encoding="ascii")
        assert "format PE64 GUI" in native_text and "invoke SetWindowTextW" in native_text
        assert "WS_EX_TOOLWINDOW" in native_text and "BS_AUTORADIOBUTTON" in native_text
        assert "invoke SetTimer" in native_text and "invoke KillTimer" in native_text
        assert "1047,1072,1082,1088,1099,1090,1100,32,55357,56960" in native_text
        assert len(list(work.glob("hiasm_*.res"))) == 1
        source_text = native.read_text(encoding="utf-8")
        for filename, old, new in (("MainForm64.sha", "Add(MainForm,", "Add(MainForm64,"),
                                   ("FlatAsm.sha", "Make(FASM2)", "Make(FASM)")):
            previous = work / filename
            previous.write_text(source_text.replace(old, new, 1), encoding="utf-8")
            run("--generate", previous, native_asm)
            assert native_asm.read_text(encoding="ascii") == native_text
        check_appearance(run, work, sdk)
        check_layout_and_text(run, work, sdk)
        check_components(run, work, env)
        examples = pack / "example"
        for sample in sorted(examples.rglob("*.sha")):
            output = work / (sample.stem + ".asm")
            run("--generate", sample, output)
            if os.name == "nt":
                run("--build", sample, work / (sample.stem + ".exe"))
        if os.name == "nt":
            for install in (installed, installed_zip):
                env["HIASM_USER_PACKS_DIR"] = str(install.parent)
                for scheme in (native, install / "new/MainForm.sha"):
                    executable = work / (scheme.stem + ".exe")
                    run("--build", scheme, executable)
                    image = executable.read_bytes()
                    pe = struct.unpack_from("<I", image, 0x3c)[0]
                    assert image[pe:pe+4] == b"PE\0\0"
                    assert struct.unpack_from("<H", image, pe+4)[0] == 0x8664
                    assert struct.unpack_from("<H", image, pe+24)[0] == 0x20B
                    if scheme == native:
                        subprocess.run([executable], check=True, timeout=10)
            check_sections(run, work, examples, Path(sys.argv[3]))


def check_components(run, work, env):
    folder = work / "shared-components"
    folder.mkdir()
    scheme = Scheme()
    scheme.nodes[0] = "Make(FASM2)"
    add, link = scheme.add, scheme.link
    log = folder / "result.txt"
    picture = folder / "drawing.bmp"
    settings = folder / "options.ini"
    audio = folder / "signal.wav"
    averaged = folder / "averaged.wav"
    settings.write_text("[Options]\nName=FASM2\n", encoding="utf-8")
    write_samples(audio, (40, 60, -10, -30), 8000)
    title = r'FASM2 "child" C:\notes & <calendar> 🚀'
    write_catalog(folder / "child.de.ts", {title: "Kalenderfenster"})
    add("MainForm64", 1, "Width=360", "Height=220", 'Caption="FASM2 components"')
    add("MMTimer", 2, "Interval=30", "AutoStop=1", link("onTimer", 3, "doEvent1"))
    scheme.hub(3, (6, "doData"), (8, "doSum"), (10, "doBuild"), (13, "doBuild"), (15, "doRead"),
               (18, "doDraw"), (19, "doSave"), (20, "doOpen"), (21, "doSumm"),
               (25, "doData"), (26, "doData"), (32, "doImport"), (27, "doWork1"), (34, "doWork1"), (31, "Check"),
               (27, "doWork2"), (4, "doSave"), (1, "doClose"))
    add("Memo", 4, "Text=#4:base|", f'FileName="{log.as_posix()}"')
    add("CalendarWidget", 5)
    add("DoData", 6, "Data=String(Hi)", link("onEventData", 7, "doConvert"))
    add("Stream2Hex", 7, "Mode=2", link("onResult", 4, "doAdd"))
    add("ArraySum", 8, "ArrayType=1", link("Array", 9, "Array"), link("onSum", 4, "doAdd"))
    add("IntegerArray", 9, "IntArray=['x'=2,'y'=3]")
    add("URLBuilder", 10, "Args=#5:query|", link("query", 11, "Value"), link("onBuild", 4, "doAdd"))
    add("Memory", 11, "Default=String(hello world)")
    add("StringBuilder", 13, 'Mask="Value: %key%"', "Args=#3:key|", link("key", 11, "Value"),
        link("onBuild", 4, "doAdd"))
    add("INI", 15, f'FileName="{settings.as_posix()}"', 'Section="Options"', 'Key="Name"', "Type=1",
        link("onResult", 4, "doAdd"))
    add("Bitmap", 17, "HWidth=16", "HHeight=12", "FillColor=#FFFFFF")
    add("Img_Rectangle", 18, "Point1=65537", "Point2=524300", "Style=1", link("Bitmap", 17, "Bitmap"))
    add("PictureStream", 19, f'FileName="{picture.as_posix()}"', link("Bitmap", 17, "Bitmap"))
    add("FileStream", 20, f'FileName="{audio.as_posix()}"')
    add("VolumeSummator", 21, "Level=2", link("Stream", 20, "Stream"), link("onResult", 22, "doCopyFromStream"))
    add("FileStream", 22, f'FileName="{averaged.as_posix()}"', "AutoCopy=0", "Mode=1", "Point(doCopyFromStream)")
    add("Memo", 23, link("onChange", 24, "doData"))
    add("DoData", 24, "Data=String(unexpected change)", link("onEventData", 4, "doAdd"))
    add("DoData", 25, "Data=String(silent update)", link("onEventData", 23, "doText2"))
    add("DoData", 26, link("Data", 23, "Text"), link("onEventData", 4, "doAdd"))
    add("ChildForm", 27, "Theme=2")
    scheme.nodes.append("BEGIN_SDK")
    add("EditMulti", 28, "WorkCount=2", link("doWork1", 29, "doRestore"), link("doWork2", 29, "doClose"))
    add("MainForm", 29, f'Caption="{title}"', "Visible=1", "Width=360", "Height=220")
    add("CalendarWidget", 30, "Left=15", "Top=20")
    scheme.nodes.append("END_SDK")
    checks = [
        'for (auto *child : QApplication::topLevelWidgets()) {',
        '  if (child->objectName() != "MainForm29" || !child->isVisible() || child->windowTitle() != "Kalenderfenster") continue;',
        '  auto *calendar = child->findChild<QCalendarWidget *>("CalendarWidget30");',
        '  if (calendar && calendar->pos() == QPoint(15, 20))',
        '    emitEvent("Ready", QStringLiteral("calendar on child form"));',
        '}',
        'auto *panel = script->parent()->findChild<QWidget *>("Panel34");',
        'if (panel && panel->findChild<QCalendarWidget *>("CalendarWidget37", Qt::FindDirectChildrenOnly))',
        '  emitEvent("Ready", QStringLiteral("calendar on panel"));',
        'return {};',
    ]
    add("InlineCode", 31, "WorkPoints=#5:Check|", "EventPoints=#5:Ready|",
        "Code=#" + "".join(f"{len(line)}:{line}|" for line in checks), link("Ready", 4, "doAdd"))
    add("TsImport", 32, 'FileName="./child.de.ts"', "FileName$Relative=1", link("onImport", 4, "doAdd"))
    add("TranslationCatalog", 33, 'NameDir="./child.de.ts"', "NameDir$Relative=1")
    add("Panel", 34, "Width=285", "Height=185", link("onEvent1", 4, "doAdd"))
    scheme.nodes.append("BEGIN_SDK")
    add("EditMulti", 35, "WorkCount=1", "EventCount=1", link("doWork1", 36, "doData"))
    add("DoData", 36, "Data=String(Panel event)", link("onEventData", 35, "onEvent1"))
    add("CalendarWidget", 37, "Left=13", "Top=11")
    scheme.nodes.append("END_SDK")
    source = folder / "Components.sha"
    source.write_text(scheme.text(), encoding="utf-8")
    asm = source.with_suffix(".asm")
    run("--generate", source, asm)
    assembly = asm.read_text(encoding="ascii")
    assert "format PE64 GUI" in assembly and "invoke HiasmRunComponents" in assembly
    companion, = folder.glob("hiasm_components_*.cpp")
    assert companion.with_suffix(".dll").name in assembly
    assert "MainForm1" in companion.read_text(encoding="utf-8")
    if os.name == "nt":
        exe = source.with_suffix(".exe")
        run("--build", source, exe, timeout=120)
        assert companion.with_suffix(".dll").is_file()
        assert subprocess.run([exe], cwd=folder, env=env, timeout=15).returncode == 0
        lines = log.read_text(encoding="utf-8-sig").splitlines()
        assert lines == [
            "base", "4869", "5", "query=hello%20world", "Value: hello world", "FASM2", "silent update", "de",
            "Panel event", "calendar on child form", "calendar on panel"], lines
        assert picture.read_bytes().startswith(b"BM")
        assert read_samples(averaged) == (4000, 2, (50, -20))


def check_appearance(run, work, sdk):
    controls = [
        ("Button", 0xD4D3D2, 0x594837),
        ("Label", 0xB0D5F0, None),
        ("Edit", 0xE2DFDB, None),
        ("Memo", 0xDADBEF, 0x344352),
        ("CheckBox", 0xEAE6D2, 0x364353),
        ("RadioButton", 0xEFDEDA, 0x3B4B5B),
        ("GroupBox", 0xD0DDE1, 0x5E4E3E),
        ("Panel", None, 0x485868),
        ("ComboBox", 0xEFEFE2, 0x536373),
    ]
    root_light, root_dark = 0xDDEEDD, 0x322516
    declarations = []
    for i, (name, light, dark) in enumerate(controls, 2):
        declarations.extend((f"Add({name},{i},0,0)", "{", " Width=160", " Height=50"))
        if light is not None:
            declarations.append(f" Color=${light:06X}")  # Delphi COLORREF
        if dark is not None:
            declarations.append(f" Color.Dark=#{dark.to_bytes(3, 'little').hex()}")
        if name == "Edit":
            declarations.append(" Color.Dark=clWindow")
        declarations.append("}")

    system_dark = False
    if os.name == "nt":
        import winreg

        try:
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER,
                                r"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize") as key:
                system_dark = winreg.QueryValueEx(key, "AppsUseLightTheme")[0] == 0
        except FileNotFoundError:
            pass

    scheme = work / "Appearance.sha"
    assembly = work / "Appearance.asm"
    for mode in range(3):
        scheme.write_text(
            f'Make(FASM2)\nAdd(MainForm,1,0,0)\n{{\n Visible=1\n Theme={mode}\n'
            f' Color=#{root_light:06x}\n Color.Dark=#{root_dark.to_bytes(3, "little").hex()}\n}}\n'
            + "\n".join(declarations) + "\n",
            encoding="utf-8",
        )
        run("--generate", scheme, assembly)
        source = assembly.read_text(encoding="ascii")
        assert f"theme_mode = {mode}\n" in source and "hiasm_theme_code\n" in source
        assert "'hiasm-fasm2-runtime.dll'" not in source
        assert f"theme_form HiasmThemeStyle {root_light},{root_dark},THEME_FORM" in source
        assert f"theme_control_4 HiasmThemeStyle {controls[2][1]},-16777211,THEME_INPUT" in source
        if os.name != "nt":
            continue

        use_dark = mode == 2 or (mode == 0 and system_dark)
        background = root_dark if use_dark else root_light
        samples = []
        for i, (name, light, dark) in enumerate(controls, 2):
            expected = dark if use_dark and dark is not None else light
            if name == "Edit" and use_dark:
                expected = 0x24201E
            if expected is None:
                expected = background
            samples.extend((
                f" invoke SendMessageW,[h_main],WM_CTLCOLORSTATIC,[dc],[h_control_{i}]",
                " test rax,rax",
                " jz .failed",
                " invoke GetBkColor,[dc]",
                f" cmp eax,{expected}",
                " jne .failed",
            ))
        # Exercise the painted window and button paths using a memory DC.
        probe = f"""
proc probe_appearance
 local source_dc:QWORD, dc:QWORD, bitmap:QWORD
 cmp [theme_high_contrast],0
 jne .done
 invoke SendMessageW,[h_main],WM_WININICHANGE,0,0
 cmp [theme_dark],{int(use_dark)}
 jne .failed
 invoke GetDC,[h_main]
 mov [source_dc],rax
 invoke CreateCompatibleDC,rax
 test rax,rax
 jz .failed
 mov [dc],rax
 invoke CreateCompatibleBitmap,[source_dc],160,72
 test rax,rax
 jz .failed
 mov [bitmap],rax
 invoke SelectObject,[dc],[bitmap]
 invoke SendMessageW,[h_main],WM_ERASEBKGND,[dc],0
 invoke GetPixel,[dc],10,10
 cmp eax,{background}
 jne .failed
{chr(10).join(samples)}
 invoke SendMessageW,[h_control_2],WM_PRINTCLIENT,[dc],0
 invoke GetPixel,[dc],45,36
 cmp eax,{controls[0][2] if use_dark else controls[0][1]}
 jne .failed
 invoke DeleteDC,[dc]
 invoke DeleteObject,[bitmap]
 invoke ReleaseDC,[h_main],[source_dc]
.done:
 invoke ExitProcess,0
.failed:
 invoke ExitProcess,2
endp
"""
        source = source.replace(" mov [ready],1\n", " mov [ready],1\n fastcall probe_appearance\n", 1)
        source = source.replace("\nhiasm_theme_code\n", "\nhiasm_theme_code\n" + probe, 1)
        assembly.write_text(source, encoding="ascii")
        executable = assembly.with_suffix(".exe")
        result = subprocess.run([sdk / "fasmg.exe", assembly, executable], cwd=work,
                                env=dict(os.environ, INCLUDE=str(sdk / "include")), capture_output=True, timeout=10)
        assert result.returncode == 0, (mode, result.stdout, result.stderr)
        result = subprocess.run([executable], cwd=work, timeout=10)
        assert result.returncode == 0, (mode, result.returncode)


def check_layout_and_text(run, work, sdk):
    scheme = work / "LayoutText.sha"
    assembly = scheme.with_suffix(".asm")
    caption = "Текст 🌙"
    quiet = "Без события"
    scheme.write_text(f"""Make(FASM2)
Add(MainForm,1,0,0)
{{
 Visible=1
 Width=320
 Height=200
 Font=[Segoe UI,11,0,0,1]
}}
Add(Button,2,0,0)
{{
 Left=19
 Top=17
 Width=100
 Height=40
 Font=[Consolas,12,3,0,1]
 Data=String({caption})
 link(onClick,11:doEvent1,[])
}}
Add(Label,3,0,0)
{{
 Font=[Arial,9,0,0,1]
 ParentFont=0
 link(Text,8:Caption,[])
}}
Add(Edit,4,0,0)
{{
 link(onChange,8:doText,[])
 link(onEnter,8:doText,[])
}}
Add(Memo,5,0,0)
{{
 link(onChange,9:doText,[])
}}
Add(Panel,6,0,0)
{{
}}
Add(ComboBox,7,0,0)
{{
 Style=1
 Point(doEditText)
}}
Add(Label,8,0,0)
{{
}}
Add(Label,9,0,0)
{{
}}
Add(CheckBox,10,0,0)
{{
}}
Add(Hub,11,0,0)
{{
 OutCount=10
 link(onEvent1,1:doCaption,[])
 link(onEvent2,2:doCaption,[])
 link(onEvent3,4:doText,[])
 link(onEvent4,3:doText,[])
 link(onEvent5,5:doText,[])
 link(onEvent6,6:doCaption,[])
 link(onEvent7,7:doEditText,[])
 link(onEvent8,10:doCaption,[])
 link(onEvent9,12:doData,[])
 link(onEvent10,13:doData,[])
}}
Add(DoData,12,0,0)
{{
 Data=String({quiet})
 link(onEventData,4:doText2,[])
}}
Add(DoData,13,0,0)
{{
 Data=Integer(-123)
 link(onEventData,5:doAppend,[])
}}
Add(Panel,14,0,0)
{{
 Width=140
 Height=110
 link(onEvent1,9:doText,[])
}}
BEGIN_SDK
 Add(EditMulti,15,0,0)
 {{
  EventCount=1
 }}
 Add(Panel,16,0,0)
 {{
  Left=15
  Top=10
  Width=105
  Height=60
  link(onEvent1,15:onEvent1,[])
 }}
 BEGIN_SDK
  Add(EditMulti,17,0,0)
  {{
   EventCount=1
  }}
  Add(Button,18,0,0)
  {{
   Left=6
   Top=8
   Data=String(Nested click)
   link(onClick,17:onEvent1,[])
  }}
 END_SDK
END_SDK
""", encoding="utf-8")
    run("--generate", scheme, assembly)
    source = assembly.read_text(encoding="ascii")
    assert "hiasm_form_style = WS_CLIPCHILDREN or WS_OVERLAPPEDWINDOW" in source
    assert "hiasm_form_has_font = 1" in source and "fastcall hiasm_layout_controls" in source
    assert "'hiasm-fasm2-runtime.dll'" not in source
    if os.name != "nt":
        return

    def wide(value):
        utf16 = value.encode("utf-16-le")
        return ",".join(str(int.from_bytes(utf16[i:i + 2], "little")) for i in range(0, len(utf16), 2)) + ",0"

    expectations = {
        "h_main": "expected_caption",
        "h_control_2": "expected_caption",
        "h_control_3": "expected_caption",
        "h_control_4": "expected_quiet",
        "h_control_5": "expected_memo",
        "h_control_6": "expected_caption",
        "h_control_7": "expected_caption",
        "h_control_8": "expected_caption",
        "h_control_9": "expected_memo",
        "h_control_10": "expected_caption",
    }
    data = "\n".join(f"expected_{key} du {wide(value)}" for key, value in
                     (("caption", caption), ("quiet", quiet), ("memo", caption + "-123"), ("panel_event", "Nested click")))
    assertions = []
    for window, expected in expectations.items():
        assertions.extend((
            f" invoke GetWindowTextW,[{window}],addr caption,80",
            f" invoke lstrcmpW,addr caption,{expected}",
            " test eax,eax",
            f" jnz .text_error_{window}",
        ))
    errors = "\n".join(f".text_error_{window}:\n invoke ExitProcess,{code}"
                       for code, window in enumerate(expectations, 10))
    probe = f"""
proc probe_layout_text
 local area:RECT, suggested:RECT, font:LOGFONT, caption[80]:WORD
 invoke GetClientRect,[h_main],addr area
 fastcall hiasm_scale,320
 cmp [area.right],eax
 jne .geometry_error
 fastcall hiasm_scale,200
 cmp [area.bottom],eax
 jne .geometry_error
 invoke SendMessageW,[h_control_2],WM_GETFONT,0,0
 invoke GetObjectW,rax,sizeof.LOGFONT,addr font
 cmp eax,sizeof.LOGFONT
 jne .font_error
 cmp [font.lfItalic],1
 jne .font_error
 cmp [font.lfWeight],FW_BOLD
 jne .font_error
 invoke SendMessageW,[h_control_3],WM_GETFONT,0,0
 cmp rax,[hiasm_form_font]
 jne .font_error
 mov [suggested.left],40
 mov [suggested.top],40
 mov [suggested.right],560
 mov [suggested.bottom],400
 invoke SendMessageW,[h_main],HIASM_WM_DPICHANGED,144,addr suggested
 invoke GetWindowRect,[h_control_2],addr area
 invoke MapWindowPoints,0,[h_main],addr area,2
 cmp [area.left],29
 jne .dpi_error
 cmp [area.top],26
 jne .dpi_error
 mov eax,[area.right]
 sub eax,[area.left]
 cmp eax,150
 jne .dpi_error
 mov eax,[area.bottom]
 sub eax,[area.top]
 cmp eax,60
 jne .dpi_error
 invoke SendMessageW,[h_control_2],WM_GETFONT,0,0
 invoke GetObjectW,rax,sizeof.LOGFONT,addr font
 cmp [font.lfHeight],-24
 jne .font_error
 invoke SendMessageW,[h_control_2],BM_CLICK,0,0
{chr(10).join(assertions)}
 invoke SendMessageW,[h_control_4],WM_CHAR,VK_RETURN,1
 invoke GetWindowTextW,[h_control_8],addr caption,80
 invoke lstrcmpW,addr caption,expected_quiet
 test eax,eax
 jnz .enter_error
 invoke GetWindowTextW,[h_control_4],addr caption,80
 invoke lstrcmpW,addr caption,expected_quiet
 test eax,eax
 jnz .enter_error
 invoke GetParent,[h_control_18]
 cmp rax,[h_control_16]
 jne .panel_error
 invoke GetParent,[h_control_16]
 cmp rax,[h_control_14]
 jne .panel_error
 invoke SendMessageW,[h_control_18],BM_CLICK,0,0
 invoke GetWindowTextW,[h_control_9],addr caption,80
 invoke lstrcmpW,addr caption,expected_panel_event
 test eax,eax
 jnz .panel_error
 invoke ExitProcess,0
.geometry_error:
 invoke ExitProcess,2
.font_error:
 invoke ExitProcess,3
.dpi_error:
 invoke ExitProcess,4
.enter_error:
 invoke ExitProcess,5
.panel_error:
 invoke ExitProcess,6
{errors}
endp
"""
    source = source.replace("section '.code' code readable executable\n", data + "\nsection '.code' code readable executable\n", 1)
    source = source.replace(" mov [ready],1\n", " mov [ready],1\n fastcall probe_layout_text\n", 1)
    source = source.replace("\nhiasm_text_code\n", "\nhiasm_text_code\n" + probe, 1)
    assembly.write_text(source, encoding="ascii")
    executable = scheme.with_suffix(".exe")
    result = subprocess.run([sdk / "fasmg.exe", assembly, executable], cwd=work,
                            env=dict(os.environ, INCLUDE=str(sdk / "include")), capture_output=True, timeout=10)
    assert result.returncode == 0, (result.stdout, result.stderr)
    result = subprocess.run([executable], cwd=work, timeout=10)
    failed_window = dict(enumerate(expectations, 10)).get(result.returncode)
    assert result.returncode == 0, ("FASM2 layout and text", result.returncode, failed_window)


def check_sections(run, work, examples, lrelease):
    root = Path(os.environ["SystemRoot"])
    runtime_env = dict(os.environ, PATH=f"{root / 'System32'};{root}")

    def run_scheme(name, source, destination=work):
        scheme = work / (name + ".sha")
        scheme.write_text(source, encoding="utf-8")
        executable = destination / (name + ".exe")
        run("--build", scheme, executable)
        task = subprocess.run([executable], env=runtime_env, cwd=work, capture_output=True, timeout=12)
        assert task.returncode == 0, (name, task.returncode, task.stdout, task.stderr)
        return task.stdout.decode("utf-8")

    platform = (examples / "CrossPlatform/PlatformWelcome.sha").read_text(encoding="utf-8")
    stop = "\nAdd(Timer,500,40,40)\n{\n Interval=40\n AutoStop=1\n link(onStop,1:doClose,[])\n}\n"
    output = run_scheme("PlatformCheck", platform + stop)
    assert "HiAsm on Windows!" in output and "+-----+-----+" in output and "Bash/zsh" not in output, output

    combo = """Make(FASM2)
Add(MainForm,1,25,30)
{
 Visible=1
 link(onCreate,2:doEvent1,[])
}
Add(Hub,2,70,30)
{
 OutCount=5
 link(onEvent1,4:doData,[])
 link(onEvent2,6:doWrite,[])
 link(onEvent3,3:doData,[])
 link(onEvent4,6:doWrite,[])
 link(onEvent5,1:doClose,[])
}
Add(DoData,3,110,30)
{
 Data=String(Only)
 link(onEventData,5:doText,[])
}
Add(DoData,4,110,65)
{
 Data=String(Second)
 link(onEventData,5:doEditText,[])
}
Add(ComboBox,5,170,30)
{
 Style=2
 Strings=#5:First|6:Second|
 Point(doEditText)
 Point(EditText)
}
Add(Write,6,240,30)
{
 link(Data,5:EditText,[])
}
"""
    assert run_scheme("ComboText", combo).splitlines() == ["Second", "Only"]

    catalog = (examples / "Localization/Welcome.de.ts").read_bytes()
    (work / "Welcome.de.ts").write_bytes(catalog)
    (work / "Exported.ts").write_bytes(catalog)
    scheme = """Make(FASM2)
Add(MainForm,1,25,30)
{
 Visible=1
 link(onCreate,2:doEvent1,[])
}
Add(Hub,2,70,30)
{
 OutCount=8
 link(onEvent1,3:doWrite,[])
 link(onEvent2,6:doTranslate,[])
 link(onEvent3,7:doClear,[])
 link(onEvent4,6:doTranslate,[])
 link(onEvent5,8:doExport,[])
 link(onEvent6,9:doCheck,[])
 link(onEvent7,12:doOpen,[])
 link(onEvent8,13:doWork1,[])
}
Add(Write,3,155,30)
{
 link(Data,4:Text,[])
}
Add(Edit,4,240,30)
{
 Text="Welcome to HiAsm!"
 MakeTrans(Text)
}
Add(Write,5,280,75)
{
}
Add(TranslateText,6,155,75)
{
 Source="Welcome to HiAsm!"
 link(onText,5:doWrite,[])
}
Add(TranslationCatalog,7,160,120)
{
 FileName="Welcome.de.ts"
}
Add(TsExport,8,155,165)
{
 FileName="Exported.ts"
 Language="de"
 link(onExport,5:doWrite,[])
 link(onError,5:doWrite,[])
}
Add(LinuxFlag,9,155,210)
{
 link(onFalse,10:doData,[])
}
Add(DoData,10,218,210)
{
 link(Data,9:Match,[])
 link(onEventData,5:doWrite,[])
}
Add(Label,11,245,165)
{
 Caption="New & exported 🚀"
}
Add(SerialPort,12,215,252)
{
 link(onError,5:doWrite,[])
}
Add(Win32FlagContainer,13,215,296)
{
 link(onEvent1,5:doWrite,[])
}
BEGIN_SDK
  Add(PlatformFlagFrame,1,14,14)
  {
   EventCount=1
   link(doWork1,2:doData,[])
  }
  Add(DoData,2,70,44)
  {
   Data=String(Windows container returned)
   link(onEventData,1:onEvent1,[])
  }
END_SDK
Add(POSIXFlagContainer,14,215,340)
{
}
BEGIN_SDK
  Add(PlatformFlagFrame,1,14,14)
  {
  }
  Add(Label,2,70,44)
  {
   Caption="Also export inactive branches"
  }
END_SDK
""" + stop
    output = run_scheme("RuntimeCheck", scheme)
    assert output.count("Willkommen bei HiAsm!") == 2, output
    assert "Welcome to HiAsm!" in output and "Exported.ts" in output and "\r\n0\r\n" in output, output
    assert "Choose a serial port." in output, output
    assert "Windows container returned" in output, output
    messages = ET.parse(work / "Exported.ts").findall("context/message")
    assert {m.findtext("source"): m.findtext("translation") for m in messages} == {
        "Welcome to HiAsm!": "Willkommen bei HiAsm!",
        "Form": "",
        "New & exported 🚀": "",
        "Also export inactive branches": "",
    }
    subprocess.run([lrelease, work / "Welcome.de.ts", "-qm", work / "Welcome.de.qm"],
                   check=True, capture_output=True, timeout=10)
    old_scheme = scheme.replace("Make(FASM2)", "Make(FASM)").replace(
        'FileName="Welcome.de.ts"', 'NameFile="./Welcome.de.qm"\n NameFile$Relative=1')
    destination = work / "legacy-qm"
    destination.mkdir()
    assert run_scheme("QmCheck", old_scheme, destination).count("Willkommen bei HiAsm!") == 2
    check_native_localization(run_scheme, work)


def check_native_localization(run_scheme, work):
    caption = r'Open "A" & <tag> C:\data 🚀'
    write_catalog(work / "initial.de.ts", {
        caption: 'Öffnen "A" & <tag> C:\\daten 🚀',
        "Line one\nLine two": "Zeile eins\nZeile zwei",
        "First\nSecond": "Erste\nZweite",
        "First": "Erste",
        "Open project": "Projekt öffnen",
    })
    write_catalog(work / "imported.de.ts", {caption: "Importiert"})
    target = work / "native-localization"
    target.mkdir()
    scheme = Scheme()
    scheme.nodes[0] = "Make(FASM2)"
    add, link = scheme.add, scheme.link
    add("MainForm", 1, "Visible=1", link("onCreate", 2, "doEvent1"))
    scheme.hub(2, (6, "doWrite"), (7, "doWrite"), (8, "doData"), (9, "doWrite"), (10, "doExport"),
               (11, "doData"), (12, "doData"), (13, "doTranslate"), (1, "doClose"))
    add("Label", 3, f'Caption="{caption}"', "Point(Caption)")
    add("Memo", 4, "Text=#8:Line one|8:Line two|")
    add("ComboBox", 5, "Style=2", 'Text="First"', "Strings=#5:First|6:Second|",
        "Point(EditText)", "Point(doSelectString)")
    add("Write", 6, link("Data", 3, "Caption"))
    add("Write", 7, link("Data", 4, "Text"))
    add("DoData", 8, "Data=String(Zweite)", link("onEventData", 5, "doSelectString"))
    add("Write", 9, link("Data", 5, "EditText"))
    add("TsExport", 10, 'FileName=".\\Interface.ts"', "FileName$Relative=1", 'Language="ru"')
    add("DoData", 11, f"Data=String({(work / 'imported.de.ts').as_posix()})", link("onEventData", 14, "doImport"))
    add("DoData", 12, "Data=String(invalid.qm)", link("onEventData", 14, "doImport"))
    add("TranslateText", 13, f'Source="{caption}"', link("onText", 15, "doWrite"))
    add("TsImport", 14, 'FileName="unavailable.ts"', link("onImport", 15, "doWrite"),
        link("onError", 15, "doWrite"))
    add("Write", 15)
    add("TranslationCatalog", 16, 'NameDir=".\\initial.de.ts"', "NameDir$Relative=1")
    add("Button", 17, 'Caption="Open project"')
    output = run_scheme("NativeLocalization", scheme.text(), target).splitlines()
    assert output == ['Öffnen "A" & <tag> C:\\daten 🚀', "Zeile eins", "Zeile zwei", "Zweite", "de",
                      "Choose a .ts catalog.", "Importiert"], output
    rows = {m.findtext("source"): m.findtext("translation") for m in ET.parse(work / "Interface.ts").iter("message")}
    assert rows[caption] == ""
    assert "Line one\nLine two" in rows and "First\nSecond" in rows
    assert rows["Open project"] == "Открыть проект", rows


if __name__ == "__main__":
    main()
