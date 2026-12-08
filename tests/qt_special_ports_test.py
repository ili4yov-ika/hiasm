"""Check the Special palette and compile and run native schemes with it."""

import os
from pathlib import Path
import sqlite3
import subprocess
import sys
from tempfile import TemporaryDirectory

from qt_package_ports_test import Scheme


def verify_catalog(root):
    with sqlite3.connect(":memory:") as catalog:
        catalog.executescript((root / "packs/cpp/elements.sql").read_text(encoding="utf-8-sig"))
        rows = [name for name, in catalog.execute(
            "SELECT e.name FROM elements e JOIN groups g ON e.tab=g.id WHERE g.name='Special' ORDER BY e.pos"
        )]
        assert rows == [
            "KeyHook", "CallDLL", "UseHiDLL", "DynamicHiDLL", "UseLoadDLL", "*Special_Порты",
            "LPT", "COM", "COMEX", "GamePort", "PortIO", "EnumCOM", "SerialPort",
        ], rows
        assert not catalog.execute(
            "SELECT name FROM planned_elements WHERE group_name IN ('Misc','Special')"
        ).fetchall()


def exercise_libraries(build, work, library):
    report = work / "libraries.txt"
    scheme = Scheme()
    add, link, hub = scheme.add, scheme.link, scheme.hub
    add("MainForm", 1)
    add("Timer", 2, "Interval=30", "AutoStop=1", link("onTimer", 3, "doEvent1"))
    hub(3, (4, "doData"), (6, "doData"), (7, "doData"), (9, "doData"),
        (11, "doLoad"), (12, "doData"), (11, "doUnLoad"), (14, "doData"),
        (15, "doSave"), (1, "doClose"))
    add("DoData", 4, "Data=Integer(123)", link("onEventData", 5, "doEvent1"))
    add("CallDLL", 5, f'DLLName="{library.as_posix()}"', "WorkCount=1", "EventCount=1", "VarCount=1",
        "DataCount=1", link("onEvent1", 15, "doAdd"), link("Data1", 16, "Value"))
    add("DoData", 6, link("Data", 5, "EVar1"), link("onEventData", 15, "doAdd"))
    add("DoData", 7, "Data=String(hello)", link("onEventData", 8, "run"))
    named = ("WorkPoints='run'", "EventPoints='done'", "VarPoints='constant'", "DataPoints='source'")
    add("UseHiDLL", 8, f'DLLName="{library.as_posix()}"', *named,
        link("done", 15, "doAdd"), link("source", 16, "Value"))
    add("DoData", 9, link("Data", 8, "constant"), link("onEventData", 15, "doAdd"))
    add("DynamicHiDLL", 10, 'Name="testLibrary"', *named,
        link("done", 15, "doAdd"), link("source", 16, "Value"))
    add("UseLoadDLL", 11, 'LoadDllManager="testLibrary"', f'DLLName="{library.as_posix()}"',
        "Point(onLoad)", "Point(onUnLoad)", "Point(Handle)", "Point(onError)",
        link("onLoad", 13, "doData"), link("onUnLoad", 17, "doData"), link("onError", 15, "doAdd"))
    add("DoData", 12, "Data=String(dynamic)", link("onEventData", 10, "run"))
    add("DoData", 13, "Data=String(loaded)", link("onEventData", 15, "doAdd"))
    add("DoData", 14, link("Data", 11, "Handle"), link("onEventData", 15, "doAdd"))
    add("Memo", 15, f'FileName="{report.as_posix()}"')
    add("Memory", 16, "Default=String(источник)")
    add("DoData", 17, "Data=String(unloaded)", link("onEventData", 15, "doAdd"))
    build("special-library", scheme)
    output = report.read_text(encoding="utf-8-sig").splitlines()
    assert output == [
        "123", "источник", "-42", "hello", "источник", "1.25",
        "loaded", "dynamic", "источник", "unloaded", "0",
    ], output


