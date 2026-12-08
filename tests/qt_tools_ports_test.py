"""Exercise Delphi Tools elements through generated Qt programs."""
import hashlib
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
from tempfile import TemporaryDirectory

from qt_package_ports_test import Scheme


def catalog(root):
    with sqlite3.connect(":memory:") as database:
        database.executescript((root / "packs/cpp/elements.sql").read_text(encoding="utf-8-sig"))
        rows = dict(database.execute("SELECT pos,name FROM elements WHERE tab=15"))
    groups = {
        2: "Hub",
        4: "GetIndexData DoData EventFromData Memory ChanelToIndex IndexToChanel Case Switch Stack "
           "SampleDelta MemFifo ChangeMon GlobalVar TimeCounter KeyMask Informer Project VisualStrings MultiSetParam EnvVars",
        24: "*Tools_Геометрия PointXY Rect PointInRect",
        29: "PointInRectParam CrossLine *Tools_Языки VBScript InlineCode",
        35: "VBJScript Gentee",
        37: "*Tools_Конверторы Convertor ConvertorEx DateConvertor *Tools_Контейнеры "
            "MultiElement MultiElementEx FTCG_Tools PolymorphMulti PolyGate",
        49: "*Tools_Криптография EnCrypt DeCrypt EnumKeyContainers KeyContainer GenKeyPairs ExportSessionKey "
            "ImportSessionKey CreateSignature VerifySignature Cryptography Hashsum CRC16_32 RSRepair",
    }
    for start, names in groups.items():
        for position, name in enumerate(names.split(), start):
            assert rows.get(position) == name, (position, name, rows.get(position))


def run_scheme(app, work, name, scheme, expected):
    sha = work / (name + ".sha")
    program = work / (name + (".exe" if os.name == "nt" else ""))
    sha.write_text(scheme.text(), encoding="utf-8")
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
    result = subprocess.run([app, "--build", sha, program], capture_output=True, env=env, timeout=220)
    assert result.returncode == 0, (result.returncode, (result.stdout + result.stderr).decode("utf-8", "replace"))
    subprocess.run([program], check=True, env=env, timeout=25)
    actual = (work / (name + ".log")).read_text(encoding="utf-8-sig").splitlines()
    assert actual == expected, (actual, expected)


class Fixture:
    def __init__(self, work, name):
        self.scheme = Scheme()
        self.pending = []
        self.expected = []
        self.log = work / (name + ".log")
        self.add("MainForm", 1)
        self.add("Timer", 2, "Interval=30", "AutoStop=1", self.link("onTimer", 5, "doEvent1"))
        self.add("Memo", 3, f'FileName="{self.log.as_posix()}"')

    def add(self, *args):
        self.scheme.add(*args)

    def link(self, *args):
        return self.scheme.link(*args)

    def out(self, point):
        return self.link(point, 3, "doAdd")

    def call(self, target, point, value=None, *results):
        if value is not None:
            runner = 200 + len(self.pending)
            self.add("DoData", runner, "Data=" + value, self.link("onEventData", target, point))
            self.pending.append((runner, "doData"))
        else:
            self.pending.append((target, point))
        self.expected.extend(results)

    def report(self, target, point, result):
        runner = 300 + len(self.pending)
        self.add("DoData", runner, self.link("Data", target, point), self.out("onEventData"))
        self.call(runner, "doData", None, result)

    def finish(self, app, work, name):
        self.pending.extend(((3, "doSave"), (1, "doClose")))
        for offset in range(0, len(self.pending), 22):
            id = 5 + offset // 22
            steps = self.pending[offset:offset + 22]
            if offset + 22 < len(self.pending):
                steps.append((id + 1, "doEvent1"))
            self.scheme.hub(id, *steps)
        run_scheme(app, work, name, self.scheme, self.expected)


