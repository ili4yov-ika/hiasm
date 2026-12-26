"""Verify export, update, startup translation and runtime loading of TS and QM catalogs."""

import json
import os
from pathlib import Path
import re
import sqlite3
import subprocess
import sys
from tempfile import TemporaryDirectory
import xml.etree.ElementTree as ET

from qt_package_ports_test import Scheme


def fixture(work):
    s = Scheme()
    add, link = s.add, s.link
    log, ts, qm, bad = (work / name for name in ("log.txt", "project.ts", "project.de.qm", "bad.ts"))
    bad.write_text("<not-a-catalog/>", encoding="utf-8")
    add("MainForm", 1, 'Caption="Localization test"')
    add("Label", 2, 'Caption="Ready & <start>"')
    add("TsExport", 3, 'FileName="./project"', 'FileName$Relative=1', 'Language="de"')
    add("TranslationCatalog", 4, f'FileName="{ts.as_posix()}"', link("onError", 14, "doData"))
    add("TranslateText", 5, 'Source="Open"', 'Context="Items"', 'Disambiguation="verb"',
        link("onText", 8, "doAdd"))
    add("TranslateText", 6, 'Source="%n file(s)"', 'Context="Items"', "Number=2", link("onText", 8, "doAdd"))
    add("TranslateText", 7, 'Source="Draft"', 'Context="Items"', link("onText", 8, "doAdd"))
    add("Memo", 8, f'FileName="{log.as_posix()}"')
    add("DoData", 9, link("Data", 2, "Caption"), link("onEventData", 8, "doAdd"))
    add("Timer", 10, "Interval=25", "AutoStop=1", link("onTimer", 11, "doEvent1"))
    s.hub(11, (3, "doExport"), (9, "doData"), (5, "doTranslate"), (7, "doTranslate"),
          (12, "doData"), (6, "doTranslate"), (13, "doData"), (5, "doTranslate"),
          (27, "Check"), (4, "doClear"), (5, "doTranslate"), (20, "Russian"), (31, "doLoad"),
          (4, "doClear"), (32, "doImport"), (8, "doSave"), (23, "doEvent1"), (1, "doClose"))
    add("DoData", 12, f"Data=String({qm.as_posix()})", link("onEventData", 4, "doLoad"))
    add("DoData", 13, f"Data=String({bad.as_posix()})", link("onEventData", 4, "doLoad"))
    add("DoData", 14, "Data=String(load error)", link("onEventData", 8, "doAdd"))
    add("MultiElement", 15)
    s.nodes.extend(["BEGIN_SDK", "Add(EditMulti,16,14,14)", "{", "}", "Add(Label,17,50,45)", "{",
                    ' Caption="Nested"', "}", "END_SDK"])
    add("Edit", 18, 'Text="Search by name"')
    add("ComboBox", 19, 'Strings=#5:Small|5:Large|')
    add("InlineCode", 20, "WorkPoints=#7:English|6:German|7:Russian|",
        'Code=QLocale::setDefault(QLocale(point == "German" ? "de_DE" : point == "Russian" ? "ru_RU" : "en_US"));')
    for node, name in [(21, "auto-ru.ts"), (22, "auto-de.ts")]:
        add("TsExport", node, f'FileName="{(work / name).as_posix()}"')
    s.hub(23, (20, "English"), (21, "doExport"), (20, "German"), (22, "doExport"))
    add("ToolBar", 24, "Buttons=['^+!Open project=Open an existing project'=[],'-'=[]]")
    add("ODialog", 25, 'Title="Select a document"', 'Filter="Text documents||*.txt||All files||*.*"')
    add("Menu", 26, "Menu=#4:File|4:Open|")
    def lines(*rows):
        return "#" + "".join(f"{len(row)}:{row}|" for row in rows)

    add("InlineCode", 27, "WorkPoints=#5:Check|", "EventPoints=#8:Observed|", "Code=" + lines(
        'for (auto *window : QApplication::topLevelWidgets()) {',
        '  auto *button = window->findChild<QObject *>("CommandLinkButton28");',
        '  auto *toolbar = window->findChild<QWidget *>("ToolBar24");',
        '  if (!button || !toolbar) continue;',
        '  const auto tool = toolbar->findChild<QToolButton *>();',
        '  emitEvent("Observed", button->property("text").toString() + "/" + tool->text());',
        '  break;', '}', 'return {};'), link("Observed", 8, "doAdd"))
    add("CommandLinkButton", 28, 'Caption="Open project"', 'Description="Open an existing project"')
    add("TranslationCatalog", 31, 'AutoLoad=1', link("onLoaded", 8, "doAdd"), link("onError", 8, "doAdd"))
    import_path = os.path.join(".", "locale", "demo_ru.ts")
    add("TsImport", 32, f'FileName="{import_path}"', 'FileName$Relative=1',
        link("onImport", 8, "doAdd"), link("onError", 8, "doAdd"))
    return s.text(), log, ts, qm


