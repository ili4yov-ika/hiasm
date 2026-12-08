"""Verify the Qt runtime of the System group with generated schemes."""

import os
from pathlib import Path
import shutil
import sqlite3
import subprocess
import sys
from tempfile import TemporaryDirectory
import zipfile

from qt_package_ports_test import Scheme

SECTIONS = (
    "Параметры", "Устройства", "Компоненты", "WMI", "MailSlot", "DDE", "Потоки", "Дата-время", "Benchmark"
)


def verify_catalog(root):
    with sqlite3.connect(":memory:") as db:
        db.executescript((root / "packs/cpp/elements.sql").read_text(encoding="utf-8-sig"))
        rows = db.execute("SELECT e.name,e.info FROM elements e JOIN groups g ON e.tab=g.id "
                          "WHERE g.name='System' ORDER BY e.pos").fetchall()
        assert tuple(label for name, label in rows if name.startswith("*")) == SECTIONS
        assert len({name for name, _ in rows if not name.startswith("*")}) == 54
        assert not db.execute("SELECT name FROM planned_elements WHERE group_name='System'").fetchall()
        for name, _ in rows:
            if name.startswith("*"):
                continue
            assert (root / f"packs/cpp/conf/{name}.ini").is_file(), name
            assert (root / f"packs/cpp/code/{name}.hws").is_file(), name


def build_and_run(app, work, name, scheme, env):
    source = work / (name + ".sha")
    program = work / (name + (".exe" if os.name == "nt" else ""))
    source.write_text(scheme.text(), encoding="utf-8")
    for command, timeout in (((app, "--build", source, program), 120), ((program,), 30)):
        result = subprocess.run(command, env=env, capture_output=True, timeout=timeout)
        if result.returncode:
            output = (result.stdout + result.stderr).decode("utf-8", "replace")
            raise RuntimeError(f"{command}: exit code {result.returncode}\n{output}")


def exercise_system(app, work, env):
    scheme = Scheme()
    add, link, hub = scheme.add, scheme.link, scheme.hub
    status = work / "status.txt"
    add("MainForm", 1)
    add("Timer", 2, "Interval=25", "AutoStop=1", link("onTimer", 3, "doEvent1"))
    hub(3, (20, "doCreate"), (20, "doSet"), (21, "doWait"), (22, "doCreateAndRelease"),
        (23, "doData"), (24, "doData"), (25, "doCalc"), (26, "doEnumDays"), (27, "doExec"),
        (35, "doData"), (37, "doData"), (29, "doStartBenchmark"))
    add("Memo", 4, f'FileName="{status.as_posix()}"')
    add("Events", 20, f'Name="{work.name}"')
    add("WaitObject", 21, "Time=100", link("ObjHandle", 20, "ObjHandle"), link("onWait", 30, "doData"))
    add("Mutex", 22, f'Name="{work.name}.mutex"', link("onReleased", 31, "doData"))
    add("DoData", 23, link("Data", 32, "RAM"), link("onEventData", 4, "doAdd"))
    add("DoData", 24, link("Data", 33, "CPUCount"), link("onEventData", 4, "doAdd"))
    add("DateDiff", 25, link("DateTime1", 34, "Value"), link("DateTime2", 38, "Value"), link("onCalc", 4, "doAdd"))
    add("MonthCalendar", 26, "Year=2024", "Month=2", link("onDay", 4, "doAdd"))
    program, arguments = ("cmd.exe", "/d /c exit 7") if os.name == "nt" else ("/bin/sh", '-c "exit 7"')
    add("WinExec", 27, f'FileName="{program}"', f'Param="{arguments}"', "RunEvent=1", link("onExec", 4, "doAdd"))
    add("Thread", 28, "Delay=1", link("onSyncExec", 41, "doEvent1"))
    add("BenchmarkCPU", 29, "ThreadCount=1", "Iterations=1000", link("onBenchmark", 40, "doEvent1"))
    add("DoData", 30, "Data=String(event)", link("onEventData", 4, "doAdd"))
    add("DoData", 31, "Data=String(mutex)", link("onEventData", 4, "doAdd"))
    add("MemoryStatus", 32, "Scale=2")
    add("CPU", 33)
    add("Memory", 34, "Default=Real(45300.0)")
    add("DoData", 35, link("Data", 36, "FormatTime"), link("onEventData", 4, "doAdd"))
    add("Time", 36, 'Format="Y-M-D"')
    add("DoData", 37, link("Data", 42, "CompName"), link("onEventData", 4, "doAdd"))
    add("Memory", 38, "Default=Real(45301.5)")
    hub(40, (4, "doAdd"), (54, "doStartBenchmark"))
    hub(41, (28, "doStop"), (43, "doDeferredEvent"))
    add("ComputerInfo", 42)
    add("DeferredEvent", 43, "Delay=1", link("onDeferredEvent", 44, "doSynchronize"))
    add("Synchronize", 44, link("onSync", 45, "doSafeMode"))
    add("SafeMode", 45, link("onSafeMode", 46, "doEvent1"))
    hub(46, (4, "doSave"), (1, "doClose"))
    for id, name in enumerate(("Sleep", "CPUUsage", "EnumProcess", "MutexThread"), 50):
        add(name, id)
    add("BenchmarkRAM", 54, "MemoryCount=1", link("onBenchmark", 56, "doEvent1"))
    add("BenchmarkHDD", 55, f'HDD="{work.as_posix()}"', link("onBenchmark", 57, "doEvent1"))
    hub(56, (4, "doAdd"), (58, "doData"))
    hub(57, (4, "doAdd"), (28, "doStart"))
    add("DoData", 58, f"Data=String({work.as_posix()})", link("onEventData", 55, "doStartBenchmark"))
    build_and_run(app, work, "system", scheme, env)
    values = status.read_text(encoding="utf-8-sig").splitlines()
    assert values[:2] == ["event", "mutex"], values
    assert int(values[2]) > 0 and int(values[3]) > 0, values
    assert values[4:34] == ["129600", *(str(day) for day in range(1, 30))], values
    assert values[34] == "7" and values[35].count("-") == 2 and values[36], values
    elapsed, ram_speed, disk_speed = map(int, values[37:])
    assert elapsed >= 0 and ram_speed > 0 and disk_speed > 0, values


