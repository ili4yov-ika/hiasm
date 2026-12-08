"""Verify the Windows palette and exercise window ports in a generated Qt form."""

import os
from pathlib import Path
import sqlite3
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
from zlib import compress


OPERATIONS = (
    "WinTools WinEnum WinInfo MoveWindow ScreenShort SizeWindow PosWindow SendMessage "
    "FindWindow SysMenu SetParent WindowAnimation"
).split()

REGIONS = (
    "RGN_Rect RGN_RoundRect RGN_Elliptic RGN_OutlinePicture RGN_Text RGN_Script RGN_Path RGN_Form "
    "RGN_Combine RGN_MultiCombine RGN_Offset RGN_Rotate RGN_Transform RGN_Array RGN_GetData RGN_File "
    "RGN_SetToWindow RGN_Draw RGN_PointXY RGN_Collision RGN_InRect RGN_Convertor"
).split()

def bitmap_pixels(path):
    data = path.read_bytes()
    offset = struct.unpack_from("<I", data, 10)[0]
    width, signed_height, _, bits = struct.unpack_from("<iiHH", data, 18)
    height = abs(signed_height)
    assert data.startswith(b"BM") and bits in (24, 32)
    stride = (width * (bits // 8) + 3) & ~3

    def pixel(x, y):
        row = height - 1 - y if signed_height > 0 else y
        start = offset + stride * row + x * (bits // 8)
        return tuple(reversed(data[start:start + 3]))

    return (width, height), pixel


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
        assert not catalog.execute("SELECT name FROM planned_elements WHERE group_name='Windows'").fetchall()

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

        nodes = ["Make(cpp)"]
        log_file = work / "regions.txt"
        regions_file = work / "array.rgn"
        painted_file = work / "draw.bmp"
        window_file = work / "window.bmp"
        pixels = (b"\xff\xff\xff" * 4 + b"\0\0\xff" * 2 + b"\xff\xff\xff" * 2 +
                  b"\xff\xff\xff" * 4)
        bitmap = (struct.pack("<2sIHHI", b"BM", 54 + len(pixels), 0, 0, 54)
                  + struct.pack("<IiiHHIIiiII", 40, 4, 3, 1, 24, 0, len(pixels), 0, 0, 0, 0) + pixels)
        encoded = f"[ZIP{struct.pack('<I', len(bitmap)).hex()}{compress(bitmap).hex()}]"
        commands = ("rect(10,10,20,20)", "ellipse(25,4,33,12)", "round(36,4,44,12,4,4)",
                    "poly(35,15,45,15,40,25)", "poly(1,2,broken)")
        script = "#" + "".join(f"{len(command)}:{command}|" for command in commands)

        add("MainForm", 1, 'Name="RegionSource"', "Width=240", "Height=160", "BorderStyle=0", "Point(Handle)")
        add("Timer", 2, "Interval=20", "AutoStop=1", link("onTimer", 3, "doEvent1"))
        hub(3, (5, "doCreateRgn"), (6, "doOutlinePicture"), (7, "doCreateRegion"), (8, "doCreateRegion"),
            (9, "doCreateRgn"), (10, "doCombine"), (11, "doData"), (11, "doData"), (12, "doData"),
            (13, "doSave"), (13, "doClear"), (13, "doLoad"), (14, "doRead"), (15, "doEnum"),
            (16, "doCollision"), (17, "doDraw"), (17, "doInvert"), (18, "doSave"), (19, "doGetData"),
            (26, "doCheck"), (27, "doCheck"), (28, "doCheck"), (29, "doCheck"), (30, "doCheck"),
            (31, "doData"), (32, "doData"), (33, "doDraw"), (34, "doCapture"), (35, "doSave"), (36, "doWrite"),
            (37, "doEnum"), (20, "doSave"), (1, "doClose"))
        add("RGN_Script", 5, f"Script={script}")
        add("RGN_OutlinePicture", 6, f"Picture={encoded}")
        add("RGN_Text", 7, 'Str="Qt 6"', "Font=[Arial,16,1,0,1]")
        add("RGN_Path", 8, link("onStartCreate", 21, "doDraw"))
        add("RGN_Form", 9, 'ControlManager="RegionSource"', "ApplyNow=1", "Point(Result)")
        add("RGN_MultiCombine", 10, "Mode=1", "Count=3", link("Region1", 5, "Result"),
            link("Region2", 6, "Result"), link("Region3", 8, "Result"))
        add("DoData", 11, link("Data", 5, "Result"), link("onEventData", 13, "doAdd"))
        add("DoData", 12, link("Data", 8, "Result"), link("onEventData", 13, "doAdd"))
        add("RGN_Array", 13, f'FileName="{regions_file.as_posix()}"')
        add("ArrayRW", 14, link("Array", 13, "Array"))
        add("RGN_Collision", 15, "FindStop=1", link("Region1", 5, "Result"),
            link("Region2", 14, "Item"), link("Array", 13, "Array"), link("onTrue", 20, "doAdd"))
        add("RGN_Collision", 16, "Point(onCollision)", link("Region1", 5, "Result"),
            link("Region2", 8, "Result"), link("onCollision", 20, "doAdd"))
        add("RGN_Draw", 17, "Color=#FF0000", "Point(doInvert)", link("Bitmap", 25, "Bitmap"),
            link("Region", 5, "Result"))
        add("PictureStream", 18, f'FileName="{painted_file.as_posix()}"', link("Bitmap", 25, "Bitmap"))
        add("RGN_GetData", 19, "Point(Count)", link("Region", 7, "Result"))
        add("Memo", 20, "Visible=1", f'FileName="{log_file.as_posix()}"')
        add("Img_Ellipse", 21, "DrawSource=2", f"Point1={5 * 65536 + 60}", f"Point2={19 * 65536 + 76}",
            link("onDraw", 22, "doDraw"))
        add("Img_Rectangle", 22, "DrawSource=2", f"Point1={25 * 65536 + 80}", f"Point2={34 * 65536 + 90}")
        add("Label", 23, "Left=100", "Top=65", "Width=45", "Height=20", 'Caption="Visible"')
        add("Label", 24, "Left=155", "Top=96", "Width=70", "Height=20", "Visible=1")
        add("Bitmap", 25, "HWidth=100", "HHeight=60", "FillColor=#FFFFFF")

        for id, source, x, y in ((26, 10, 0, 1), (27, 10, 83, 28), (28, 10, 65, 12),
                                 (29, 9, 110, 70), (30, 9, 160, 100)):
            add("RGN_PointXY", id, f"X={x}", f"Y={y}", "Point(onCheck)", link("Region", source, "Result"),
                link("onCheck", 20, "doAdd"))
        log(31, 19, "Count")
        log(32, 13, "Count")
        add("RGN_Draw", 33, "DrawSource=1", "Color=#00FF00", "Outline=0", link("Bitmap", 1, "Handle"),
            link("Region", 5, "Result"))
        add("ScreenShort", 34, handle, link("onCapture", 38, "doLoad"))
        add("PictureStream", 35, f'FileName="{window_file.as_posix()}"', link("Bitmap", 38, "Bitmap"))
        add("ArrayRW", 36, "Index=Integer(2)", link("Array", 13, "Array"), link("Value", 6, "Result"))
        add("RGN_Collision", 37, link("Region1", 6, "Result"), link("Array", 13, "Array"), link("onTrue", 20, "doAdd"))
        add("Bitmap", 38)
        scheme.write_text("\n".join(nodes) + "\n", encoding="utf-8")
        run(app, "--build", scheme, program)
        run(program)
        lines = log_file.read_text(encoding="utf-8").splitlines()
        assert lines[:7] == ["1", "0", "1", "1", "1", "1", "0"], lines
        assert len(lines) == 10 and int(lines[7]) > 0 and lines[8:] == ["3", "2"], lines
        dimensions, pixel = bitmap_pixels(painted_file)
        assert dimensions == (100, 60) and pixel(12, 12) == (0, 255, 255) and pixel(0, 0) == (255, 255, 255)
        (width, height), window_pixel = bitmap_pixels(window_file)
        assert window_pixel(12 * width // 240, 12 * height // 160) == (0, 255, 0)
        stored = regions_file.read_bytes()
        assert 32 <= struct.unpack_from("<I", stored)[0] <= len(stored) - 4
        assert stored[4:12] == b"\x20\x00\x00\x00\x01\x00\x00\x00"


if __name__ == "__main__":
    main()
