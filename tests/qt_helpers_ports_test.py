"""Check the Helpers catalog and the runtime behavior of generated Qt schemes."""
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
from tempfile import TemporaryDirectory

from qt_tools_ports_test import Fixture, script_lines


def catalog(root):
    sections = (
        "*Helpers_Схема Translator Debug LineBreak LineBreakEx HubEx GetDataEx Version Check PointHint "
        "*Helpers_Дизайн InfoTip ViewSHA PictureTip LinkTip ImageMulti Shape "
        "*Helpers_Среда SDKBtn ScriptEvents AccessFTP"
    ).split()
    with sqlite3.connect(":memory:") as db:
        db.executescript((root / "packs/cpp/elements.sql").read_text(encoding="utf-8-sig"))
        rows = [name for name, in db.execute("SELECT name FROM elements WHERE tab=16 ORDER BY pos,id")]
        assert rows == sections, rows
        assert not db.execute("SELECT name FROM planned_elements WHERE group_name='Helpers'").fetchall()


def exercise(app, work):
    f = Fixture(work, "helpers")
    add, link, out, call, report = f.add, f.link, f.out, f.call, f.report
    add("Debug", 20, "EventDelay=0", "LogCount=1", 'UpName="Query"',
        link("onEvent", 101, "In"), link("Data", 26, "Var"))
    add("LineBreak", 21, 'Caption="stream"', "Primary=[101,65,84]", link("Out", 22, "doWork"))
    add("LineBreakEx", 22, 'Caption="shared"')
    add("LineBreakEx", 23, 'Caption="shared"', "Type=1", link("onEvent", 24, "Method"))
    add("PointHint", 24, link("Event", 25, "doWork"))
    add("Check", 25, link("onEvent", 29, "doWork2"))
    add("PointHint", 26, link("Data", 27, "Var3"))
    add("GetDataEx", 27, link("Data", 28, "Value"))
    add("Memory", 28, "Default=String(data)")
    add("HubEx", 29, out("onEvent"))
    add("Check", 30, "Check=1", out("onEvent"))
    call(20, "doEvent", "Integer(6)", "6")
    call(20, "doEvent", "Integer(7)", "7")
    call(30, "doWork", "Integer(99)")
    report(20, "Var", "data")
    add("InlineCode", 35, "WorkPoints=#7:Inspect|", "EventPoints=#4:Done|", "Code=" + script_lines(
        'auto *window = QApplication::activeWindow();',
        'auto *monitor = window && window->objectName() == "hiasmDebugMonitor" ? window : nullptr;',
        'for (auto *widget : QApplication::topLevelWidgets()) if (widget->objectName() == "hiasmDebugMonitor") monitor = widget;',
        'auto *table = monitor ? monitor->findChild<QTreeWidget *>() : nullptr;',
        'if (!table || table->topLevelItemCount() != 3) { emitEvent("Done", 0); return {}; }',
        'const auto *event = table->topLevelItem(0);',
        'const auto *value = table->topLevelItem(1);',
        'const auto log = event->data(0, Qt::UserRole).toStringList();',
        'const bool metadata = QCoreApplication::applicationVersion() == "1.2.3.4" &&',
        '    QCoreApplication::applicationName() == "helpers-test";',
        'emitEvent("Done", int(metadata && event->text(1) == "7" && event->text(3) == "2" &&',
        '    value->text(1) == "data" && log.size() == 1 && log.first().endsWith("7")));'),
        out("Done"))
    call(35, "Inspect", None, "1")
    add("Translator", 32, 'Lang="ru"', 'LangWords=[\'Label\'="Ярлык",\'hello\'="привет"]',
        "Place=1", 'Key="settings.ini"', 'Section="Language"', 'Value="current"', 'LangsDir="lang"')
    add("Label", 33, "MakeTrans(Caption)")
    report(33, "Caption", "Ярлык")
    add("StrCat", 34, 'Str1="hello"', "MakeTrans(Str1)", out("onStrCat"))
    call(34, "doStrCat", None, "привет")
    add("Version", 36, 'Version="1.2.3.4"', 'Description="Проверка Helpers"', 'InternalName="helpers-test"',
        'E-mail="support@example.org"')
    (work / "settings.ini").write_text("[Language]\ncurrent=ru\n", encoding="utf-8")
    (work / "lang").mkdir()
    (work / "lang/de.lng").write_bytes("Label|Метка\nhello=Hallo\n".encode("cp1251"))
    f.finish(app, work, "helpers")
    program = work / ("helpers.exe" if os.name == "nt" else "helpers")
    f.log.unlink()
    (work / "settings.ini").write_text("[Language]\ncurrent=de\n", encoding="utf-8")
    subprocess.run([program], env=dict(os.environ, QT_QPA_PLATFORM="offscreen"), check=True, timeout=25)
    assert f.log.read_text(encoding="utf-8-sig").splitlines() == f.expected[:-2] + ["Метка", "Hallo"]
    if os.name == "nt":
        check_windows_version(program)


def check_windows_version(program):
    from ctypes import byref, create_string_buffer, c_uint, c_void_p, windll, wstring_at
    handle = c_uint()
    size = windll.version.GetFileVersionInfoSizeW(str(program), byref(handle))
    assert size > 0
    data = create_string_buffer(size)
    assert windll.version.GetFileVersionInfoW(str(program), 0, size, data)
    for name, expected in (("FileVersion", "1.2.3.4"), ("FileDescription", "Проверка Helpers"),
                           ("InternalName", "helpers-test"), ("Comments", "support@example.org")):
        pointer, length = c_void_p(), c_uint()
        assert windll.version.VerQueryValueW(data, f"\\StringFileInfo\\040904b0\\{name}", byref(pointer), byref(length))
        assert wstring_at(pointer.value) == expected, name


if __name__ == "__main__":
    catalog(Path(sys.argv[2]))
    with TemporaryDirectory(prefix="hiasm-helpers-") as directory:
        exercise(Path(sys.argv[1]), Path(directory))