def tools(app, work):
    f = Fixture(work, "tools")
    add, link, out, call, report = f.add, f.link, f.out, f.call, f.report
    add("Stack", 20, "Default=Integer(9)", "Point(Peek)", "Point(doClear)", "Point(onEmpty)",
        out("onPop"), link("onEmpty", 21, "doData"))
    add("DoData", 21, "Data=String(empty)", out("onEventData"))
    call(20, "doPush", "Integer(17)")
    call(20, "doPush", "String(верх)")
    report(20, "Peek", "верх")
    call(20, "doPop", None, "верх")
    call(20, "doPop", None, "17")
    call(20, "doPop", None, "empty")
    report(20, "Peek", "9")
    call(20, "doClear")

    add("MemFifo", 22, "Count=2", "Default=Integer(0)", out("onData"))
    call(22, "doValue", "Integer(8)", "0")
    call(22, "doValue", "Integer(9)", "0")
    report(22, "Value1", "9")
    report(22, "Value2", "8")
    call(22, "doValue", "Integer(10)", "8")
    call(22, "doClear")
    report(22, "Value1", "0")

    add("SampleDelta", 23, "Store=Integer(4)", out("onCalcDelta"))
    call(23, "doCalcDelta", "Integer(9)", "5")
    call(23, "doCalcDelta", "Real(2.5)", "-7")
    call(23, "doCalcDelta", "Real(3.75)", "1.25")
    add("Informer", 24, 'Data="info"', out("onInfo"), out("onContinue"))
    call(24, "doInfo", "String(again)", "info", "again")
    add("VisualStrings", 25, "Lines=#5:hello|", "Point(doText)", "Point(onText)", out("onText"))
    call(25, "doText", None, "hello")
    report(25, "Text", "hello")

    add("IndexToChanel", 26, link("onEvent2", 27, "doWork2"))
    add("ChanelToIndex", 27, "Point(Data)", "Point(Count)", "Point(EndIdx)", out("onIndex"))
    add("MT_String", 28, 'Delimeter=";"', link("onResult", 26, "doEvent"))
    call(28, "doMT", "String(1;payload)", "1")
    report(27, "Data", "payload")
    report(27, "EndIdx", "1")
    add("EventFromData", 29, link("onEvent", 30, "doData"))
    add("DoData", 30, "Data=String(read request)", out("onEventData"))
    call(29, "doData", "String(reply)")
    report(29, "GetData", "read request")
    f.expected.append("reply")

    add("MultiSetParam", 31, "Count=3", "OutType=1", "Point(doDirectSet)", "Point(doChar)",
        'Parameters=#9:one;2;yes|', out("onSet1"), out("onSet2"), out("onSet3"))
    call(31, "doSet", None, "one", "2", "yes")
    call(31, "doChar", "String(|)")
    call(31, "doDirectSet", "String(a|b|c)", "a", "b", "c")

    add("KeyMask", 32, "Key=65", link("onTrue", 39, "doData"), link("onFalse", 21, "doData"))
    call(32, "doCheckMask", "Integer(65)", "inside")
    call(32, "doCheckMask", "Integer(66)", "empty")
    add("Switch", 33, "DataOn=String(on)", "DataOff=String(off)", "Point(State)", "Point(doCheck)",
        "Point(onOn)", "Point(onOff)", out("onSwitch"), out("onOn"), out("onOff"))
    call(33, "doSwitch", None, "on", "on")
    report(33, "State", "on")
    call(33, "doReset", None, "off", "off")
    call(33, "doCheck", None, "off")
    add("Case", 34, "Value=Integer(4)", out("onTrue"), out("onNextCase"), "Point(doDataOnTrue)")
    call(34, "doDataOnTrue", "String(hit)")
    call(34, "doCase", "Integer(4)", "hit")
    call(34, "doCase", "Integer(5)", "5")

    add("PointXY", 35, "X=-1", "Y=2")
    add("PointInRect", 36, link("Point", 35, "Point"), link("RPoint1", 37, "Point"), link("RPoint2", 38, "Point"),
        link("onTrue", 39, "doData"), link("onFalse", 21, "doData"))
    add("PointXY", 37, "X=-2", "Y=1")
    add("PointXY", 38, "X=0", "Y=4")
    add("DoData", 39, "Data=String(inside)", out("onEventData"))
    call(36, "doCheck", None, "inside")
    add("PointInRectParam", 40, 'Parameters="-2,1,-1,4"', out("onTrue"))
    add("MT_String", 41, 'Delimeter=";"', link("onResult", 40, "doCheck"))
    call(41, "doMT", "String(-1;2)", "0")
    add("CrossLine", 42, "AX2=10", "AY2=10", link("BX1", 43, "Value"), link("BY1", 44, "Value"),
        link("BX2", 44, "Value"), link("BY2", 43, "Value"), out("onIntercross"))
    add("Memory", 43, "Default=Integer(0)")
    add("Memory", 44, "Default=Integer(10)")
    call(42, "doIntercross", None, "1")
    report(42, "ResultX", "5")
    report(42, "ResultY", "5")
    add("Convertor", 45, "Mode=6", "Digits=4", out("onResult"))
    call(45, "doConvert", "Integer(255)", "00FF")
    add("ConvertorEx", 46, "Mode=15", "Width=0", "Decimals=3", out("onResult"))
    call(46, "doConvert", "Real(2.5)", "2.500")
    report(46, "Var", "2.500")
    add("DateConvertor", 47, "Mode=16", 'Format="yyyy-MM-dd HH:mm:ss"', out("onResult"))
    call(47, "doConvert", "Integer(0)", "1970-01-01 00:00:00")
    add("DateConvertor", 48, "Mode=12", "Point(Year)", "Point(Month)")
    call(48, "doConvert", "Integer(1709251200)")
    report(48, "Year", "2024")
    report(48, "Month", "3")
    add("Project", 49)
    add("TimeCounter", 50, link("onStart", 39, "doData"), link("onStop", 21, "doData"))
    call(50, "doStart", None, "inside")
    call(50, "doStop", None, "empty")
    add("GlobalVar", 51, 'Name="Shared"', "Data=Integer(9)", "Point(doName)", out("onValue"))
    add("GlobalVar", 52, 'Name="shared"')
    report(52, "Var", "9")
    call(51, "doValue", "Integer(17)", "17")
    report(52, "Var", "17")
    call(51, "doName", "String(other)")
    call(51, "doValue", "Integer(25)", "25")
    report(52, "Var", "17")
    report(51, "Var", "25")
    f.finish(app, work, "tools")


