"""Verify the Controls catalog and run an application built by HiAsm."""
import os
from pathlib import Path
import sqlite3
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
from zlib import compress


CONTROLS = (
    "Timer MMTimer Message DropFile ClipboardHook MinMaxSize PopupMenu Application "
    "IconGraph IconAnimation TrayIcon TaskProgressBar StyleXP BaloonToolTips HiAsmSDK UseActiveX DragText"
).split()


def main():
    app, root = map(Path, sys.argv[1:])
    pack = root / "packs/cpp"
    with sqlite3.connect(":memory:") as catalog:
        catalog.executescript((pack / "elements.sql").read_text(encoding="utf-8-sig"))
        rows = catalog.execute("SELECT name FROM elements WHERE tab = 3 ORDER BY pos").fetchall()
        assert [row[0] for row in rows] == CONTROLS, rows
        planned = {name for name, in catalog.execute("SELECT name FROM planned_elements")}
        for name in CONTROLS:
            assert name not in planned
            assert (pack / "conf" / f"{name}.ini").is_file()
            assert (pack / "lang/ru/conf" / f"{name}.lang").is_file()
            assert (pack / "icon" / f"{name}.ico").is_file()

    env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
    env["PATH"] = str(app.parent) + os.pathsep + env.get("PATH", "")

    def run(*command):
        result = subprocess.run(command, env=env, capture_output=True, timeout=120)
        if result.returncode:
            output = (result.stdout + result.stderr).decode("utf-8", "replace")
            raise RuntimeError(f"{command}: exit code {result.returncode}\n{output}")

    with TemporaryDirectory(prefix="hiasm-control-ports-") as temp:
        work = Path(temp)
        scheme = work / "controls.sha"
        program = work / ("controls.exe" if os.name == "nt" else "controls")
        input_scheme = work / "nested.sha"
        output_scheme = work / "roundtrip.sha"
        status = work / "status.txt"
        input_text = 'Make(cpp)\nAdd(MainForm,1,20,20)\n{\n Caption="Пример"\n}\n'
        input_scheme.write_text(input_text, encoding="utf-8", newline="\n")
        nodes = ["Make(cpp)"]

        def link(source, target, point):
            return f"link({source},{target}:{point},[])"

        def add(kind, id, *fields):
            nodes.extend([f"Add({kind},{id},{20 + id * 45},30)", "{", *(" " + item for item in fields), "}"])

        def hub(id, *endpoints):
            add("Hub", id, f"OutCount={len(endpoints)}",
                *(link(f"onEvent{i}", target, point) for i, (target, point) in enumerate(endpoints, 1)))

        def data(id, value, target, point):
            add("DoData", id, f"Data={value}", link("onEventData", target, point))

        add("MainForm", 1, link("onCreate", 2, "doEvent1"))
        hub(2, (20, "doData"), (21, "doData"), (22, "doData"), (23, "doData"), (24, "doData"),
            (25, "doData"), (12, "doAnimation"), (3, "doTimer"))
        add("Timer", 3, "Enable=1", "Interval=15", "AutoStop=2", "Point(onStop)",
            link("onTimer", 31, "doData"), link("onStop", 4, "doTimer"))
        add("MMTimer", 4, "Enable=1", "Interval=10", "AutoStop=2", "Point(onStop)",
            link("onTimer", 32, "doData"), link("onStop", 30, "doEvent1"))
        add("Message", 5, "Point(doIcon)")
        add("DropFile", 6, "Point(doAccept)", "Point(onStartDrop)")
        add("ClipboardHook", 7)
        add("MinMaxSize", 8, "EnabledMinMax=0", "Point(doMinWidth)")
        add("PopupMenu", 9, "Menu=#3:One|1:-|3:Two|", "Point(onEndPopup)")
        add("Application", 10, 'Info="Controls test"', "Point(onTerminate)", link("onTerminate", 34, "doSave"))
        add("IconGraph", 11, "Style=3", "Point(onBmpGraph)", link("onBmpGraph", 26, "doLoad"))
        pixels = b"\x00\x00\xff\x00"
        bmp = (struct.pack("<2sIHHI", b"BM", 54 + len(pixels), 0, 0, 54)
               + struct.pack("<IiiHHIIiiII", 40, 1, 1, 1, 24, 0, len(pixels), 0, 0, 0, 0) + pixels)
        bitmap = f"[ZIP{struct.pack('<I', len(bmp)).hex()}{compress(bmp).hex()}]"
        add("IconAnimation", 12, "IndexArray=['one'=0,'two'=0]", f"Bitmaps=['red'={bitmap}]",
            "Delay=10", link("onBitmapFrame", 27, "doLoad"), link("onEndCycle", 28, "doData"))
        add("TrayIcon", 13)
        add("TaskProgressBar", 14, "Point(Position)")
        add("StyleXP", 15)
        add("BaloonToolTips", 16)
        add("HiAsmSDK", 17, "Left=24", "Top=40", "Width=300", "Height=220")
        add("UseActiveX", 18, 'CLSID="HiAsm.Test.Missing"', link("onError", 35, "doData"))
        add("DragText", 19)
        data(20, f"String({input_scheme.as_posix()})", 17, "doLoadFromFile")
        data(21, f"String({output_scheme.as_posix()})", 17, "doSaveToFile")
        data(22, "Integer(3)", 5, "doIcon")
        data(23, "Integer(172)", 8, "doMinWidth")
        data(24, "Integer(66)", 14, "doPosition")
        data(25, "Integer(66)", 11, "doPosition1")
        add("Image", 26)
        add("Image", 27)
        data(28, "String(animation-ended)", 36, "doAdd")
        hub(30, (33, "doData"), (37, "doData"), (38, "doData"), (36, "doSave"), (1, "doClose"))
        data(31, "String(timer)", 34, "doAdd")
        data(32, "String(multimedia)", 34, "doAdd")
        add("DoData", 33, link("Data", 14, "Position"), link("onEventData", 34, "doAdd"))
        add("Memo", 34, f'FileName="{status.as_posix()}"')
        data(35, "String(activex-error)", 34, "doAdd")
        add("Memo", 36, f'FileName="{(work / "animation.txt").as_posix()}"')
        add("DoData", 37, link("Data", 26, "ImageWidth"), link("onEventData", 34, "doAdd"))
        add("DoData", 38, link("Data", 27, "ImageWidth"), link("onEventData", 34, "doAdd"))
        scheme.write_text("\n".join(nodes) + "\n", encoding="utf-8")
        run(app, "--build", scheme, program)
        run(program)
        assert output_scheme.read_text(encoding="utf-8") == input_text
        lines = status.read_text(encoding="utf-8").splitlines()
        assert lines == ["activex-error", "timer", "timer", "multimedia", "multimedia", "66", "16", "16"], lines
        assert (work / "animation.txt").read_text(encoding="utf-8").splitlines() == ["animation-ended"]


if __name__ == "__main__":
    main()
