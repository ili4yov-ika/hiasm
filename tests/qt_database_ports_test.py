"""Exercise the native DataBase palette with isolated local databases."""

import os
from contextlib import closing
from pathlib import Path
import sqlite3
import subprocess
import sys
from tempfile import TemporaryDirectory

from qt_package_ports_test import Scheme


PORTS = (
    "MSSQL DataGrid dbMySQL dbMySQL_Query dbMySQL_Databases dbMySQL_Tables dbMySQL_Exec "
    "SQLite_DB SQLite_Query SQLite_Exec SQLite_QueryScalar ODBC dbMySQL_ShowQuery OLEdb OLEdb_Query "
    "OLEdb_Session DS_SQLite DS_OLEDB DS_ODBC DS_MySQL DSC_Query DSC_Exec DSC_QueryScalar"
).split()


def verify_catalog(root):
    with sqlite3.connect(":memory:") as catalog:
        catalog.executescript((root / "packs/cpp/elements.sql").read_text(encoding="utf-8-sig"))
        rows = [name for name, in catalog.execute(
            "SELECT e.name FROM elements e JOIN groups g ON e.tab=g.id WHERE g.name='DataBase' ORDER BY e.pos"
        )]
        assert [name for name in rows if not name.startswith("*")] == PORTS, rows
        assert [name for name in rows if name.startswith("*")] == [
            "*DataBase_MSSQL", "*DataBase_MySQL", "*DataBase_SQLite", "*DataBase_ODBC",
            "*DataBase_\u041f\u0440\u043e\u0447\u0435\u0435", "*DataBase_OLE DB", "*DataBase_Data Source",
        ], rows
        assert not catalog.execute("SELECT 1 FROM planned_elements WHERE group_name='DataBase'").fetchall()


def sqlite_fixture(build, work):
    database, result, incoming, outgoing, table = (
        work / name for name in ("fixture.sqlite", "log.txt", "payload.bin", "read.bin", "table.txt")
    )
    payload = b"\x00\x01'\xfeabc\x00"
    incoming.write_bytes(payload)
    with closing(sqlite3.connect(database)) as db, db:
        db.execute("CREATE TABLE sample (title TEXT, data BLOB)")

    scheme = Scheme()
    add, link, hub = scheme.add, scheme.link, scheme.hub
    add("MainForm", 1)
    add("Timer", 2, "Interval=30", "AutoStop=1", link("onTimer", 3, "doOpen"))
    add("Timer", 30, "Interval=6000", "AutoStop=1", link("onTimer", 1, "doClose"))
    add("FileStream", 3, f'FileName="{incoming.as_posix()}"', link("onLoad", 4, "doOpen"))
    add("SQLite_DB", 4, link("FileName", 5, "Text"), link("onOpen", 6, "doExec"), link("onError", 8, "doAdd"))
    add("Edit", 5, f'Text="{database.as_posix()}"')
    add("dbMySQL_Exec", 6, link("dbHandle", 4, "dbHandle"), link("QueryText", 7, "Text"),
        link("BlobData", 3, "Stream"), link("onGetBlob", 8, "doAdd"),
        link("onResult", 9, "doEvent1"), link("onError", 8, "doAdd"))
    add("Edit", 7, 'Text="INSERT INTO sample VALUES (\'literal :unchanged\', :payload) /* :comment */"')
    add("Memo", 8, f'FileName="{result.as_posix()}"')
    hub(9, (10, "doQuery"), (11, "doRefresh"), (12, "doData"), (13, "doQuery"))
    add("SQLite_Query", 10, "Point(Query)", 'SQL="SELECT title,data FROM sample"', link("dbHandle", 4, "dbHandle"),
        link("onColumns", 8, "doAdd"), link("onQuery", 8, "doAdd"), link("onError", 8, "doAdd"))
    add("DataGrid", 11, "Point(RowCount)", link("Query", 10, "Query"))
    add("DoData", 12, link("Data", 11, "RowCount"), link("onEventData", 8, "doAdd"))
    add("dbMySQL_Query", 13, "BlobIndex=1", "Point(Blob)", link("dbHandle", 4, "dbHandle"),
        link("QueryText", 16, "Text"), link("onResult", 17, "doEvent1"), link("onError", 8, "doAdd"))
    add("dbMySQL_ShowQuery", 14, link("Rows", 13, "Rows"), link("Fields", 13, "Fields"),
        link("StringTable", 15, "StringTable"))
    add("StringTable", 15, "Point(StringTable)", f'FileName="{table.as_posix()}"')
    add("Edit", 16, 'Text="SELECT title,data FROM sample"')
    hub(17, (14, "doShow"), (15, "doSave"), (18, "doData"), (19, "doOpen"), (8, "doSave"), (1, "doClose"))
    add("DoData", 18, link("Data", 13, "Blob"), link("onEventData", 20, "doCopyFromStream"))
    add("DS_SQLite", 19, 'Name="fixture"', link("FileName", 5, "Text"), link("onOpen", 21, "doQuery"))
    add("FileStream", 20, "Point(doCopyFromStream)", "Mode=1", "AutoCopy=0", f'FileName="{outgoing.as_posix()}"')
    add("DSC_QueryScalar", 21, 'DSManager="fixture"', 'SQL="SELECT COUNT(*) + 40 FROM sample"',
        link("onQuery", 8, "doAdd"), link("onError", 8, "doAdd"))

    present = {"SQLite_DB", "SQLite_Query", "DataGrid", "dbMySQL_Query", "dbMySQL_Exec",
               "dbMySQL_ShowQuery", "DS_SQLite", "DSC_QueryScalar"}
    for index, name in enumerate(PORTS, 40):
        if name not in present:
            add(name, index)
    build("sqlite", scheme)
    with closing(sqlite3.connect(database)) as db:
        assert db.execute("SELECT title,data FROM sample").fetchall() == [("literal :unchanged", payload)]
    assert outgoing.read_bytes() == payload
    assert "literal :unchanged" in table.read_text(encoding="utf-8-sig")
    log = result.read_text(encoding="utf-8-sig").splitlines()
    assert log == ["payload", "title", "literal :unchanged", "1", "41"], log