def exercise_devices(app, work, env, multimedia):
    scheme = Scheme()
    add, link, hub = scheme.add, scheme.link, scheme.hub
    status = work / "devices.txt"
    pdf = work / "printer.pdf"
    add("MainForm", 1)
    add("Timer", 2, "Interval=25", "AutoStop=1", link("onTimer", 3, "doEvent1"))
    hub(3, (20, "doData"), (21, "doData"), (22, "doReadKey"), (25, "doInfo"),
        (36, "doData"), (31, "doCreate"), (32, "doData"))
    add("Memo", 4, f'FileName="{status.as_posix()}"')
    add("DoData", 20, link("Data", 23, "Width"), link("onEventData", 4, "doAdd"))
    add("DoData", 21, link("Data", 24, "Size"), link("onEventData", 4, "doAdd"))
    add("Keyboard", 22, link("onReadKey", 4, "doAdd"))
    add("Screen", 23)
    add("HardDisk", 24, f'Disk="{work.as_posix()}"')
    add("ProcInfo", 25, link("onInfo", 26, "doData"))
    add("DoData", 26, link("Data", 25, "Name"), link("onEventData", 4, "doAdd"))
    slot = work.name
    add("MailSlot_Server", 31, f'Name="{slot}"', link("onStatus", 4, "doAdd"), link("onRead", 34, "doEvent1"))
    add("DoData", 32, "Data=String(mail-message)", link("onEventData", 33, "doWrite"))
    add("MailSlot_Client", 33, f'Name="{slot}"', link("onStatus", 4, "doAdd"))
    hub(34, (4, "doAdd"), (4, "doSave"), (1, "doClose"))
    add("Printer", 35, f'PrnFileName="{pdf.as_posix()}"', link("onPrint", 37, "doDraw"))
    add("DoData", 36, "Data=String(HiAsm print check)", link("onEventData", 35, "doPrint"))
    add("Img_Rectangle", 37, "Point(Bitmap)", "Point1=655370", "Point2=1966120", link("Bitmap", 35, "Context"))
    for id, name in enumerate(("ExitWindows", "MouseEvent", "KeyEvent", "LedKey", "GHotKey", "Registry",
                               "FSMonitor", "DiskInfo", "AdapterInfo", "ProcessInfo", "MotherBoardInfo", "MemoryInfo",
                               "CDROM", "Desktop", "SCR", "KeyboardLayout", "DefragMemory", "DeviceInfo", "ServiceTools",
                               "DSKSwitch", "TWAIN"), 40):
        add(name, id)
    if multimedia:
        add("WebCam", 70)
    build_and_run(app, work, "devices", scheme, env)
    actual = status.read_text(encoding="utf-8-sig").splitlines()
    assert len(actual) == 7 and int(actual[0]) > 0 and int(actual[1]) > 0, actual
    assert actual[2] == "0" and actual[3] and actual[4:] == ["1", "1", "mail-message"], actual
    pdf_data = pdf.read_bytes()
    assert pdf_data.startswith(b"%PDF") and b"/Subtype /Image" in pdf_data


