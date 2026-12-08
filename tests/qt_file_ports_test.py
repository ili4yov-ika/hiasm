"""Exercise the Delphi Files palette through the Qt scheme compiler."""
import os
from pathlib import Path
import sqlite3
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import zlib

from qt_package_ports_test import Scheme


PALETTE = [
    *("Dir DirectoryChanges DirTools FileTools FilePartElm FileSearch FileAttributes ShortCut Ini GVarContainer "
      "*Files_Диалоги ODialog SDialog Browse FilesContextMenu *Files_Потоки FileStream MemoryStream DataToFile "
      "StreamCopy StreamConvertor TempFileStream SharedStream StreamArray ZLIB LZH LZMA StreamPack StreamUnPack "
      "*Files_Безопасность FileSecurity ChangeFileSecurity FSOwner SIDConvertor SIDInfo").split(),
    "*Files_Структуированное хранилище",
    *("SStorage_DS STG_Enumerator STG_Pack STG_Merge STG_CreateFolder STG_Rename STG_MoveTo STG_CopyTo STG_Delete "
      "STG_GetSize STG_Exists STG_AddFileTo STG_ExtractFileFrom").split(),
]


def verify_catalog(root):
    with sqlite3.connect(":memory:") as database:
        database.executescript((root / "packs/cpp/elements.sql").read_text(encoding="utf-8-sig"))
        rows = [name for name, in database.execute(
            "SELECT e.name FROM elements e JOIN groups g ON e.tab=g.id WHERE g.name='Files' ORDER BY e.pos"
        )]
        assert rows == PALETTE, rows
        assert not database.execute("SELECT 1 FROM planned_elements WHERE group_name='Files'").fetchall()