def crypto(app, work):
    f = Fixture(work, "tool-crypto")
    add, link, out, call, report = f.add, f.link, f.out, f.call, f.report
    filename = work / "входные данные.bin"
    filename.write_bytes(b"123456789")
    add("Hashsum", 20, "HashType=2", out("onResult"))
    call(20, "doHashsum", "String(abc)", hashlib.sha256(b"abc").hexdigest())
    call(20, "doFileHashsum", f"String({filename.as_posix()})", hashlib.sha256(b"123456789").hexdigest())
    add("CRC16_32", 21, "Metod=4", 'Polynom="$EDB88320"', 'Init="$FFFFFFFF"', out("onResult"))
    call(21, "doCalcCRC", "String(123456789)", "CBF43926")
    add("CRC16_32", 22, "Type=1", out("onResult"))
    call(22, "doCalcCRC", "String(31 32 33 34 35 36 37 38 39)", "BB3D")
    add("Cryptography", 23, 'Key="abc"', link("onCrypt", 24, "doCrypt"))
    add("Cryptography", 24, 'Key="abc"', out("onCrypt"))
    call(23, "doCrypt", "String(текст)", "текст")
    add("RSRepair", 25, "LengthDataBlock=5", "Point(ChkSumBlock)", "Point(Remaind)", "Point(CountErrors)",
        link("ChkSumDecode", 25, "ChkSumBlock"), out("onDecode"), out("onInfo"))
    call(25, "doEncode", "String(HELLOthere)")
    report(25, "Remaind", "there")
    call(25, "doDecode", "String(HXLLO)", "HELLO", "1")
    report(25, "CountErrors", "1")
    call(25, "doDecode", "String(HELLO)", "HELLO", "0")

    add("EnCrypt", 26, "Mode=5", "Point(onError)", out("onError"), 'Key="test-password"', link("onEnCrypt", 27, "doDeCrypt"))
    add("DeCrypt", 27, "Mode=5", "Point(onError)", out("onError"), 'Key="test-password"', out("onDeCrypt"))
    call(26, "doEnCrypt", "String(текст)", "текст" if os.name == "nt" else "50")
    add("GenKeyPairs", 28, "GenerateMode=1", "KeyLength=3", "Point(onError)", out("onError"))
    add("CreateSignature", 29, "Point(onError)", out("onError"), link("KeyPair", 28, "KeyPair"), link("onResult", 30, "doVerifySignature"))
    add("VerifySignature", 30, "Point(onError)", out("onError"), link("Data", 31, "Value"),
        link("PublicKey", 28, "PublicKey"), out("onResult"))
    add("Memory", 31, "Default=String(signed)")
    call(28, "doGenKeyPair", None, *(() if os.name == "nt" else ("50",)))
    call(29, "doCreateSignature", "String(signed)", "1" if os.name == "nt" else "50")
    if os.name == "nt":
        add("GenKeyPairs", 32, "GenerateMode=0", "KeyLength=3", "Point(onError)", out("onError"))
        add("ExportSessionKey", 33, "Point(onError)", out("onError"), link("PublicKey", 32, "PublicKey"),
            link("onResult", 34, "doImportSessionKey"))
        add("ImportSessionKey", 34, "Point(onError)", out("onError"), link("KeyPair", 32, "KeyPair"),
            link("ExchangeKey", 33, "ExchangeKey"), link("onResult", 35, "Check"))
        add("InlineCode", 35, "WorkPoints=#5:Check|", "EventPoints=#4:Done|", "DataPoints=#8:Original|",
            "Code=" + script_lines(
                'const bool same = data.toByteArray() == readData(QStringLiteral("Original")).toByteArray();',
                'emitEvent(QStringLiteral("Done"), int(same && !data.toByteArray().isEmpty()));'),
            link("Original", 33, "SessionKey"), out("Done"))
        call(32, "doGenKeyPair")
        call(33, "doExportSessionKey", None, "1")
    f.finish(app, work, "tool-crypto")


