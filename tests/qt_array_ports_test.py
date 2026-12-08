"""Verify the Arrays palette, runtime data views, file formats and statistics."""
import math
import os
from pathlib import Path
import sqlite3
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

from qt_package_ports_test import Scheme


PALETTE = [
    "*Arrays_Массивы", "IntegerArray", "RealArray", "CharArray", "ArrayEnum", "ArrayRW",
    "*Arrays_Матрицы", "Matrix", "MatrixRW", "*Arrays_Работа с Массивами",
    "ArrayFilterRepeats", "ArrayCountRepeats", "ArraySort", "ArrayFind", "ArraySum", "ArrayMathStat",
]


def verify_catalog(root):
    package = root / "packs/cpp"
    with sqlite3.connect(":memory:") as database:
        database.executescript((package / "elements.sql").read_text(encoding="utf-8-sig"))
        rows = [name for name, in database.execute(
            "SELECT e.name FROM elements e JOIN groups g ON e.tab=g.id WHERE g.name='Arrays' ORDER BY e.pos"
        )]
        assert rows == PALETTE, rows
        assert not database.execute("SELECT 1 FROM planned_elements WHERE group_name='Arrays'").fetchall()
    for folder, suffix in (("conf", ".ini"), ("lang/ru/conf", ".lang"), ("icon", ".ico")):
        files = {path.name for path in (package / folder).iterdir()}
        missing = {name + suffix for name in PALETTE if not name.startswith("*")} - files
        assert not missing, (folder, missing)