def exercise_dde(app, work, env):
    scheme = Scheme()
    add, link, hub = scheme.add, scheme.link, scheme.hub
    status = work / "dde.txt"
    add("MainForm", 1)
    add("Timer", 2, "Interval=25", "AutoStop=1", link("onTimer", 3, "doEvent1"))
    hub(3, (20, "doStart"), (21, "doOpenLink"))
    add("Memo", 4, f'FileName="{status.as_posix()}"')
    service = work.name
    add("DDEServer", 20, f'ServiceName="{service}"', "TopicList=#4:test|", link("onGetItem", 22, "doData"))
    add("DDEClient", 21, f'ServiceName="{service}"', 'TopicName="test"', "Point(onError)",
        link("onOpenLink", 21, "doGetItem"), link("Name", 24, "Value"), link("onGetItem", 23, "doEvent1"),
        link("onError", 23, "doEvent1"))
    add("DoData", 22, "Data=String(value-by-dde)", link("onEventData", 20, "doReturnItem"))
    hub(23, (4, "doAdd"), (4, "doSave"), (1, "doClose"))
    add("Memory", 24, "Default=String(item)")
    build_and_run(app, work, "dde", scheme, env)
    expected = "value-by-dde" if os.name == "nt" else "DDE connection failed"
    assert status.read_text(encoding="utf-8-sig").splitlines() == [expected]


def exercise_processes(app, work, env):
    scheme = Scheme()
    add, link, hub = scheme.add, scheme.link, scheme.hub
    status = work / "processes.txt"
    add("MainForm", 1)
    add("Timer", 2, "Interval=25", "AutoStop=1", link("onTimer", 3, "doEvent1"))
    hub(3, (20, "doFindID"), (25, "doDefragMemory"), (25, "doStop"), (26, "doDeviceOnOff"))
    add("Memo", 4, f'FileName="{status.as_posix()}"')
    add("EnumProcess", 20, "TimeScan=55", "Point(SelfID)", "Point(onFind)",
        "Point(doGetPriority)", "Point(onGetPriority)", "Point(doGetMemoryInfo)", "Point(onGetMemoryInfo)",
        "Point(doGetProcessAccount)", "Point(onGetProcessAccount)", "Point(doGetCmdLine)", "Point(onGetCmdLine)",
        "Point(doStartCPUUsage)", "Point(doStopCPUUsage)", "Point(onCPUUsage)", link("ID", 20, "SelfID"),
        link("onFind", 21, "doEvent1"), link("onGetPriority", 4, "doAdd"), link("onGetMemoryInfo", 4, "doAdd"),
        link("onGetProcessAccount", 4, "doAdd"), link("onGetCmdLine", 4, "doAdd"), link("onCPUUsage", 22, "doEvent1"))
    hub(21, (20, "doGetPriority"), (20, "doGetMemoryInfo"), (20, "doGetProcessAccount"), (20, "doGetCmdLine"),
        (20, "doStartCPUUsage"))
    hub(22, (4, "doAdd"), (20, "doStopCPUUsage"), (23, "doData"), (24, "doStart"))
    add("DoData", 23, "Data=Integer(1)", link("onEventData", 24, "doMutex"))
    add("MutexThread", 24, 'PrefixName="hiasm-qt-system-test"', "Delay=1", "FastStop=0",
        "Point(doMutex)", link("onSyncExec", 27, "doData"))
    add("DefragMemory", 25, link("onDefragMemory", 4, "doAdd"))
    add("DeviceInfo", 26, "Point(doDeviceOnOff)", "Point(onDeviceOnOff)", link("onDeviceOnOff", 4, "doAdd"))
    add("DoData", 27, "Data=String(mutex-tick)", link("onEventData", 28, "doEvent1"))
    hub(28, (4, "doAdd"), (4, "doSave"), (1, "doClose"))
    build_and_run(app, work, "processes", scheme, env)
    values = status.read_text(encoding="utf-8-sig").splitlines()
    assert len(values) == 9, values
    assert int(values[0]) >= 0 and int(values[1]) > 0 and values[2] and "processes" in values[3], values
    assert values[4:7] == ["0", "3", "-1"] and 0 <= int(values[7]) <= 100 and values[8] == "mutex-tick", values