def script_lines(*lines):
    return "#" + "".join(f"{len(line)}:{line}|" for line in lines)


def containers(app, work):
    f = Fixture(work, "tool-containers")
    add, link, out, call, report = f.add, f.link, f.out, f.call, f.report
    begin = lambda: f.scheme.nodes.append("BEGIN_SDK")
    end = lambda: f.scheme.nodes.append("END_SDK")
    add("FTCG_Tools", 10, out("Done"))
    begin()
    add("EditMultiEx", 11, "WorkCount=#3:Run|", "EventCount=#4:Done|", link("Run", 12, "doData"))
    add("DoData", 12, "Data=String(nested)", link("onEventData", 11, "Done"))
    end()
    call(10, "Run", None, "nested")
    add("PolymorphMulti", 20, "Childrens=#3:one|3:two|", "WorkScheme=1", out("Done"))
    work_points = "WorkCount=#5:##add|8:##select|8:##delete|3:Run|"
    var_points = "VarCount=#7:##count|3:Val|"
    begin()
    add("EditPolyMulti", 21, work_points, "EventCount=#4:Done|", var_points,
        link("Run", 22, "doWork"), link("Val", 22, "Var"))
    add("PolyGate", 22, 'Name="selector"')
    end()
    for frame, gate, data in ((23, 24, 25), (26, 27, 28)):
        begin()
        add("EditPolyMulti", frame, work_points, "EventCount=#4:Done|", var_points)
        add("PolyGate", gate, 'Name="Selector"', link("onEvent", data, "doValue"), link("Data", data, "Value"))
        val = "first" if frame == 23 else "second"
        add("Memory", data, f"Default=String({val})", link("onData", frame, "Done"))
        end()
    call(20, "##add", "String(one)")
    call(20, "##add", "String(two)")
    report(20, "##count", "2")
    call(20, "##select", "Integer(1)")
    report(20, "Val", "second")
    call(20, "Run", "String(payload)", "payload", "payload")
    call(20, "##delete", "Integer(0)")
    report(20, "##count", "1")
    for mode in (1, 2):
        container = 50 + mode
        frame, memory = container + 5, container + 10
        add("MultiElementEx", container, f"Mode={mode}", out("Done"))
        begin()
        add("EditMultiEx", frame, "WorkCount=#5:##add|8:##select|3:Run|",
            "EventCount=#4:Done|", "VarCount=#7:##count|3:Val|",
            link("Run", memory, "doValue"), link("Val", memory, "Value"))
        add("Memory", memory, "Default=Integer(7)", link("onData", frame, "Done"))
        end()
        call(container, "Run", "Integer(13)", "13")
        report(container, "Val", "7")
        if mode == 1:
            call(container, "##add")
            call(container, "Run", "Integer(19)", "19")
            report(container, "Val", "19")
            report(container, "##count", "1")
    f.finish(app, work, "tool-containers")