def entries(root):
    return {(context.findtext("name"), message.findtext("source"), message.findtext("comment", "")): message
            for context in root.findall("context") for message in context.findall("message")}


def audit_palettes(root):
    for name in ("_base", "cpp", "fasm2", "modules", "web"):
        package = root / "packs" / name
        texts = json.loads((package / "lang/palette.json").read_text(encoding="utf-8"))
        with sqlite3.connect(":memory:") as db:
            db.executescript((package / "elements.sql").read_text(encoding="utf-8-sig"))
            groups = {name for name, in db.execute("SELECT name FROM groups WHERE name<>''")}
            members = {name for name, in db.execute("SELECT e.name FROM elements e JOIN groups g ON e.tab=g.id WHERE g.name<>''")}
        assert texts.keys() == {"groups", "sections", "hints"}, name
        assert set(texts["groups"]) == groups, name
        if "Core" in groups:
            assert texts["groups"]["Core"] == ["Core", "Core"], name
        assert set(texts["sections"]) == {item for item in members if item.startswith("*")}, name
        entry_points = set()
        for template in (package / "new").glob("*.sha"):
            entry = re.search(rb"^Add\(([^,]+),", template.read_bytes(), re.MULTILINE)
            if entry:
                entry_points.add(entry[1].decode("ascii"))
        assert set(texts["hints"]) == entry_points | {item for item in members if not item.startswith("*")}, name
        for category in texts.values():
            for key, (english, russian) in category.items():
                assert english.strip() and russian.strip() and not re.search("[А-Яа-яЁё]", english), (name, key)


def audit_example_languages(root):
    for name in ("_base", "cpp", "fasm2", "modules", "web"):
        package = root / "packs" / name
        english = package / "example"
        russian = package / "lang/ru/example"
        relative = {path.relative_to(english) for path in english.rglob("*.sha")}
        localized = {path.relative_to(russian) for path in russian.rglob("*.sha")}
        assert relative and relative == localized, (name, relative - localized, localized - relative)
        for path in relative:
            entries = [re.search(rb"(?m)^(?:\xef\xbb\xbf)?Make\(([^)]+)\)", (directory / path).read_bytes())
                       for directory in (english, russian)]
            if all(entries):
                assert entries[0][1].lower() == entries[1][1].lower(), (name, path)