def has_7zip(env):
    if env.get("HIASM_7ZIP"):
        return True
    if any(shutil.which(executable, path=env["PATH"]) for executable in ("7zz", "7z")):
        return True
    return os.name == "nt" and any((Path(env.get(key, "C:/Program Files")) / "7-Zip/7z.exe").is_file()
                                    for key in ("ProgramW6432", "ProgramFiles"))


def exercise_zip(app, work, env, private=False, kind="zip"):
    scheme = Scheme()
    add, link, hub = scheme.add, scheme.link, scheme.hub
    stem = f"protected-{kind}" if private else kind
    status = work / f"{stem}.txt"
    original = work / "данные архив.txt"
    original.write_bytes(bytes(range(256)) * 4)
    destination = work / f"out-{stem}"
    archive = work / f"{stem}.{kind}"
    options = ('Password="round-trip-test"',) if private else ('Comment="HiAsm ZIP"',)
    if kind == "7z":
        options += ("SpanSize=92",)
    add("MainForm", 1)
    add("Timer", 2, "Interval=25", "AutoStop=1", link("onTimer", 3, "doEvent1"))
    checks = [(23, "doData"), (20, "doTest"), (24, "doData")] if private else []
    cleanup = [] if private else [(20, "doDelete")]
    hub(3, (20, "doCreate"), (22, "doData"), (20, "doCompress"), *checks, (20, "doTest"), (20, "doExtractAll"),
        *cleanup, (4, "doSave"), (1, "doClose"))
    add("Memo", 4, f'FileName="{status.as_posix()}"')
    add("Zipper", 20, f'ZipFileName="{archive.as_posix()}"', f'BasePath="{destination.as_posix()}"',
        "Method=2", "Point(doTest)", "Point(doExtractAll)", "Point(doDelete)", *options, link("onError", 4, "doAdd"))
    add("DoData", 22, f"Data=String({original.as_posix()})", link("onEventData", 20, "doOrder"))
    if private:
        add("DoData", 23, "Data=String(wrong-password)", link("onEventData", 20, "doPassword"))
        add("DoData", 24, "Data=String(round-trip-test)", link("onEventData", 20, "doPassword"))
    build_and_run(app, work, f"archive-{stem}", scheme, env)
    actual = status.read_text(encoding="utf-8-sig").splitlines()
    assert actual == (["0", "0", "0", "1", "0", "0"] if private else ["0"] * 6), actual
    assert (destination / original.name).read_bytes() == original.read_bytes()
    if kind == "7z":
        assert not archive.exists() and len(list(work.glob(archive.name + ".*"))) > 1
    elif private:
        with zipfile.ZipFile(archive) as result:
            assert result.getinfo(original.name).flag_bits & 1
    else:
        with zipfile.ZipFile(archive) as result:
            assert result.namelist() == [] and result.comment == b"HiAsm ZIP"


def main():
    app = Path(sys.argv[1]).resolve()
    verify_catalog(Path(sys.argv[2]))
    multimedia = sys.argv[3] == "1"
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
    env["PATH"] = str(app.parent) + os.pathsep + env.get("PATH", "")
    with TemporaryDirectory(prefix="hiasm-system-ports-") as name:
        exercise_system(app, Path(name), env)
        exercise_devices(app, Path(name), env, multimedia)
        exercise_processes(app, Path(name), env)
        exercise_dde(app, Path(name), env)
        if has_7zip(env):
            exercise_zip(app, Path(name), env)
            exercise_zip(app, Path(name), env, private=True)
            exercise_zip(app, Path(name), env, private=True, kind="7z")
        else:
            print("Archive scenarios require 7zz or 7z")


if __name__ == "__main__":
    main()