def make_compound_storage(path):
    import ctypes
    from ctypes import wintypes

    ole = ctypes.windll.ole32
    assert ole.CoInitializeEx(None, 2) >= 0
    try:
        # Windows Structured Storage. The native fixture also checks that the port preserves CFB on write.
        ole.StgCreateDocfile.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
                                        ctypes.POINTER(ctypes.c_void_p)]
        handle = ctypes.c_void_p()
        assert ole.StgCreateDocfile(str(path), 0x1012, 0, ctypes.byref(handle)) == 0
        vtable = ctypes.cast(handle, ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents
        release = ctypes.WINFUNCTYPE(wintypes.ULONG, ctypes.c_void_p)(vtable[2])
        release(handle)
    finally:
        ole.CoUninitialize()


def exercise(hiasm, work):
    scheme = Scheme()
    add, link = scheme.add, scheme.link
    commands = []
    golden = []
    declared = set()
    log = work / "files.log"
    folder = work / "папка"
    folder.mkdir()
    original = folder / "исходник.txt"
    original.write_bytes("поток".encode())
    copied = work / "копия.txt"
    ini = work / "настройки.ini"
    mapped = work / "mapping.bin"
    mapped.write_bytes(b"0123456789")
    archive = work / "контейнер.stg"
    if os.name == "nt":
        make_compound_storage(archive)
    merge_source = work / "second.stg"
    array_file = work / "array.bin"
    archive_zlib = work / "zlib.bin"
    archive_lzh = work / "lzh.bin"
    archive_lzma = work / "lzma.bin"

    def path(name, location):
        return f'{name}="{location.as_posix()}"'

    def node(name, id, *fields):
        add(name, id, *fields)
        declared.add(name)

    def call(target, point, value=None, expected=()):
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
        call(reader, "doData", expected=(expected,))

    def out(point):
        return link(point, 3, "doAdd")

    add("MainForm", 1)
    add("Timer", 2, "Interval=30", "AutoStop=1", link("onTimer", 4, "doEvent1"))
    add("Memo", 3, path("FileName", log))
    node("Dir", 10, "Point(Dir)")
    node("DirTools", 11, "Point(doGetSize)", out("onOK"))
    node("FileTools", 12, path("FileName", original), path("NewFileName", copied))
    node("FilePartElm", 13, out("onPart"))
    node("FileSearch", 14, path("Dir", folder), 'Ext="*.txt"', "FullName=1", out("onSearch"), out("onEndSearch"))
    node("FileAttributes", 15, path("FileName", original), "Point(FileSize)", "Point(onError)", out("onError"))
    node("ShortCut", 16, path("ShortcutName", work / "ярлык.lnk"), path("FileName", original),
         "Point(doRead)", "Point(RFileName)")
    node("FilePartElm", 17, link("FileName", 16, "RFileName"), out("onPart"))
    call(10, "doDir", f"Data=String({(folder / 'новая').as_posix()})")
    call(11, "doGetSize", f"Data=String({folder.as_posix()})", ("10",))
    call(12, "doCopy")
    call(13, "doPart", "Data=String(C:/папка/файл.txt)", ("файл.txt",))
    call(14, "doSearch", expected=("исходник.txt", "1"))
    call(15, "doRead")
    report(15, "FileSize", "10")
    call(16, "doCreate")
    call(16, "doRead")
    call(17, "doPart", expected=("исходник.txt",))

    node("Ini", 18, path("FileName", ini), 'Section="настройки"', 'Key="значение"', "Type=1",
         "Point(doSectionData)", "Point(onSectionData)", out("onResult"), out("onSectionData"))
    node("GVarContainer", 19, path("FileName", ini), 'Section="данные"', "VarList=#4:item|")
    node("GlobalVar", 20, 'Name="item"')
    call(18, "doWrite", "Data=String(строка)")
    call(18, "doRead", expected=("строка",))
    call(18, "doSectionData", expected=("значение=строка",))
    call(20, "doValue", "Data=String(сохранено)")
    call(19, "doSave")
    call(20, "doValue", "Data=String(новое)")
    call(19, "doLoad")
    report(20, "Var", "сохранено")

    node("FileStream", 21, path("FileName", original))
    node("MemoryStream", 22, link("SrcStream", 21, "Stream"), "Point(doPosition)")
    node("StreamConvertor", 23, "Mode=6", out("onResult"))
    node("TempFileStream", 24, link("Stream", 22, "Stream"), 'Extention="tmp"')
    node("FileAttributes", 25, link("FileName", 24, "TempFName"), "Point(FileSize)")
    node("SharedStream", 26, path("FileName", mapped))
    node("DataToFile", 27, link("Stream", 26, "Stream"), out("onGet"))
    node("StreamArray", 28, path("FileName", array_file))
    add("ArrayRW", 29, link("Array", 28, "Array"), link("onRead", 23, "doConvert"))
    node("MemoryStream", 30, "Point(doPosition)")
    node("StreamCopy", 31, link("Source", 22, "Stream"), link("Dest", 30, "Stream"), out("onCopy"))
    call(21, "doOpen")
    call(22, "doCopy")
    call(24, "doCreate")
    call(25, "doRead")
    report(25, "FileSize", "10")
    call(24, "doDelete")
    call(26, "doOpen")
    call(27, "doPut", "Data=Integer(65)")
    call(26, "doPosition", "Data=Integer(0)")
    call(27, "doGet", expected=("65",))
    call(26, "doClose")
    report(22, "Size", "10")
    call(31, "doCopy", expected=("10",))
    report(22, "Position", "10")
    call(22, "doPosition", "Data=Integer(0)")
    add("DoData", 32, link("Data", 22, "Stream"), link("onEventData", 29, "doAdd"))
    call(32, "doData")
    call(28, "doSave")
    call(28, "doClear")
    call(28, "doLoad")
    report(28, "Count", "1")
    call(29, "doRead", "Data=Integer(0)", ("поток",))
    encoded = (struct.pack("<I", 10) + zlib.compress(original.read_bytes())).hex()
    node("StreamArray", 69, "UseName=0", f"Streams=['сохранённый'=[ZIP{encoded}]]")
    add("ArrayRW", 70, link("Array", 69, "Array"), link("onRead", 23, "doConvert"))
    call(70, "doRead", "Data=String(сохранённый)", ("поток",))

    for kind, idx, output in (("ZLIB", 33, archive_zlib), ("LZH", 37, archive_lzh), ("LZMA", 41, archive_lzma)):
        progress = ("Point(onProgress)", out("onProgress")) if kind != "ZLIB" else ()
        node(kind, idx, link("Stream", 22, "Stream"), link("onStream", idx + 2, "doEvent1"), *progress)
        node(kind, idx + 1, link("onStream", 23, "doConvert"))
        scheme.hub(idx + 2, (idx + 3, "doCopyFromStream"), (idx + 1, "doDeCompress"))
        node("FileStream", idx + 3, path("FileName", output), "Mode=1", "AutoCopy=0", "Point(doCopyFromStream)")
        call(idx, "doCompress", expected=("10", "поток") if progress else ("поток",))

    node("StreamPack", 45, "DataCount=#6:number|4:text|", link("number", 46, "Value"), link("text", 47, "Value"),
         link("onPack", 48, "doUnPack"))
    add("Memory", 46, "Default=Integer(42)")
    add("Memory", 47, "Default=String(поле)")
    node("StreamUnPack", 48, "DataCount=#6:number|4:text|")
    call(45, "doPack")
    report(48, "number", "42")
    report(48, "text", "поле")

    node("SStorage_DS", 50, 'Name="fixture"', path("StgFilePath", archive), "Point(onError)", out("onError"))
    node("SStorage_DS", 51, 'Name="source"', path("StgFilePath", merge_source))
    store = 'SStorage_DS="fixture"'
    node("STG_CreateFolder", 52, store)
    node("STG_AddFileTo", 53, store, link("SrcStream", 22, "Stream"), out("onAddFileTo"))
    node("STG_ExtractFileFrom", 54, store, link("onExtractFileFrom", 23, "doConvert"))
    node("STG_Exists", 55, store, out("onExists"))
    node("STG_GetSize", 56, store, out("onGetSize"))
    node("STG_CopyTo", 57, store, link("InCopyToPath", 65, "Value"))
    node("STG_MoveTo", 58, store, link("InMoveToPath", 66, "Value"))
    node("STG_Rename", 59, store, link("NewName", 67, "Value"))
    node("STG_Delete", 60, store)
    node("STG_Enumerator", 61, store, link("onInPathEnum", 62, "doString"))
    add("FormatStr", 62, 'Mask="%2"', out("onFString"))
    node("STG_Pack", 63, store, path("PackStgPath", archive))
    node("STG_Merge", 64, store, path("MergeSrcStgPath", merge_source), path("MergeDstStgPath", archive))
    add("Memory", 65, "Default=String(копия)")
    add("Memory", 66, "Default=String(папка/копия)")
    add("Memory", 67, "Default=String(новый)")
    node("STG_AddFileTo", 68, 'SStorage_DS="source"', link("SrcStream", 22, "Stream"))
    call(50, "doOpenStorage")
    call(51, "doOpenStorage")
    call(52, "doCreateFolder", "Data=String(папка)")
    call(53, "doAddFileTo", "Data=String(папка/файл)", ("10",))
    call(54, "doExtractFileFrom", "Data=String(папка/файл)", ("поток",))
    call(55, "doExists", "Data=String(папка/файл)", ("1",))
    call(56, "doGetSize", "Data=String(папка)", ("10",))
    call(57, "doCopyTo", "Data=String(папка/файл)")
    call(58, "doMoveTo", "Data=String(копия)")
    call(59, "doRename", "Data=String(папка/копия)")
    call(60, "doDelete", "Data=String(папка/файл)")
    call(61, "doInPathEnum", "Data=String(папка)", ("новый",))
    call(68, "doAddFileTo", "Data=String(добавлено)")
    call(64, "doMerge")
    call(63, "doPack")
    call(50, "doCloseStorage")
    call(50, "doOpenStorage")
    call(54, "doExtractFileFrom", "Data=String(добавлено)", ("поток",))

    node("FileSecurity", 71, path("FileName", original), link("onGetFileSecurity", 72, "doGetOwner"))
    node("FSOwner", 72, link("onGetOwner", 73, "doConvert"))
    node("SIDConvertor", 73, link("onConvert", 74, "doConvert"))
    node("SIDConvertor", 74, "Mode=1", link("onConvert", 75, "doGetInfo"))
    node("SIDInfo", 75, link("onGetInfo", 76, "doLength"))
    add("Length", 76, out("onLength"))
    call(71, "doGetFileSecurity", expected=("account length",))

    watched = work / "watch"
    watched.mkdir()
    before = watched / "before.txt"
    after = watched / "after.txt"
    before.write_text("rename", encoding="utf-8")
    node("DirectoryChanges", 80, path("DirName", watched), "Flags=1", link("onChange", 85, "doEvent1"))
    add("FormatStr", 82, 'Mask="%1 -> %2"', link("Str1", 83, "Part"), link("Str2", 84, "Part"), out("onFString"))
    # Split the path before forwarding the two names, independent of OS separators.
    node("FilePartElm", 83, "Point(Part)", link("FileName", 80, "OldFileName"))
    node("FilePartElm", 84, "Point(Part)", link("FileName", 80, "NewFileName"))
    scheme.hub(85, (3, "doAdd"), (83, "doPart"), (84, "doPart"), (82, "doString"), (3, "doSave"), (1, "doClose"))
    add("Timer", 86, "Interval=250", "AutoStop=1", link("onTimer", 87, "doMove"))
    node("FileTools", 87, path("FileName", before), path("NewFileName", after))
    add("Timer", 88, "Interval=3500", "AutoStop=1", link("onTimer", 89, "doEvent1"))
    scheme.hub(89, (3, "doSave"), (1, "doClose"))
    call(80, "doStartWatch", expected=("5", "before.txt -> after.txt"))
    for offset in range(0, len(commands), 24):
        current = 4 + offset // 24
        chunk = commands[offset:offset + 24]
        if offset + 24 < len(commands):
            chunk.append((current + 1, "doEvent1"))
        scheme.hub(current, *chunk)
    for index, name in enumerate(PALETTE, 300):
        if not name.startswith("*") and name not in declared:
            add(name, index)

    design = work / "files.sha"
    binary = work / ("files.exe" if os.name == "nt" else "files")
    design.write_text(scheme.text(), encoding="utf-8")
    env = {**os.environ, "QT_QPA_PLATFORM": "offscreen"}
    result = subprocess.run([hiasm, "--build", design, binary], env=env, capture_output=True, timeout=180)
    assert result.returncode == 0, (result.stdout + result.stderr).decode("utf-8", errors="replace")
    subprocess.run([binary], env=env, check=True, timeout=20)
    lines = log.read_text(encoding="utf-8-sig").splitlines()
    assert len(lines) == len(golden), (lines, golden)
    account = golden.index("account length")
    assert lines[account].isdigit() and int(lines[account]) > 0, lines[account]
    golden[account] = lines[account]
    assert lines == golden, list(zip(lines, golden))
    if os.name == "nt":
        assert archive.read_bytes().startswith(bytes.fromhex("D0CF11E0A1B11AE1"))
    else:
        assert archive.read_bytes().startswith(b"HIASMSTG\x01")
    assert copied.read_bytes() == original.read_bytes()
    assert mapped.read_bytes() == b"A123456789"
    assert array_file.read_bytes() == struct.pack("<I", 10) + original.read_bytes()
    assert zlib.decompress(archive_zlib.read_bytes()[4:]) == original.read_bytes()
    assert archive_lzh.read_bytes()[:4] == struct.pack("<I", 10)
    import lzma
    assert lzma.decompress(archive_lzma.read_bytes(), format=lzma.FORMAT_ALONE) == original.read_bytes()


if __name__ == "__main__":
    verify_catalog(Path(sys.argv[2]))
    with TemporaryDirectory(prefix="hiasm-files-") as directory:
        exercise(Path(sys.argv[1]), Path(directory))