def scripts(app, work):
    f = Fixture(work, "tool-scripts")
    add, link, out, call, report = f.add, f.link, f.out, f.call, f.report
    points = ("WorkPoints=#5:Apply|11:##SetScript|", "EventPoints=#4:Done|",
              "VarPoints=#5:Value|8:##Errors|", "DataPoints=#4:Seed|")
    add("Memory", 30, "Default=Integer(10)")
    add("VBJScript", 31, *points, "UseName=0", "Language=1",
        "Script=" + script_lines(
            "var last = 0;",
            "function doWork(data, point) { last = sys.Seed + data; sys.Done(point); }",
            "function GetVar(data, point) { return last; }"),
        link("Seed", 30, "Value"), out("Done"))
    call(31, "Apply", "Integer(3)", "Apply")
    report(31, "Value", "13")
    call(31, "##SetScript", "String(function GetVar(data, point) { return point + 20; })")
    # UseName=False is index 1 in the Delphi property ordering.
    add("VBJScript", 32, *points, "Language=1", "UseName=1",
        "Script=" + script_lines("function GetVar(data, point) { return point + 20; }"))
    report(32, "Value", "20")
    call(31, "##SetScript", "String(function GetVar(data, point) { return point; })")
    report(31, "Value", "Value")

    add("InlineCode", 35, *points, "Code=" + script_lines(
        'if (reading) return readData(QStringLiteral("Seed")).toInt() + 1;',
        'emitEvent(QStringLiteral("Done"), data.toInt() * 2);'),
        link("Seed", 30, "Value"), out("Done"))
    call(35, "Apply", "Integer(5)", "10")
    report(35, "Value", "11")
    if os.name == "nt":
        add("VBScript", 34, *points, "UseName=0", "Script=" + script_lines(
            "Dim last",
            "Sub doWork(data, point)",
            "last = GetData(0) + data",
            "Call onEvent(0, point)",
            "End Sub",
            "Function GetVar(data, point)",
            "GetVar = last",
            "End Function"), link("Seed", 30, "Value"), out("Done"))
        call(34, "Apply", "Integer(7)", "Apply")
        report(34, "Value", "17")

    f.finish(app, work, "tool-scripts")


def gentee(app, work):
    f = Fixture(work, "tool-gentee")
    add, link, out, call, report = f.add, f.link, f.out, f.call, f.report
    add("Memory", 20, "Default=Integer(10)")
    add("Gentee", 21, "WorkPoints=#5:Apply|9:##SetCode|", "EventPoints=#4:Done|9:##onError|",
        "VarPoints=#5:Value|8:##Errors|", "DataPoints=#4:Seed|",
        link("Seed", 20, "Value"), out("Done"), "Code=" + script_lines(
            'import "" {', 'uint ToInt(int)', 'int ReadInt(uint)',
            'FreeData(uint)', 'uint Seed(uint)', 'Done(uint)', '}',
            'func Apply(uint data) {',
            'uint input = Seed(0);',
            'Done(ToInt(ReadInt(data) + ReadInt(input)));',
            'FreeData(input);',
            '}',
            'func uint Value(uint data) { return ToInt(42); }'))
    if os.getenv("HIASM_GENTEE_DLL"):
        call(21, "Apply", "Integer(3)", "13")
        report(21, "Value", "42")
        add("VisualStrings", 22, "Lines=" + script_lines(
            'import "" {', 'uint ToInt(int)', '}',
            'func uint Value(uint data) { return ToInt(99); }'))
        add("DoData", 23, link("Data", 22, "Text"), link("onEventData", 21, "##SetCode"))
        call(23, "doData")
        report(21, "Value", "99")
    else:
        report(21, "##Errors", "Gentee requires exe/gentee.dll from Gentee 3.6.3 and the x86 HiAsm host")
    f.finish(app, work, "tool-gentee")


if __name__ == "__main__":
    app, root = map(Path, sys.argv[1:3])
    catalog(root)
    with TemporaryDirectory(prefix="hiasm-tools-") as directory:
        work = Path(directory)
        tools(app, work)
        crypto(app, work)
        scripts(app, work)
        containers(app, work)
        gentee(app, work)
