"""Verify the Windows palette and exercise window ports in a generated Qt form."""

import os
from pathlib import Path
import sqlite3
import subprocess
import sys
from tempfile import TemporaryDirectory


OPERATIONS = (
    "WinTools WinEnum WinInfo MoveWindow ScreenShort SizeWindow PosWindow SendMessage "
    "FindWindow SysMenu SetParent WindowAnimation"
).split()

REGIONS = (
    "RGN_Rect RGN_RoundRect RGN_Elliptic RGN_Combine RGN_Offset RGN_Rotate RGN_Transform "
    "RGN_GetData RGN_File RGN_SetToWindow RGN_PointXY RGN_InRect RGN_Convertor"
).split()


def main():
    app, root = map(Path, sys.argv[1:])
    pack = root / "packs/cpp"
    with sqlite3.connect(":memory:") as catalog:
        catalog.executescript((pack / "elements.sql").read_text(encoding="utf-8-sig"))
        rows = catalog.execute(
            "SELECT e.name,e.info FROM elements e JOIN groups g ON e.tab=g.id WHERE g.name='Windows' ORDER BY e.pos"
        ).fetchall()
        assert [name for name, _ in rows if not name.startswith("*")] == OPERATIONS + REGIONS
        assert [caption for name, caption in rows if name.startswith("*")] == [
            "Регионы Создание", "Регионы Изменение", "Регионы Данные", "Регионы Операции",
        ]
        planned = {name for name, in catalog.execute("SELECT name FROM planned_elements")}
        for name in OPERATIONS + REGIONS:
            assert name not in planned
            assert (pack / "conf" / f"{name}.ini").is_file()
            assert (pack / "lang/ru/conf" / f"{name}.lang").is_file()
            assert (pack / "icon" / f"{name}.ico").is_file()

    env = dict(os.environ, QT_QPA_PLATFORM=os.environ.get("HIASM_WINDOW_TEST_PLATFORM", "offscreen"))
    env["PATH"] = str(app.parent) + os.pathsep + env.get("PATH", "")

    def run(*command):
        result = subprocess.run(command, env=env, capture_output=True, timeout=120)
        if result.returncode:
            output = (result.stdout + result.stderr).decode("utf-8", "replace")
            raise RuntimeError(f"{command}: exit code {result.returncode}\n{output}")

    with TemporaryDirectory(prefix="hiasm-window-ports-") as temp:
        work = Path(temp)
        scheme = work / "windows.sha"
        program = work / ("windows.exe" if os.name == "nt" else "windows")
        status = work / "status.txt"
        saved = work / "saved.rgn"
        nodes = ["Make(cpp)"]
        title = f"Окно {work.name}"

        def link(source, target, point):
            return f"link({source},{target}:{point},[])"

        def add(kind, id, *fields):
            nodes.extend([f"Add({kind},{id},{20 + id * 45},30)", "{", *(" " + item for item in fields), "}"])

        def hub(id, *endpoints):
            add("Hub", id, f"OutCount={len(endpoints)}",
                *(link(f"onEvent{i}", target, point) for i, (target, point) in enumerate(endpoints, 1)))

        def log(id, source, point):
            add("DoData", id, link("Data", source, point), link("onEventData", 20, "doAdd"))

        handle = link("Handle", 1, "Handle")
        add("MainForm", 1, "BorderStyle=0", "Width=140", "Height=90", "Point(Handle)")
        add("Timer", 2, "Interval=25", "AutoStop=1", link("onTimer", 3, "doEvent1"))
        hub(3, (21, "doData"), (5, "doFind"), (6, "doFind"), (8, "doWidth"), (8, "doHeight"), (9, "doLeft"),
            (9, "doTop"), (10, "doEnum"), (11, "doHideMaximizeButton"), (12, "doSendMessage"), (13, "doCapture"),
            (14, "doSetParent"), (15, "doMove"), (22, "doData"), (23, "doData"), (24, "doData"),
            (25, "doData"), (29, "doEvent1"), (16, "doAnimate"))
        add("WinTools", 4, "Point(doCaption)", handle)
        add("FindWindow", 5, "SkipParam=2", f'Caption="{title}"', link("onFind", 7, "doWinInfo"))
        add("WinEnum", 6, link("Caption", 4, "CaptionText"), link("onFindWindow", 20, "doAdd"))
        add("WinInfo", 7, "Point(IsWindow)", link("Handle", 5, "Handle"), link("onWinInfo", 26, "doData"))
        add("SizeWindow", 8, "Width=164", "Height=108", handle)
        add("PosWindow", 9, "Left=83", "Top=79", handle)
        add("WinEnum", 10, link("onFindWindow", 10, "doStop"), link("onEndEnum", 28, "doData"))
        add("SysMenu", 11, handle)
        add("SendMessage", 12, handle, link("onSend", 20, "doAdd"))
        add("ScreenShort", 13, handle, link("onCapture", 19, "doLoad"))
        add("SetParent", 14, "Point(onError)", link("onError", 27, "doData"))
        add("MoveWindow", 15)
        add("WindowAnimation", 16, "Speed=255", "Step=25", handle, link("onEndAnimation", 17, "doEvent1"))
        hub(17, (20, "doAdd"), (20, "doSave"), (1, "doClose"))
        add("Image", 19)
        add("Memo", 20, f'FileName="{status.as_posix()}"')
        add("DoData", 21, f"Data=String({title})", link("onEventData", 4, "doCaption"))
        log(22, 8, "CurrentWidth")
        log(23, 8, "CurrentHeight")
        log(24, 9, "CurrentLeft")
        log(25, 19, "ImageWidth")
        log(26, 7, "IsWindow")
        add("DoData", 27, "Data=String(parent-error)", link("onEventData", 20, "doAdd"))
        add("DoData", 28, "Data=String(enumerated)", link("onEventData", 20, "doAdd"))
        hub(29, (30, "doCreateRect"), (31, "doCreateRect"), (32, "doCreateElliptic"), (33, "doCombine"),
            (34, "doOffset"), (35, "doRotate"), (36, "doTransform"), (37, "doSave"), (37, "doLoad"),
            (38, "doConvert"), (42, "doCheck"), (43, "doCheck"), (44, "doSetRegion"), (44, "doReset"),
            (45, "doCapture"), (47, "doData"), (48, "doData"))
        add("RGN_Rect", 30, f"Point2={24 * 65536 + 32}")
        add("RGN_RoundRect", 31, f"Point2={20 * 65536 + 28}", "rX=8", "rY=6")
        add("RGN_Elliptic", 32, f"Point1={4 * 65536 + 8}", f"Point2={12 * 65536 + 16}")
        add("RGN_Combine", 33, "Mode=3", link("Region1", 30, "Result"), link("Region2", 32, "Result"))
        add("RGN_Offset", 34, "X=2", "Y=3", link("Region", 33, "Result"))
        add("RGN_Rotate", 35, link("Region", 34, "Result"))
        add("RGN_Transform", 36, link("Region", 35, "Result"))
        add("RGN_File", 37, f'FileName="{saved.as_posix()}"', link("Region", 36, "Result"))
        add("RGN_Convertor", 38, link("Data", 37, "Result"), link("onResult", 39, "doConvert1"))
        add("RGN_Convertor", 39, "Mode=1", link("onResult", 40, "doGetData"))
        add("RGN_GetData", 40, link("onGetData", 41, "doData"))
        log(41, 40, "Width")
        add("RGN_PointXY", 42, "X=3", "Y=4", "Point(onCheck)", link("Region", 37, "Result"),
            link("onCheck", 20, "doAdd"))
        add("RGN_InRect", 43, f"Point1={5 * 65536 + 2}", f"Point2={6 * 65536 + 4}", "Point(onCheck)",
            link("Region", 37, "Result"), link("onCheck", 20, "doAdd"))
        add("RGN_SetToWindow", 44, handle, link("Region", 37, "Result"))
        add("ScreenShort", 45, "UseRegion=1", "Point(Region)", handle, link("Region", 37, "Result"),
            link("onCapture", 46, "doLoad"))
        add("Image", 46)
        log(47, 46, "ImageWidth")
        log(48, 34, "Left")
        scheme.write_text("\n".join(nodes) + "\n", encoding="utf-8")
        run(app, "--build", scheme, program)
        run(program)
        lines = status.read_text(encoding="utf-8").splitlines()
        assert lines == ["1", title, "enumerated", "0", "parent-error", "164", "108", "83", "164",
                         "32", "1", "1", "32", "0", "0"], lines
        assert saved.read_bytes().startswith(b"\x20\x00\x00\x00\x01\x00\x00\x00")


if __name__ == "__main__":
    main()
