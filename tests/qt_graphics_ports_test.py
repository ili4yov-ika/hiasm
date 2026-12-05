"""Verify the Graphics palette and a native raster pipeline through HiAsm."""
import os
from pathlib import Path
import sqlite3
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory


SUBGROUPS = (
    "Рисование", "Картинки с прозрачностью", "Картинка", "Фильтры", "Цвет", "Шрифт",
    "ActionSkin", "Печать документов", "Трансформация",
)


def bitmap(path):
    data = path.read_bytes()
    assert data.startswith(b"BM"), path
    offset = struct.unpack_from("<I", data, 10)[0]
    width, height, _, bits = struct.unpack_from("<iiHH", data, 18)
    assert bits in (24, 32)
    stride = (width * (bits // 8) + 3) & ~3

    def color(x, y):
        row = abs(height) - 1 - y if height > 0 else y
        at = offset + stride * row + x * (bits // 8)
        return tuple(reversed(data[at:at + 3]))

    return (width, abs(height)), color


def main():
    app, root = map(Path, sys.argv[1:])
    pack = root / "packs/cpp"
    with sqlite3.connect(":memory:") as catalog:
        catalog.executescript((pack / "elements.sql").read_text(encoding="utf-8-sig"))
        elements = catalog.execute("SELECT name,info FROM elements WHERE tab=4 ORDER BY pos,id").fetchall()
        assert tuple(label for name, label in elements if name.startswith("*")) == SUBGROUPS
        names = [name for name, _ in elements if not name.startswith("*")]
        assert len(names) == len(set(names)) == 77
        assert not catalog.execute("SELECT 1 FROM planned_elements WHERE group_name='Graphics'").fetchall()
        for name in names:
            assert (pack / "conf" / f"{name}.ini").is_file(), name
            assert (pack / "lang/ru/conf" / f"{name}.lang").is_file(), name
            assert (pack / "icon" / f"{name}.ico").is_file(), name

    env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
    env["PATH"] = str(app.parent) + os.pathsep + env.get("PATH", "")

    def run(*command):
        result = subprocess.run(command, env=env, capture_output=True, timeout=120)
        if result.returncode:
            output = (result.stdout + result.stderr).decode("utf-8", "replace")
            raise RuntimeError(f"{command}: exit code {result.returncode}\n{output}")

    with TemporaryDirectory(prefix="hiasm-graphics-") as temp:
        work = Path(temp)
        scheme = work / "graphics.sha"
        program = work / ("graphics.exe" if os.name == "nt" else "graphics")
        rendered = work / "rendered.bmp"
        filtered = work / "filtered.bmp"
        resized = work / "resized.bmp"
        png_file = work / "image.png"
        restored = work / "restored.bmp"
        source = ["Make(cpp)"]
        tested = set()

        def link(source, target, point):
            return f"link({source},{target}:{point},[])"

        def add(kind, id, *fields, x=30, y=40):
            tested.add(kind)
            source.extend([f"Add({kind},{id},{x},{y})", "{", *(" " + f for f in fields), "}"])

        add("MainForm", 1, link("onCreate", 2, "doEvent1"))
        actions = [(30,"doRGB"), (4,"doDraw"), (5,"doDraw"), (25,"doData"), (8,"doDraw"), (7,"doSave"),
                   (14,"doNegative"), (15,"doSave"), (16,"doResize"), (17,"doSave"), (27,"doSave"),
                   (28,"doLoad"), (29,"doSave"), (1,"doClose")]
        add("Hub", 2, f"OutCount={len(actions)}",
            *(link(f"onEvent{i}", n, p) for i, (n, p) in enumerate(actions, 1)))
        add("Bitmap", 3, "HWidth=40", "HHeight=30", "FillColor=#FFFFFF")
        add("Img_Rectangle", 4, "Point1=65537", "Point2=524300", "Style=1", "Point(BgColor)",
            link("Bitmap", 3, "Bitmap"), link("BgColor", 30, "Color"))
        add("Img_Point", 5, "Color=#0000FF", "X=15", "Y=4", "Point(Transform)", link("Bitmap", 3, "Bitmap"),
            link("Transform", 6, "Transform"))
        add("Img_UseOffset", 6, "X=3", "Y=1")
        add("PictureStream", 7, f'FileName="{rendered.as_posix()}"', link("Bitmap", 3, "Bitmap"))
        add("DocumentTemplate", 8, 'Name="Page"', link("Bitmap", 3, "Bitmap"))
        source.append("BEGIN_SDK")
        add("Print_Shape", 9, 'Name="Green"', "X=2", "Y=15", "Width=10", "Height=8",
            "BackColor=#00FF00", "Shadow=1")
        add("Print_Text", 10, "X=1", "Y=40", 'Text="Heading"')
        add("Print_Table", 11, "X=1", "Y=40", "Columns=#4:Name|")
        add("Print_Image", 23, "X=1", "Y=40")
        add("Print_GradientRect", 24, "X=1", "Y=40")
        source.append("END_SDK")
        add("PC_Position", 12, 'Document="Page"', 'ItemName="Green"')
        add("DoData", 25, "Data=String(4;18)", link("onEventData", 26, "doMTString"))
        add("MT_String", 26, 'Delimeter=";"', link("onResult", 12, "doPosition"))
        add("Negative", 14, "Point(Result)", link("Bitmap", 3, "Bitmap"))
        add("PictureStream", 15, f'FileName="{filtered.as_posix()}"', link("Bitmap", 14, "Result"))
        add("Resize", 16, "Width=20", "Height=15", "Point(Result)", link("Bitmap", 14, "Result"),
            link("onResult", 27, "doLoadFromBitmap"))
        add("PictureStream", 17, f'FileName="{resized.as_posix()}"', link("Bitmap", 16, "Result"))
        add("PNG", 27, f'FileName="{png_file.as_posix()}"', "Point(doLoadFromBitmap)")
        add("Img_Loader", 28, f'FileName="{png_file.as_posix()}"')
        add("PictureStream", 29, f'FileName="{restored.as_posix()}"', link("Bitmap", 28, "Bitmap"))
        add("RGB", 30, "R=255", link("onRGB", 31, "doGetRGB"))
        add("ToRGB", 31)
        add("ActionSkin", 20, "Left=160", "Top=80")
        source.append("BEGIN_SDK")
        add("AS_Control", 21, 'Name="Area"', "Type=2", x=8, y=8)
        source.append("END_SDK")
        add("AS_DrawRect", 22, 'Name="Area"', link("ASHandle", 20, "ASHandle"))
        for id, name in enumerate((n for n in names if n not in tested), 100):
            add(name, id)
        scheme.write_text("\n".join(source) + "\n", encoding="utf-8")
        run(app, "--build", scheme, program)
        run(program)
        size, pixel = bitmap(rendered)
        assert size == (40, 30)
        assert pixel(4, 4) == (255, 0, 0), pixel(4, 4)
        assert pixel(18, 5) == (0, 0, 255), pixel(18, 5)
        assert pixel(2, 15) == (255, 255, 255) and pixel(8, 20) == (0, 255, 0)
        size, pixel = bitmap(filtered)
        assert size == (40, 30) and pixel(4, 4) == (0, 255, 255)
        assert bitmap(resized)[0] == (20, 15)
        assert png_file.read_bytes().startswith(b"\x89PNG\r\n\x1a\n")
        assert bitmap(restored)[0] == (20, 15)


if __name__ == "__main__":
    main()