def exercise(hiasm, work):
    scheme = Scheme()
    add, link, hub = scheme.add, scheme.link, scheme.hub
    actions, expected = [], []
    log = work / "arrays.log"
    integer_file = work / "целые.bin"
    real_file = work / "вещественные.bin"
    text_file = work / "именованные.txt"
    broken_file = work / "broken.bin"
    legacy_text = work / "legacy.txt"
    broken_file.write_bytes(b"\x01\x00")
    legacy_text.write_bytes("старое=1,25\r\nещё=-2,5\r\n".encode("cp1251"))

    def out(point):
        return link(point, 3, "doAdd")

    def call(target, point, result=(), value=None):
        if value is not None:
            id = 100 + len(actions)
            add("DoData", id, value, link("onEventData", target, point))
            actions.append((id, "doData"))
        else:
            actions.append((target, point))
        expected.extend(result)

    def report(id, point, result):
        probe = 250 + len(actions)
        add("DoData", probe, link("Data", id, point), out("onEventData"))
        call(probe, "doData", (result,))

    def text(data):
        return f"Data=String({data})"

    def path(data):
        return text(data.as_posix())

    add("MainForm", 1)
    add("Timer", 2, "Interval=30", "AutoStop=1", link("onTimer", 4, "doEvent1"))
    add("Memo", 3, f'FileName="{log.as_posix()}"')

    add("IntegerArray", 10, "IntArray=['первый'=3,'второй'=-2,'z'=3]", "UseName=0", "Point(doSort)")
    add("ArrayRW", 11, "Point(Count)", link("Array", 10, "Array"), out("onRead"))
    add("MT_String", 12, 'Delimeter=";"', link("onResult", 11, "doWrite"))
    add("ArrayRW", 13, link("Array", 10, "Array"), link("Index", 14, "Value"), out("onRead"))
    add("Memory", 14, "Default=String(второй)")
    call(11, "doRead", ("-2",), text("второй"))
    call(13, "doRead", ("-2",))
    call(12, "doMT", value=text("второй;7"))
    call(13, "doRead", ("7",))
    report(13, "Item", "7")
    call(11, "doAdd", value="Data=Integer(-4)")
    report(11, "Count", "4")
    call(10, "doSave", value=path(integer_file))
    call(10, "doSort")
    call(11, "doRead", ("-4",), text("первый"))
    call(10, "doLoad", value=path(broken_file))
    call(11, "doRead", ("-4",), text("первый"))
    call(10, "doClear")
    report(10, "Count", "0")
    call(10, "doLoad", value=path(integer_file))
    call(11, "doRead", ("7",), "Data=Integer(1)")
    call(11, "doRead", value=text("несуществующий"))
    add("ArraySum", 15, "ArrayType=1", link("Array", 10, "Array"), out("onSum"))
    call(15, "doSum", ("9",))

    add("RealArray", 16, "RealArray=['дробь'=2.5,'меньше'=1.5,'копия'=2.5,'больше'=3.5]", "UseName=0",
        f'FileName="{real_file.as_posix()}"')
    add("ArrayRW", 17, link("Array", 16, "Array"), out("onRead"))
    call(17, "doRead", ("3.5",), text("больше"))
    call(16, "doSave")
    call(16, "doClear")
    call(16, "doLoad")
    call(17, "doRead", ("2.5",), "Data=Integer(2)")
    add("RealArray", 18, "UseName=0", "FileFormat=1", link("FileName", 19, "Value"))
    add("Memory", 19, f"Default=String({legacy_text.as_posix()})")
    add("ArrayRW", 20, link("Array", 18, "Array"), out("onRead"))
    call(18, "doLoad")
    call(20, "doRead", ("1.25",), text("старое"))
    call(19, "doValue", value=path(text_file))
    call(18, "doSave")
    call(18, "doClear")
    call(18, "doLoad")
    call(20, "doRead", ("-2.5",), text("ещё"))

    add("CharArray", 21, "Point(Count)", out("onGetStr"), link("onLoad", 22, "doData"))
    add("DoData", 22, "Data=String(loaded)", out("onEventData"))
    add("ArrayRW", 23, link("Array", 21, "Array"), out("onRead"))
    add("MT_String", 24, 'Delimeter=";"', link("onResult", 23, "doWrite"))
    call(21, "doLoad", ("loaded",), text("А💡Б"))
    report(21, "Count", "3")
    call(23, "doRead", ("💡",), "Data=Integer(1)")
    call(24, "doMT", value=text("1;Я"))
    call(23, "doAdd", value=text("🌕!"))
    call(21, "doGetStr", ("АЯБ🌕!",))

    add("ArrayEnum", 25, "Type=1", "onBreakEnable=0", "Point(onBreak)",
        link("Array", 21, "Array"), link("onItem", 26, "doEvent1"), link("onBreak", 27, "doData"),
        link("onEndEnum", 28, "doData"))
    hub(26, (3, "doAdd"), (25, "doStop"))
    add("DoData", 27, "Data=String(stopped)", out("onEventData"))
    add("DoData", 28, "Data=String(ended)", out("onEventData"))
    call(25, "doEnum", ("!", "stopped"))
    report(25, "Index", "4")
    report(25, "Item", "!")
    add("ArrayEnum", 29, link("Array", 21, "Array"), out("onItem"), link("onEndEnum", 28, "doData"))
    call(29, "doEnum", ("А", "Я", "Б", "🌕", "!", "ended"))
    report(29, "Index", "5")
    call(21, "doClear")
    report(21, "Count", "0")

    add("ArrayFilterRepeats", 30, "ArrayType=2", link("Array", 16, "Array"),
        out("onFilter"), link("onEndFilter", 28, "doData"))
    add("ArrayRW", 31, link("Array", 30, "ArrayFilter"), "Index=Integer(0)", out("onRead"))
    call(30, "doFilter", ("2.5", "1.5", "3.5", "ended"))
    report(30, "Count", "3")
    call(31, "doWrite", value="Data=Real(10)")
    call(31, "doRead", ("2.5",))

    add("FormatStr", 32, 'Mask="%1 x %2"', out("onFString"))
    add("ArrayCountRepeats", 33, "ArrayType=2", link("Array", 16, "Array"),
        link("onCount", 32, "doString"), link("onEndCount", 28, "doData"))
    add("ArrayRW", 34, link("Array", 33, "ArrayCount"), link("onRead", 32, "doString"))
    add("ArrayEnum", 35, link("Array", 33, "ArrayCount"), link("onItem", 32, "doString"))
    call(33, "doCount", ("2.5 x 2", "1.5 x 1", "3.5 x 1", "ended"))
    report(33, "Count", "3")
    call(34, "doRead", ("2.5 x 2",), "Data=Integer(0)")
    call(35, "doEnum", ("2.5 x 2", "1.5 x 1", "3.5 x 1"))

    add("StrList", 36, "Strings=#1:B|5:alpha|4:Beta|")
    add("ArraySort", 37, "Point(doCaseSensitive)", link("Array", 36, "Array"), link("onEndSort", 28, "doData"))
    add("ArrayEnum", 38, link("Array", 37, "ArraySort"), out("onItem"))
    call(37, "doSort", ("ended",))
    call(38, "doEnum", ("alpha", "B", "Beta"))
    call(37, "doCaseSensitive", value="Data=Integer(1)")
    call(37, "doSort", ("ended",))
    call(38, "doEnum", ("B", "Beta", "alpha"))
    report(37, "Count", "3")

    add("ArrayFind", 39, "Point(doPartial)", "Point(doCaseSensitive)", "Value=String(ETA)",
        link("Array", 36, "Array"), out("onFind"))
    call(39, "doFind", ("-1",))
    call(39, "doPartial", value="Data=Integer(1)")
    call(39, "doFind", ("2",))
    report(39, "ItemIdx", "2")
    call(39, "doCaseSensitive", value="Data=Integer(1)")
    call(39, "doFind", ("-1",))
    add("ArrayFind", 40, "ArrayType=2", link("Array", 16, "Array"), out("onFind"))
    add("MT_String", 41, 'Delimeter=";"', link("onResult", 40, "doFind"))
    call(41, "doMT", ("2",), text("1;2.5"))

    add("ArraySum", 42, "Point(doDelimiter)", link("Array", 36, "Array"), out("onSum"))
    call(42, "doDelimiter", value=text(" / "))
    call(42, "doSum", ("B / alpha / Beta",))
    report(42, "Sum", "B / alpha / Beta")
    add("ArraySum", 43, "ArrayType=2", link("Array", 16, "Array"), out("onSum"))
    call(43, "doSum", ("10",))

    add("IntegerArray", 44, "IntArray=['one'=1,'two'=2,'three'=3,'four'=4]")
    for mode, value in enumerate((2.5, 5 / 3, 0.0, -2.0775, math.sqrt(5 / 3), 1.0, 2.5, 1.75)):
        ident = 45 + mode
        add("ArrayMathStat", ident, f"FunctionMathStat={mode}", link("Array", 44, "Array"), out("onResult"))
        call(ident, "doFunction", (value,), "Data=Real(0.25)" if mode == 7 else None)
        if mode == 7:
            report(ident, "Result", value)
            call(ident, "doFunction", (3.25,), "Data=Real(0.75)")

    add("Matrix", 54, "Col=2", "Row=2", "Point(CountCol)", "Point(CountRow)", "Point(Size)", link("Size", 55, "Value"))
    add("Memory", 55, f"Default=Integer({3 * 65536 + 3})")
    add("MatrixRW", 56, "Point(doClear)", "Point(doSize)", "Point(CountCol)", "Point(CountRow)",
        link("Matrix", 54, "Matrix"), link("onRead", 57, "doString"))
    add("FormatStr", 57, 'Mask="cell=%1"', "DataCount=1", out("onFString"))
    add("MT_String", 58, 'Delimeter=";"', link("onResult", 56, "doWrite"))
    add("MT_String", 59, 'Delimeter=";"', link("onResult", 56, "doRead"))
    call(58, "doMT", value=text("42;1;0"))
    call(59, "doMT", ("cell=42",), text("1;0"))
    call(54, "doSize")
    report(54, "CountCol", "3")
    report(54, "CountRow", "3")
    call(59, "doMT", ("cell=42",), text("1;0"))
    call(56, "doClear")
    call(59, "doMT", ("cell=0",), text("1;0"))
    call(56, "doSize", value=f"Data=Integer({2 * 65536 + 1})")
    report(56, "CountCol", "1")
    report(56, "CountRow", "2")
    call(59, "doMT", ("cell=",), text("1;0"))

    for mode, value, display in ((1, "Real(-3.125)", "-3.125"), (2, "String(ячейка)", "ячейка")):
        matrix, rw = 58 + mode * 2, 59 + mode * 2
        add("Matrix", matrix, f"MatrixType={mode}", "Col=1", "Row=1")
        add("MatrixRW", rw, f"Value={value}", link("Matrix", matrix, "Matrix"), out("onRead"))
        call(rw, "doWrite")
        call(rw, "doRead", (display,))

    actions.extend(((3, "doSave"), (1, "doClose")))
    for offset in range(0, len(actions), 24):
        current = 4 + offset // 24
        chunk = actions[offset:offset + 24]
        if offset + 24 < len(actions):
            chunk.append((current + 1, "doEvent1"))
        hub(current, *chunk)

    design = work / "arrays.sha"
    binary = work / ("arrays.exe" if os.name == "nt" else "arrays")
    design.write_text(scheme.text(), encoding="utf-8")
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
    result = subprocess.run([hiasm, "--build", design, binary], env=env, capture_output=True, timeout=180)
    assert result.returncode == 0, (result.returncode, (result.stdout + result.stderr).decode("utf-8", "replace"))
    subprocess.run([binary], env=env, check=True, timeout=20)
    lines = log.read_text(encoding="utf-8-sig").splitlines()
    assert len(lines) == len(expected), (lines, expected)
    for i, (actual, value) in enumerate(zip(lines, expected)):
        if isinstance(value, float):
            assert math.isclose(float(actual), value, abs_tol=1e-12), (i, actual, value)
        else:
            assert actual == value, (i, actual, value)
    assert integer_file.read_bytes() == struct.pack("<4i", 3, 7, 3, -4)
    assert real_file.read_bytes() == struct.pack("<4d", 2.5, 1.5, 2.5, 3.5)
    assert text_file.read_text(encoding="utf-8").splitlines() == ["старое=1.25", "ещё=-2.5"]


if __name__ == "__main__":
    verify_catalog(Path(sys.argv[2]))
    with TemporaryDirectory(prefix="hiasm-arrays-") as directory:
        exercise(Path(sys.argv[1]), Path(directory))
