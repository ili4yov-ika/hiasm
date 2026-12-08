"""Verify the Delphi Logic palette through the Qt scheme compiler and runtime."""
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
from tempfile import TemporaryDirectory

from qt_package_ports_test import Scheme


PALETTE = ("Math CounterEx Random MathParse If_else Between For Repeat IntToBits BitsToInt FastMathParse").split()


def verify_catalog(root):
    package = root / "packs/cpp"
    with sqlite3.connect(":memory:") as database:
        database.executescript((package / "elements.sql").read_text(encoding="utf-8-sig"))
        rows = [name for name, in database.execute(
            "SELECT e.name FROM elements e JOIN groups g ON e.tab=g.id WHERE g.name='Logical' ORDER BY e.pos"
        )]
        assert rows == PALETTE, rows
        assert not database.execute("SELECT 1 FROM planned_elements WHERE group_name='Logical'").fetchall()
    for directory, extension in (("conf", ".ini"), ("lang/ru/conf", ".lang"), ("icon", ".ico")):
        files = {item.name for item in (package / directory).iterdir()}
        assert {name + extension for name in PALETTE}.issubset(files), directory


def exercise(hiasm, work):
    scheme = Scheme()
    add, link, hub = scheme.add, scheme.link, scheme.hub
    commands, golden = [], []
    log = work / "logical.log"

    def out(point):
        return link(point, 3, "doAdd")

    def call(target, point, expected=(), value=None):
        if value is not None:
            id = 100 + len(commands)
            add("DoData", id, value, link("onEventData", target, point))
            commands.append((id, "doData"))
        else:
            commands.append((target, point))
        golden.extend(expected)

    def report(target, point, expected):
        reader = 200 + len(commands)
        add("DoData", reader, link("Data", target, point), out("onEventData"))
        call(reader, "doData", (expected,))

    add("MainForm", 1)
    add("Timer", 2, "Interval=30", "AutoStop=1", link("onTimer", 4, "doEvent1"))
    add("Memo", 3, f'FileName="{log.as_posix()}"')

    add("Math", 10, "OpType=3", "ResultType=0", "Default=9", "Point(doDefault)", out("onResult"),
        link("onError", 11, "doData"))
    add("DoData", 11, "Data=String(math error)", out("onEventData"))
    add("MT_String", 12, 'Delimeter=";"', link("onResult", 10, "doOperation"))
    report(10, "Result", "9")
    call(12, "doMT", ("2",), "Data=String(5;2)")
    report(10, "Result", "2")
    call(12, "doMT", ("math error",), "Data=String(5;0)")
    call(10, "doDefault", value="Data=Integer(27)")
    report(10, "Result", "27")
    add("Math", 13, "OpType=13", "Op1=90", "Point(doAngleMode)", out("onResult"))
    call(13, "doAngleMode", value="Data=Integer(1)")
    call(13, "doOperation", ("1",))

    add("CounterEx", 14, "Default=4", "Min=3", "Max=5", "Point(doPrev)", "Point(doReset)",
        "Point(doValue)", "Point(doMin)", "Point(doMax)", "Point(doStep)", "Point(doDirect)",
        "Point(onSet)", "Point(onThroughMax)", "Point(onThroughMin)", "Point(Min)", "Point(Max)", "Point(Direct)",
        out("onNext"), out("onSet"), link("onThroughMax", 15, "doData"), link("onThroughMin", 16, "doData"))
    add("DoData", 15, "Data=String(max)", out("onEventData"))
    add("DoData", 16, "Data=String(min)", out("onEventData"))
    report(14, "Count", "4")
    call(14, "doNext", ("5",))
    call(14, "doNext", ("max", "3"))
    call(14, "doPrev", ("min", "5"))
    call(14, "doMin", value="Data=Integer(1)")
    call(14, "doMax", value="Data=Integer(6)")
    call(14, "doStep", value="Data=Integer(2)")
    call(14, "doDirect", value="Data=Integer(1)")
    report(14, "Direct", "1")
    report(14, "Min", "1")
    report(14, "Max", "6")
    call(14, "doReset", ("6",))
    call(14, "doNext", ("4",))
    call(14, "doValue", ("2",), "Data=Integer(2)")
    call(14, "doNext", ("min", "6"))

    add("If_else", 17, "Type=1", out("onFalse"), link("onTrue", 18, "doString"))
    add("FormatStr", 18, 'Mask="%1 < %2"', out("onFString"))
    add("MT_String", 19, 'Delimeter=";"', link("onResult", 17, "doCompare"))
    call(19, "doMT", ("2 < 10",), "Data=String(2;10)")
    call(19, "doMT", ("20",), "Data=String(20;10)")
    add("Between", 20, "InBorders=1", "Left=Integer(2)", "Right=Integer(10)", out("onTrue"),
        link("onFalse", 21, "doData"))
    add("DoData", 21, "Data=String(outside)", out("onEventData"))
    call(20, "doBetween", ("outside",), "Data=Integer(2)")
    call(20, "doBetween", ("10",), "Data=Integer(10)")

    add("For", 22, "Start=99", "End=100", "IncludeEnd=1", "InData=0", "Point(doStep)", out("onEvent"), out("onStop"))
    add("MT_String", 23, 'Delimeter=";"', link("onResult", 22, "doFor"))
    call(22, "doStep", value="Data=Integer(-2)")
    call(23, "doMT", ("6", "4", "2"), "Data=String(6;2)")
    report(22, "Position", "2")
    add("For", 24, "Start=1", "End=99", "onBreakEnable=0", "Point(onBreak)",
        link("onEvent", 25, "doEvent1"), link("onBreak", 26, "doData"))
    hub(25, (3, "doAdd"), (24, "doStop"))
    add("DoData", 26, "Data=String(break)", out("onEventData"))
    call(24, "doFor", ("1", "break"))

    add("Repeat", 27, "Check=1", "Op1=Integer(1)", "Op2=Integer(1)", link("onRepeat", 28, "doData"))
    add("DoData", 28, "Data=String(until)", out("onEventData"))
    call(27, "doRepeat", ("until",))
    add("Repeat", 29, "Check=0", "Type=1", "Op2=Integer(3)", link("Op1", 30, "Count"),
        link("onRepeat", 30, "doNext"))
    add("CounterEx", 30, out("onNext"))
    call(29, "doRepeat", ("1", "2", "3"))
    add("Repeat", 51, "Op1=Integer(1)", "Op2=Integer(1)", link("onRepeat", 52, "doEvent1"))
    hub(52, (28, "doData"), (51, "doStop"))
    call(51, "doRepeat", ("until",))

    add("BitsToInt", 31, "Count=4", out("onNumber"))
    add("MT_String", 32, 'Delimeter=";"', link("onResult", 31, "doNumber"))
    call(32, "doMT", ("13",), "Data=String(2;0;-3;1)")
    add("IntToBits", 33, "Count=33", "Data_0=String(zero)", "Data_1=String(one)",
        "Point(doStop)", out("onBit1"), link("onBit32", 34, "doEvent1"), out("onBit33"))
    hub(34, (3, "doAdd"), (33, "doStop"))
    call(33, "doBits", ("one", "one"), "Data=Integer(-1)")
    call(33, "doBitsRev", ("zero", "one"), "Data=Integer(-1)")
    add("Memory", 35, "Default=Integer(2)")
    add("BitsToInt", 36, "Count=32", link("Bit32", 35, "Value"))
    add("BitsToInt", 37, "Count=33", link("Bit33", 35, "Value"), out("onNumber"))
    report(36, "Number", "-2147483648")
    call(37, "doNumber", ("4294967296",))

    add("MathParse", 38, 'MathStr="%0+%1*%1+%2"', "DataCount=2", "ResultType=0", "Default=5",
        "Point(PosErr)", "Point(LenErr)", "Point(doMathStr)", "Point(doClear)", "Point(doDefault)",
        "Point(onError)", out("onResult"), out("onError"))
    add("MT_String", 39, 'Delimeter=";"', link("onResult", 38, "doCalc"))
    call(39, "doMT", ("19",), "Data=String(3;5)")
    call(39, "doMT", ("25",), "Data=String(2;2)")
    call(38, "doMathStr", value="Data=String(1/0)")
    call(38, "doCalc", ("1",))
    report(38, "PosErr", "1")
    report(38, "LenErr", "1")
    call(38, "doMathStr", value="Data=String(2+Hello)")
    call(38, "doCalc", ("0",))
    report(38, "PosErr", "2")
    report(38, "LenErr", "5")
    call(38, "doMathStr", value="Data=String(%0+(1<2<3)+(not 3>5)+(0x10>>2)+$A)")
    call(38, "doCalc", ("21",))
    call(38, "doDefault", value="Data=Integer(11)")
    report(38, "Result", "11")
    call(38, "doClear")
    report(38, "PosErr", "-1")
    report(38, "LenErr", "0")

    add("IntegerArray", 40, "IntArray=['x'=7,'y'=12]")
    add("MathParse", 41, 'MathStr="%1[1]+%2(4)"', link("X1", 40, "Array"),
        link("X2", 42, "reCalc"), out("onResult"))
    add("MathParse", 42, 'MathStr="%1*2"', "Point(reCalc)")
    call(41, "doCalc", ("20",))
    add("MathParse", 43, 'MathStr="AB(4)+ABS(-2)"', "ExtNames=1", link("X1", 44, "reCalc"),
        out("onResult"))
    add("MathParse", 44, 'MathStr="(%1=0)+%2*2"', "Point(reCalc)")
    call(43, "doCalc", ("11",))

    add("Matrix", 53, "Col=2", "Row=2")
    add("MatrixRW", 54, "X=1", "Value=Integer(17)", link("Matrix", 53, "Matrix"))
    add("MathParse", 55, 'MathStr="%1[1,0]"', link("X1", 53, "Matrix"), out("onResult"))
    call(54, "doWrite")
    call(55, "doCalc", ("17",))

    add("FastMathParse", 45, 'MathStr="floor(2.9)+log(2,8)+sin(90)+%0"', "AngleMode=1", "Default=1",
        "Point(doMathStr)", "Point(onError)", "Point(onDebugStrings)", "Point(reCalc)", "Point(Proc)",
        "Point(PosErr)", out("onResult"), out("onError"),
        link("onDebugStrings", 46, "doLength"))
    add("Length", 46, link("onLength", 47, "doValue"))
    add("Memory", 47)
    add("Length", 48, link("Str", 45, "Proc"), out("onLength"))
    report(45, "reCalc", "7")
    call(45, "doCalc", ("13",))
    report(47, "Value", "debug length")
    call(48, "doLength", ("debug length",))
    call(45, "doMathStr", ("0",), "Data=String(sqrt() invalid)")
    report(45, "PosErr", "0")

    add("Random", 49, "Min=1", "Max=2", "Point(doMin)", "Point(doMax)", "Point(doRandomWithoutRepeats)",
        out("onRandom"))
    call(49, "doRandSeed", value="Data=Integer(0)")
    report(49, "Random", "0")
    call(49, "doRandomWithoutRepeats", ("1", "2"))
    call(49, "doMin", value="Data=Integer(-2)")
    call(49, "doMax", value="Data=Integer(-2)")
    call(49, "doRandom", ("-2",))

    add("Random", 56, "Min=-7", "Max=-7", "Quality=1", "Mode=1", out("onRandom"))
    call(56, "doRandSeed", value="Data=String(00000004000000030000000200000001)")
    call(56, "doRandom", ("-7",))
    report(56, "RandSeed", "0000080D000000040000000300000002")
    add("Random", 57, "Min=3", "Max=3", "Mode=2", out("onRandom"))
    call(57, "doRandom", ("3",))

    commands.extend(((3, "doSave"), (1, "doClose")))
    for offset in range(0, len(commands), 24):
        current = 4 + offset // 24
        chunk = commands[offset:offset + 24]
        if offset + 24 < len(commands):
            chunk.append((current + 1, "doEvent1"))
        hub(current, *chunk)

    design = work / "logical.sha"
    binary = work / ("logical.exe" if os.name == "nt" else "logical")
    design.write_text(scheme.text(), encoding="utf-8")
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
    result = subprocess.run([hiasm, "--build", design, binary], env=env, capture_output=True, timeout=180)
    assert result.returncode == 0, (result.returncode, (result.stdout + result.stderr).decode("utf-8", "replace"))
    subprocess.run([binary], env=env, check=True, timeout=20)
    lines = log.read_text(encoding="utf-8-sig").splitlines()
    assert len(lines) == len(golden), (lines, golden)
    for actual, expected in zip(lines, golden):
        if expected == "debug length":
            assert actual.isdigit() and int(actual) > 0, actual
        else:
            assert actual == expected, list(zip(lines, golden))


if __name__ == "__main__":
    verify_catalog(Path(sys.argv[2]))
    with TemporaryDirectory(prefix="hiasm-logical-") as directory:
        exercise(Path(sys.argv[1]), Path(directory))
