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


def main():
    app, source = (Path(arg).resolve() for arg in sys.argv[1:3])
    pack = source / "packs/fasm2"
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen", HIASM4_ROOTS="", HIASM_FASM_LEGACY="0")
    env.pop("HIASM_PACKS_DIR", None)
    env["HIASM_FASM1"] = "unused-fasm1.exe"

    def run(*args, expected=0, message=b""):
        result = subprocess.run([app, *args], env=env, capture_output=True, timeout=30)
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
            for group, count in (("CrossPlatform", 11), ("Localization", 3), ("Ports", 1)):
                assert db.execute(
                    "SELECT count(*) FROM elements JOIN groups ON tab=groups.id WHERE groups.name=?", (group,)
                ).fetchone() == (count,)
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
                     (("caption", caption), ("quiet", quiet), ("memo", caption + "-123")))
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
 invoke ExitProcess,0
.geometry_error:
 invoke ExitProcess,2
.font_error:
 invoke ExitProcess,3
.dpi_error:
 invoke ExitProcess,4
.enter_error:
 invoke ExitProcess,5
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

    def run_scheme(name, source):
        scheme = work / (name + ".sha")
        scheme.write_text(source, encoding="utf-8")
        executable = scheme.with_suffix(".exe")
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
 Caption="New & marked 🚀"
 MakeTrans(Caption)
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
   MakeTrans(Caption)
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
        "New & marked 🚀": "",
        "Also export inactive branches": "",
    }
    subprocess.run([lrelease, work / "Welcome.de.ts", "-qm", work / "Welcome.de.qm"],
                   check=True, capture_output=True, timeout=10)
    assert run_scheme("QmCheck", scheme.replace("Welcome.de.ts", "Welcome.de.qm")).count("Willkommen bei HiAsm!") == 2


if __name__ == "__main__":
    main()