def exercise_devices(build, work):
    device = work / "registers.bin"
    device.write_bytes(bytes(1024))
    report = work / "devices.txt"
    scheme = Scheme()
    add, link, hub = scheme.add, scheme.link, scheme.hub
    add("MainForm", 1)
    add("Timer", 2, "Interval=30", "AutoStop=1", link("onTimer", 3, "doEvent1"))
    hub(3, (5, "doData"), (4, "doRead"), (12, "doData"), (7, "doDataIn"), (8, "doData"),
        (7, "doCheck"), (11, "doCheck"), (10, "doSave"), (1, "doClose"))
    add("PortIO", 4, "Port=256", "Type=1", "Index=1", "Count=2", f'Device="{device.as_posix()}"',
        link("onRead", 10, "doAdd"))
    add("DoData", 5, "Data=Integer(4660)", link("onEventData", 4, "doWrite"))
    add("PortIO", 6, "Port=889", f'Device="{device.as_posix()}"')
    add("LPT", 7, f'Device="{device.as_posix()}"', "Point(doD7)", "Point(doDataIn)", "Point(onDataIn)", "Point(onACK)",
        link("onDataIn", 10, "doAdd"), link("onACK", 10, "doAdd"), link("onStatus", 10, "doAdd"))
    add("DoData", 8, "Data=Integer(64)", link("onEventData", 6, "doWrite"))
    add("KeyHook", 9, "Point(doKillKey)", link("onKeyDown", 9, "doKillKey"))
    add("Memo", 10, f'FileName="{report.as_posix()}"')
    add("GamePort", 11, "Device=255", "Point(onError)", link("onError", 10, "doAdd"))
    add("DoData", 12, "Data=Integer(1)", link("onEventData", 7, "doD7"))
    build("special-devices", scheme)
    output = report.read_text(encoding="utf-8-sig").splitlines()
    assert output == ["4660", "128", "1", "64", "Joystick is unavailable"], output
    assert device.read_bytes()[257:259] == b"\x34\x12"


def exercise_serial(build, work):
    scheme = Scheme()
    add, link, hub = scheme.add, scheme.link, scheme.hub
    add("MainForm", 1)
    add("Timer", 2, "Interval=30", "AutoStop=1", link("onTimer", 3, "doEvent1"))
    hub(3, (4, "doEnumPorts"), (5, "doRead"), (6, "doDataBits"), (6, "doParity"),
        (6, "doStopBits"), (6, "doSetComState"), (6, "doWrite"),
        (7, "doSave"), (1, "doClose"))
    add("EnumCOM", 4)
    add("COM", 5)
    add("COMEX", 6, "Point(doDataBits)", "Point(doParity)", "Point(doStopBits)", "Point(doSetComState)",
        "Point(onDSR)", "Point(onCTS)", "Point(onDCD)", "Point(onRING)", "Point(onSetComState)",
        link("onDSR", 7, "doAdd"), link("onCTS", 7, "doAdd"), link("onDCD", 7, "doAdd"),
        link("onRING", 7, "doAdd"), link("onSetComState", 7, "doAdd"), link("onSyncWrite", 7, "doAdd"))
    report = work / "serial.txt"
    add("Memo", 7, f'FileName="{report.as_posix()}"')
    build("special-serial", scheme)
    output = report.read_text(encoding="utf-8-sig").splitlines()
    assert output == ["0", "0"], output


def main():
    app, root, library = map(Path, sys.argv[1:4])
    serial = sys.argv[4] == "1"
    verify_catalog(root)
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
    env["PATH"] = str(app.parent) + os.pathsep + env.get("PATH", "")

    with TemporaryDirectory(prefix="hiasm-special-") as temp:
        work = Path(temp)

        def run(*command, timeout):
            result = subprocess.run(command, env=env, capture_output=True, timeout=timeout)
            if result.returncode:
                raise RuntimeError(f"{command}: exit code {result.returncode}\n" +
                                   (result.stdout + result.stderr).decode("utf-8", "replace"))

        def build(name, scheme):
            source = work / (name + ".sha")
            program = work / (name + (".exe" if os.name == "nt" else ""))
            source.write_text(scheme.text(), encoding="utf-8")
            run(app, "--build", source, program, timeout=180)
            run(program, timeout=15)

        exercise_libraries(build, work, library.resolve())
        exercise_devices(build, work)
        if serial:
            exercise_serial(build, work)


if __name__ == "__main__":
    main()
