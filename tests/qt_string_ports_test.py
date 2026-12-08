"""Build and run the Delphi Strings palette through the Qt IDE's normal compiler."""
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
from tempfile import TemporaryDirectory

from qt_package_ports_test import Scheme


PALETTE = (
    "StrList Delete Copy Insert Length Charset *Strings_Соединение StrCat StrCatDelim StrPad FormatStr "
    "*Strings_Разбиение StrPart MultiStrData MultiStrPart Str_Enum *Strings_Поиск Position SearchInFile "
    "BlockFind MultiBlockFind StrMask *Strings_Замена StrCase Replace MultiReplace Trim "
    "*Strings_RegExpr RE_Search RE_Check RE_Replace"
).split()


def verify_catalog(root):
    with sqlite3.connect(":memory:") as database:
        database.executescript((root / "packs/cpp/elements.sql").read_text(encoding="utf-8-sig"))
        rows = [name for name, in database.execute(
            "SELECT e.name FROM elements e JOIN groups g ON e.tab=g.id WHERE g.name='Strings' ORDER BY e.pos"
        )]
        assert rows == PALETTE, rows
        assert not database.execute("SELECT 1 FROM planned_elements WHERE group_name='Strings'").fetchall()


def exercise(hiasm, work):
    scheme = Scheme()
    add, link = scheme.add, scheme.link
    commands = []
    golden = []
    log = work / "strings.log"
    source = work / "исходник.txt"
    source.write_bytes("ПЕРВАЯ\nмимо\nпервая снова\n".encode("cp1251"))
    saved = work / "список.txt"

    def feed(target, point, value=None, expected=()):
        if value is None:
            commands.append((target, point))
        else:
            id = 100 + len(commands)
            add("DoData", id, value, link("onEventData", target, point))
            commands.append((id, "doData"))
        golden.extend(expected)

    def report(id, point, expected):
        reader = 200 + len(commands)
        add("DoData", reader, link("Data", id, point), link("onEventData", 3, "doAdd"))
        feed(reader, "doData", expected=(expected,))

    def out(point):
        return link(point, 3, "doAdd")

    add("MainForm", 1)
    add("Timer", 2, "Interval=30", "AutoStop=1", link("onTimer", 4, "doEvent1"))
    add("Memo", 3, f'FileName="{log.as_posix()}"')

    add("Copy", 10, "Position=2", "Count=2", out("onCopy"))
    add("Delete", 11, "Position=2", "Count=1", out("onDelete"))
    add("Insert", 12, "Position=2", 'SubStr="Б"', out("onInsert"))
    add("Length", 13, out("onLength"))
    feed(10, "doCopy", "Data=String(А🙂БВ)", ("🙂Б",))
    feed(11, "doDelete", "Data=String(А🙂БВ)", ("АБВ",))
    feed(12, "doInsert", "Data=String(А🙂)", ("АБ🙂",))
    feed(13, "doLength", "Data=String(Я🙂)", ("2",))
    report(13, "Result", "2")

    add("Charset", 14, "Type=5", link("onCharset", 15, "doCharset"))
    add("Charset", 15, "Type=4", out("onCharset"))
    add("Charset", 16, "Type=10", "OutTypeUnicode=3", link("onCharset", 17, "doCharset"))
    add("Charset", 17, "Type=9", out("onCharset"))
    add("Charset", 18, "Type=2", out("onCharset"))
    add("Charset", 19, "Type=1", link("onCharset", 20, "doCharset"))
    add("Charset", 20, out("onCharset"))
    add("Charset", 21, "Type=12", "URLMode=1", link("onCharset", 22, "doCharset"))
    add("Charset", 22, "Type=11", out("onCharset"))
    add("Charset", 23, "Type=8", "CodePage1=65001", "CodePage2=20866", link("onCharset", 24, "doCharset"))
    add("Charset", 24, "Type=3", out("onCharset"))
    feed(14, "doCharset", "Data=String(База🙂)", ("База🙂",))
    feed(16, "doCharset", "Data=String(Юникод🙂)", ("Юникод🙂",))
    feed(18, "doCharset", "Data=String(Ghbdtn)", ("Привет",))
    feed(19, "doCharset", "Data=String(ДОС)", ("ДОС",))
    feed(21, "doCharset", "Data=String(А + 🙂)", ("А + 🙂",))
    feed(23, "doCharset", "Data=String(Кодировка)", ("Кодировка",))

    add("StrCat", 25, 'Str1="Кот:"', "Point(doClear)", out("onStrCat"))
    add("StrCatDelim", 26, 'Str1="а"', 'Str2="б"', 'Delimiter="→"', out("onStrCatDlm"))
    add("StrPad", 27, 'PadString="🙂ф"', "PadLength=5", "Point(doPadType)", out("onStrPad"))
    add("FormatStr", 28, "Point(doMask)", "Point(FString)", link("Str2", 29, "Value"), out("onFString"))
    add("Memory", 29, "Default=String(два)")
    feed(25, "doStrCat", "Data=String(мяу)", ("Кот:мяу",))
    report(25, "Result", "Кот:мяу")
    feed(25, "doClear")
    feed(26, "doStrCatDlm", expected=("а→б",))
    feed(27, "doPadType", "Data=Integer(3)")
    feed(27, "doStrPad", "Data=String(Я)", ("🙂фЯф🙂",))
    feed(28, "doMask", "Data=String(%2/%1/%%)")
    feed(28, "doString", "Data=String(один)", ("два/один/%",))
    report(28, "FString", "два/один/%")
    add("MT_String", 49, 'Delimeter=";"', link("onResult", 50, "doString"))
    add("FormatStr", 50, 'Mask="%2 %1"', out("onFString"))
    feed(49, "doMTString", "Data=String(два;три)", ("три два",))

    add("StrPart", 30, 'Char="="', "DirectEvent=0", out("onSplit"), out("onPart"))
    add("MultiStrData", 31, 'Char=";"', "From=1", "Direct=1", out("onPart1"), out("onPart2"))
    add("MultiStrPart", 32, 'Char="|"', out("onSplit"))
    add("Str_Enum", 33, 'Delimiter=""', "Step=2", "From=2", "OnlyDivGroup=1", "Direct=1", out("onEnum"))
    feed(30, "doSplit", "Data=String(левая=правая)", ("правая", "левая"))
    feed(31, "doSplit", "Data=String(а;б;в;г)", ("в", "б"))
    report(31, "RemaindStr", "а")
    feed(32, "doSplit", "Data=String(кот|пёс|слон)", ("слон",))
    report(32, "Part2", "пёс")
    feed(33, "doEnum", "Data=String(абв🙂г)", ("бв",))

    add("Position", 34, 'Target="аа"', "ShortSearch=0", "ZeroPos=0", "Point(doReset)",
        link("Str", 35, "Value"), out("onSearch"))
    add("Memory", 35, "Default=String(🙂аааа)")
    add("SearchInFile", 36, f'FileName="{source.as_posix()}"', 'Text="первая"', "Sensitive=1",
        "Point(NumStr)", out("onSearch"))
    add("BlockFind", 37, 'StartBlock="["', 'EndBlock="]"', 'ReplaceStr="★"', "Delete=0", "IncludeBlock=1",
        out("onSearch"), out("onEndSearch"))
    add("MultiBlockFind", 38, "Count=2", 'TagList="{**s}<a>{**x}</a>{**n}[{**i}]{**e}{**s}[{**x}]{**e}"',
        out("onResult1"), out("onResult2"))
    add("StrMask", 39, 'Mask="КОТ? ##*"', out("onTrue"))
    for expected in ("2", "4", "0"):
        feed(34, "doSearch", expected=(expected,))
    feed(34, "doReset")
    feed(34, "doSearch", expected=("2",))
    feed(36, "doSearch", expected=("ПЕРВАЯ", "первая снова"))
    report(36, "NumStr", "2")
    feed(37, "doSearch", "Data=String([кот] [пёс])", ("кот", "пёс", "[★] [★]"))
    feed(38, "doMultiBlockFind", "Data=String(<a>[цепочка]</a>)", ("[цепочка]", "цепочка"))
    feed(39, "doCompare", "Data=String(кот🙂 42текст)", ("кот🙂 42текст",))

    add("StrCase", 40, "Type=2", out("onModify"))
    add("Replace", 41, 'SubStr="ё"', 'DestStr="е"', "Point(CurentPos)", out("onReplace"))
    add("MultiReplace", 42, 'ReplaceList="а=б;б=в;"', "Mode=1", out("onResult"))
    add("Trim", 43, 'Char="🙂"', "Mode=0", out("onTrim"))
    add("RE_Search", 44, 'Expression="(кот)"', 'SourceStr="🙂кот кот"', out("onMatch"))
    add("RE_Check", 45, 'Expression="[а-я]+"', out("onMatch"))
    add("RE_Replace", 46, 'Expression="(кот)"', 'ReplaceStr="[$1]"', out("onReplace"))
    feed(40, "doModify", "Data=String(гРОМКО тИхО)", ("Громко Тихо",))
    feed(41, "doReplace", "Data=String(🙂ёж и ёлка)", ("🙂еж и елка",))
    report(41, "CurentPos", "7")
    feed(42, "doMultiReplace", "Data=String(аб)", ("бв",))
    feed(43, "doTrim", "Data=String(🙂🙂текст🙂)", ("текст",))
    feed(44, "doExec", expected=("кот",))
    report(44, "MatchPos", "2")
    feed(44, "doExecNext", expected=("кот",))
    report(44, "MatchPos", "6")
    feed(45, "doCheck", "Data=String(кот)", ("кот",))
    feed(46, "doReplace", "Data=String(кот)", ("[кот]",))

    add("StrList", 47, f'FileName="{saved.as_posix()}"', "Point(doAppendText)", "Point(doGetIndex)",
        "Point(doGetString)", "Point(onGetIndex)", "Point(onGetString)", out("onGetIndex"), out("onGetString"))
    add("ArrayRW", 48, link("Array", 47, "Array"), out("onRead"))
    feed(47, "doAdd", "Data=String(строка)")
    feed(47, "doAppendText", "Data=String(кот)")
    feed(47, "doSave")
    feed(47, "doClear")
    feed(47, "doLoad")
    feed(47, "doGetIndex", "Data=String(КОТ)", ("1",))
    feed(47, "doGetString", "Data=Integer(0)", ("строка",))
    feed(48, "doRead", "Data=Integer(1)", ("кот",))

    add("Str_Enum", 51, "onBreakEnable=0", "Point(onBreak)",
        link("onEnum", 52, "doEvent1"), out("onBreak"), out("onEndEnum"))
    scheme.hub(52, (3, "doAdd"), (51, "doStop"))
    feed(51, "doEnum", "Data=String(первый;второй;третий)", ("первый", "первый"))
    add("BlockFind", 53, 'StartBlock="["', 'EndBlock="]"', "Delete=0", "Point(doStop)",
        link("onSearch", 53, "doStop"), out("onEndSearch"))
    feed(53, "doSearch", "Data=String([стоп] [дальше])", ("[стоп] [дальше]",))

    add("MemoryStream", 54, "Point(doPosition)")
    add("StrList", 55, "Point(doSaveToStream)", "Point(doLoadFromStream)", "Point(Stream)",
        link("Stream", 54, "Stream"))
    feed(55, "doAdd", "Data=String(строка из потока)")
    feed(55, "doSaveToStream")
    feed(54, "doPosition", "Data=Integer(0)")
    feed(55, "doClear")
    feed(55, "doLoadFromStream")
    report(55, "Text", "строка из потока")

    commands.extend(((3, "doSave"), (1, "doClose")))
    # HiAsm limits each Hub to 32 outputs.
    for offset in range(0, len(commands), 24):
        current = 4 + offset // 24
        chunk = commands[offset:offset + 24]
        if offset + 24 < len(commands):
            chunk.append((current + 1, "doEvent1"))
        scheme.hub(current, *chunk)

    design = work / "strings.sha"
    binary = work / ("strings.exe" if os.name == "nt" else "strings")
    design.write_text(scheme.text(), encoding="utf-8")
    env = {**os.environ, "QT_QPA_PLATFORM": "offscreen"}
    result = subprocess.run([hiasm, "--build", design, binary], env=env, capture_output=True, timeout=180)
    assert result.returncode == 0, (result.stdout + result.stderr).decode("utf-8", errors="replace")
    subprocess.run([binary], env=env, check=True, timeout=20)
    lines = log.read_text(encoding="utf-8-sig").splitlines()
    assert lines == golden, [
        (index, repr(actual), repr(expected))
        for index, (actual, expected) in enumerate(zip(lines, golden), 1) if actual != expected
    ] + [("unexpected tail", lines[len(golden):]), ("missing tail", golden[len(lines):])]
    assert saved.read_bytes() == "строка\r\nкот\r\n".encode()


if __name__ == "__main__":
    verify_catalog(Path(sys.argv[2]))
    with TemporaryDirectory(prefix="hiasm-strings-") as directory:
        exercise(Path(sys.argv[1]), Path(directory))