def main():
    app, root, lrelease = (Path(arg).resolve() for arg in sys.argv[1:4])
    audit_palettes(root)
    audit_example_languages(root)
    with sqlite3.connect(":memory:") as db:
        db.executescript((root / "packs/cpp/elements.sql").read_text(encoding="utf-8-sig"))
        names = db.execute("SELECT e.name FROM elements e JOIN groups g ON e.tab=g.id "
                           "WHERE g.name='Localization' ORDER BY e.pos").fetchall()
        widgets = [name for name, in db.execute("SELECT name FROM elements WHERE tab=1 AND name NOT LIKE '*%' ORDER BY pos")]
        assert widgets[widgets.index("CalendarWidget") + 1] == "VideoPlayer"
        assert all((root / f"packs/cpp/lang/ru/conf/{name}.lang").is_file() for name in widgets)
    assert names == [("TsExport",), ("TranslationCatalog",), ("TranslateText",), ("TsImport",)]
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
    env["PATH"] = str(app.parent) + os.pathsep + str(lrelease.parent) + os.pathsep + env.get("PATH", "")

    def run(*command, timeout=20, cwd=None):
        result = subprocess.run(command, env=env, cwd=cwd, capture_output=True, timeout=timeout)
        if result.returncode:
            raise RuntimeError(f"{command}: " + (result.stdout + result.stderr).decode("utf-8", "replace"))

    with TemporaryDirectory(prefix="hiasm-linguist-") as workdir:
        work = Path(workdir)
        text, log, ts, qm = fixture(work)
        source = work / "localization.sha"
        source.write_text(text, encoding="utf-8")
        program = work / "bin" / ("localization.exe" if os.name == "nt" else "localization")
        program.parent.mkdir()
        locale = work / "locale"
        locale.mkdir()
        (locale / "demo_ru.ts").write_bytes((root / "packs/cpp/lang/ru/widgets.ts").read_bytes())
        run(app, "--build", source, program, timeout=160)
        run(program, cwd=work)
        output = log.read_text(encoding="utf-8-sig").splitlines()
        assert output == ["Ready & <start>", "Open", "Draft", "load error", "2 file(s)", "load error",
                          "Open", "Open project/Open project", "Open", "ru", "ru"], output

        document = ET.parse(ts)
        catalog = document.getroot()
        assert catalog.attrib == {"version": "2.1", "language": "de", "sourcelanguage": "en"}, catalog.attrib
        rows = entries(catalog)
        assert set(rows) == {("HiAsmProject", "Ready & <start>", ""), ("HiAsmProject", "Nested", ""),
                             ("HiAsmProject", "Localization test", ""), ("HiAsmProject", "Search by name", ""),
                             ("HiAsmProject", "Small\nLarge", ""), ("HiAsmProject", "ComboBox", ""),
                             ("HiAsmProject", "Open project", ""), ("HiAsmProject", "Open an existing project", ""),
                             ("HiAsmProject", "Select a document", ""), ("HiAsmProject", "Text documents", ""),
                             ("HiAsmProject", "All files", ""), ("HiAsmProject", "File\nOpen", ""),
                             ("Items", "Open", "verb"), ("Items", "Draft", ""), ("Items", "%n file(s)", "")}, rows
        for file_name, language in [("auto-ru.ts", "ru"), ("auto-de.ts", "de_DE")]:
            automatic = ET.parse(work / file_name).getroot()
            assert automatic.attrib == {"version": "2.1", "language": language, "sourcelanguage": "en"}, automatic.attrib
            assert set(entries(automatic)) == set(rows)
            if language == "ru":
                assert entries(automatic)[("HiAsmProject", "Open project", "")].findtext("translation") == "Открыть проект"
        ready = ("HiAsmProject", "Ready & <start>", "")
        verb = ("Items", "Open", "verb")
        plural = rows[("Items", "%n file(s)", "")]
        assert plural.get("numerus") == "yes" and plural.find("translation/numerusform") is not None
        for key, translation in [(ready, "Bereit & <Start>"), (verb, "Öffnen"),
                                 (("HiAsmProject", "Open project", ""), "Projekt öffnen")]:
            element = rows[key].find("translation")
            element.attrib.clear()
            element.text = translation
        ET.SubElement(rows[verb], "translatorcomment").text = "Action, not adjective"
        rows[("Items", "Draft", "")].find("translation").text = "Entwurf"
        translated_plural = plural.find("translation")
        translated_plural.clear()
        for form in ("%n Datei", "%n Dateien"):
            ET.SubElement(translated_plural, "numerusform").text = form
        document.write(ts, encoding="utf-8", xml_declaration=True)
        run(lrelease, "-nounfinished", ts, "-qm", qm)
        run(program, cwd=work)
        output = log.read_text(encoding="utf-8-sig").splitlines()
        assert output == ["Bereit & <Start>", "Öffnen", "Draft", "2 Dateien", "load error", "Öffnen",
                          "Projekt öffnen/Projekt öffnen", "Open", "ru", "ru"], output
        updated = entries(ET.parse(ts).getroot())
        assert updated[ready].findtext("translation") == "Bereit & <Start>"
        assert updated[verb].findtext("translatorcomment") == "Action, not adjective"
        assert [node.text for node in updated[("Items", "%n file(s)", "")].findall("translation/numerusform")] == [
            "%n Datei", "%n Dateien"]

        extra = text + 'Add(Label,30,20,20)\n{\n Caption="Added"\n MakeTrans(Caption)\n}\n'
        for name in ("TsExport", "TranslationCatalog", "TranslateText"):
            extra = extra.replace(f"Add({name},", f"Add(Qt{name},")
        extra = extra.replace(f'FileName="{ts.as_posix()}"', f'NameFile="{ts.as_posix()}"')
        extra = extra.replace("AutoLoad=1", f'AutoLoad=1\n NameDir="{os.path.join(".", "locale")}"\n NameDir$Relative=1')
        source.write_text(extra, encoding="utf-8")
        run(app, "--build", source, program, timeout=160)
        run(program, cwd=work)
        assert log.read_text(encoding="utf-8-sig").splitlines() == output
        updated = entries(ET.parse(ts).getroot())
        assert updated[ready].findtext("translation") == "Bereit & <Start>"
        assert updated[("HiAsmProject", "Added", "")].find("translation").get("type") == "unfinished"


if __name__ == "__main__":
    main()