def ado_and_odbc_fixture(build, work):
    # The Windows Data Shape provider can describe a recordset without an external server.
    if os.name != "nt":
        return
    import winreg
    try:
        with winreg.OpenKey(winreg.HKEY_CLASSES_ROOT, r"MSDataShape\CLSID"):
            pass
    except FileNotFoundError:
        print("Skipping ADO Data Shape because the provider is unavailable.")
        return

    result = work / "ado-log.txt"
    connection = "Provider=MSDataShape;Data Provider=NONE;"
    shape = "SHAPE APPEND NEW adInteger AS id, NEW adVarWChar(50) AS title"
    scheme = Scheme()
    add, link, hub = scheme.add, scheme.link, scheme.hub
    add("MainForm", 1)
    add("Timer", 2, "Interval=30", "AutoStop=1", link("onTimer", 3, "doEvent1"))
    add("Timer", 20, "Interval=6000", "AutoStop=1", link("onTimer", 1, "doClose"))
    hub(3, (4, "doOpen"), (7, "doOpen"), (10, "doOpen"), (14, "doList"), (9, "doSave"), (1, "doClose"))
    add("OLEdb", 4, f'Driver="{connection}"', "Point(onError)", link("onConnect", 5, "doCreate"),
        link("onError", 9, "doAdd"))
    add("OLEdb_Session", 5, "Point(onError)", link("onCreate", 6, "doQuery"), link("onError", 9, "doAdd"))
    add("OLEdb_Query", 6, f'Text="{shape}"', link("onColumns", 9, "doAdd"), link("onError", 9, "doAdd"))
    add("DS_OLEDB", 7, f'Driver="{connection}"', 'Name="ado"', "Point(onError)", link("onCreate", 8, "doQuery"),
        link("onError", 9, "doAdd"))
    add("DSC_Query", 8, f'SQL="{shape}"', 'DSManager="ado"', link("onColumns", 9, "doAdd"), link("onError", 9, "doAdd"))
    add("Memo", 9, f'FileName="{result.as_posix()}"')
    add("MSSQL", 10, f'ConnectionString="{connection}"', f'SQL="{shape}"',
        "Point(onOpen)", "Point(onQuery)", "Point(onError)", link("onOpen", 11, "doData"),
        link("onQuery", 13, "doEvent1"), link("onError", 9, "doAdd"))
    # The SQL work point consumes text, so dispatch the query from a text-producing element.
    add("DoData", 11, f"Data=String({shape})", link("onEventData", 10, "doQuery"))
    add("DataGrid", 12, "Point(ColumnCount)", link("Query", 10, "Query"))
    hub(13, (12, "doRefresh"), (16, "doData"))
    add("ODBC", 14, "Error=1", "Point(doList)", "Point(onError)", link("onStreamString", 15, "doData"),
        link("onError", 9, "doAdd"))
    add("DoData", 15, "Data=String(ODBC driver)", link("onEventData", 9, "doAdd"))
    add("DoData", 16, link("Data", 12, "ColumnCount"), link("onEventData", 9, "doAdd"))
    build("ado", scheme)
    log = result.read_text(encoding="utf-8-sig").splitlines()
    assert log[:3] == ["id", "id", "2"], log
    assert log[3:] and all(line == "ODBC driver" for line in log[3:]), log


def main():
    app, root = map(Path, sys.argv[1:3])
    verify_catalog(root)
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen")

    with TemporaryDirectory(prefix="hiasm-database-") as directory:
        work = Path(directory)

        def run(*command, timeout):
            result = subprocess.run(command, env=env, capture_output=True, timeout=timeout)
            if result.returncode:
                raise RuntimeError(f"{command}: exit code {result.returncode}\n" +
                                   (result.stdout + result.stderr).decode("utf-8", "replace"))

        def build(name, scheme):
            source = work / (name + ".sha")
            program = work / (name + (".exe" if os.name == "nt" else ""))
            source.write_text(scheme.text(), encoding="utf-8")
            run(app, "--build", source, program, timeout=120)
            run(program, timeout=15)

        sqlite_fixture(build, work)
        ado_and_odbc_fixture(build, work)


if __name__ == "__main__":
    main()
