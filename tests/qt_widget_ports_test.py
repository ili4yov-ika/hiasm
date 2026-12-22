"""Exercise compound and writable ports through the public Qt scheme compiler."""
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory
from zlib import compress


def check_form_themes(run, app, work):
    scheme = work / "forms.sha"
    program = work / ("forms.exe" if os.name == "nt" else "forms")
    handler = """
auto windowNamed = [](const QString &name) -> QWidget * {
    for (auto *window : QApplication::topLevelWidgets())
        if (window->objectName() == name) return window;
    return nullptr;
};
auto *main = windowNamed(QStringLiteral("MainForm1"));
auto *light = windowNamed(QStringLiteral("MainForm5"));
auto *system = windowNamed(QStringLiteral("MainForm8"));
auto *darkButton = main ? main->findChild<QPushButton *>("Button2") : nullptr;
auto *lightButton = light ? light->findChild<QPushButton *>("Button6") : nullptr;
const bool ok = main && light && system && darkButton && lightButton &&
    main->palette().color(QPalette::Window).lightness() < 128 &&
    light->palette().color(QPalette::Window).lightness() > 128 &&
    system->palette().color(QPalette::Window) == QApplication::palette().color(QPalette::Window) &&
    darkButton->palette().color(QPalette::Button) == QColor("#102030") &&
    lightButton->palette().color(QPalette::Button) == QColor("#F0E0A0");
QCoreApplication::exit(ok ? 0 : 1);
"""
    encoded = "#" + "".join(f"{len(line)}:{line}|" for line in handler.strip().splitlines())
    scheme.write_text("""Make(cpp)
Add(MainForm,1,0,0)
{
 Theme=2
 link(onCreate,9:doCheck,[])
}
Add(Button,2,20,20)
{
 Color=#F0E0A0
 Color.Dark=#102030
}
Add(ChildForm,3,40,20)
{
 Theme=1
}
BEGIN_SDK
Add(EditMulti,4,0,0)
{
}
Add(MainForm,5,0,0)
{
}
Add(Button,6,20,20)
{
 Color=#F0E0A0
 Color.Dark=#102030
}
END_SDK
Add(ChildForm,7,40,40)
{
 Theme=2
}
BEGIN_SDK
Add(EditMulti,10,0,0)
{
}
Add(MainForm,8,0,0)
{
 Theme=0
}
END_SDK
Add(InlineCode,9,80,40)
{
 WorkPoints=#7:doCheck|
 Code=""" + encoded + "\n}\n", encoding="utf-8")
    run(app, "--build", scheme, program)
    run(program)


def check_designer_widgets(run, app, work):
    scheme = work / "designer.sha"
    program = work / ("designer.exe" if os.name == "nt" else "designer")
    elements = ["Make(cpp)"]

    def add(name, index, *properties):
        elements.extend((f"Add({name},{index},0,0)", "{", *properties, "}"))

    def lines(*values):
        return "#" + "".join(f"{len(value)}:{value}|" for value in values)

    def page_container(name, index):
        selected = 'Selected="Second"' if name == "ToolBox" else 'Selected="First"'
        add(name, index, "Childrens=" + lines("First", "Second"), selected)
        for page in range(3):
            elements.append("BEGIN_SDK")
            add("EditPolyMulti", index + page + 1, "WorkCount=" + lines("##select"),
                "VarCount=" + lines("##name"))
            if page:
                add("PagePanel", index + 3 + page, f'Caption="Page {page}"')
            elements.append("END_SDK")

    add("MainForm", 1, "link(onCreate,50:doEvent1,[])")
    add("ToolButton", 2, 'Caption="Tools"', "Checkable=1", "Checked=1")
    add("CommandLinkButton", 3, 'Description="Details"')
    add("DialogButtonBox", 4, 'Buttons="Yes;No"')
    add("ListView", 5, "Items=" + lines("One", "Two"))
    add("ModelTreeView", 6, "Items=" + lines("Parent", "\tChild"))
    add("TableView", 7, "Items=" + lines("First\tSecond", "Third\tFourth"))
    add("ColumnView", 8, "Items=" + lines("Level 1", "\tLevel 2"))
    add("UndoView", 9, "link(onUndo,70:doUndo,[])", "link(onRedo,70:doRedo,[])")
    add("Frame", 10, "Shape=5")
    add("MdiArea", 11)
    add("DockWidget", 12, "Content=DockContents")
    add("FontComboBox", 13, "Filter=2")
    add("DoubleSpinBox", 14, "Value=1.25", "Decimals=3")
    add("TimeEdit", 15, 'Value="12:34:56"')
    add("DateEdit", 16, 'Value="2025-01-02"')
    add("DateTimeEdit", 17, 'Value="2025-02-03T04:05:06"')
    add("Dial", 18, "link(onChange,70:doDial,[])")
    add("KeySequenceEdit", 19, 'Sequence="Ctrl+K, Ctrl+R"')
    add("TextBrowser", 20, "Html=" + lines("<b>Hello</b>"))
    add("GraphicsView", 21, "Items=" + lines("Scene text"))
    add("CalendarWidget", 22, 'Value="2025-03-04"')
    add("LCDNumber", 23, "Value=12.5")
    add("OpenGLWidget", 24, "Visible=1")
    add("Panel", 25, 'Name="DockContents"')
    add("Panel", 26, 'Name="MdiContents"')
    page_container("ToolBox", 30)
    page_container("StackedWidget", 40)
    add("DockWidget", 80, "Area=1", "Width=145", "Content=DockContents", "link(onEvent1,70:doDockClick,[])")
    elements.append("BEGIN_SDK")
    add("EditMulti", 81, "WorkCount=1", "EventCount=1", "VarCount=1",
        "link(doWork1,83:doCaption,[])", "link(Var1,84:Text,[])")
    add("DockContent", 82)
    add("Button", 83, "Top=20", "link(onClick,81:onEvent1,[])")
    add("Edit", 84, 'Text="Inside the dock"')
    elements.append("END_SDK")
    actions = [
        "51:doData", "52:doData", "53:doData", "9:doUndo", "9:doRedo",
        "54:doData", "55:doData", "56:doData", "57:doData", "58:doData", "70:doCheck",
    ]
    add("Hub", 50, f"OutCount={len(actions)}",
        *(f"link(onEvent{i},{target},[])" for i, target in enumerate(actions, 1)))
    for index, value, target in (
        (51, "String(MdiContents)", "11:doAddWindow"),
        (52, "Integer(42)", "18:doValue"),
        (53, "String(History action)", "9:doPush"),
        (54, "String(0;0;20;20)", "21:doAddRect"),
        (55, "Integer(1)", "40:##select"),
        (56, "String(2025-06-07)", "16:doValue"),
        (57, "String(Nested button)", "80:doWork1"),
        (58, "String(Nested dock)", "80:doCaption"),
    ):
        add("DoData", index, f"Data={value}", f"link(onEventData,{target},[])")

    handler = """
if (point == "doDockClick") {
    qApp->setProperty("dockButtonClicked", true);
    return {};
}
if (point != "doCheck") {
    qApp->setProperty(point.toLatin1(), data);
    return {};
}
auto *main = qobject_cast<QWidget *>(script->parent());
int failures = 0;
const auto expect = [&](bool ok, const char *check) {
    if (!ok) { qWarning("%s", check); ++failures; }
};
auto *tool = main->findChild<QToolButton *>("ToolButton2");
auto *command = main->findChild<QCommandLinkButton *>("CommandLinkButton3");
auto *box = main->findChild<QDialogButtonBox *>("DialogButtonBox4");
expect(tool && tool->isChecked() && command && command->description() == "Details" &&
       box && box->standardButtons() == (QDialogButtonBox::Yes | QDialogButtonBox::No), "Buttons");
auto *list = main->findChild<QListView *>("ListView5");
auto *tree = main->findChild<QTreeView *>("ModelTreeView6");
auto *table = main->findChild<QTableView *>("TableView7");
auto *column = main->findChild<QColumnView *>("ColumnView8");
expect(list && list->model()->rowCount() == 2, "List rows");
expect(tree && tree->model()->index(0, 0, tree->model()->index(0, 0)).data().toString() == "Child", "Tree rows");
expect(table && table->model()->index(1, 1).data().toString() == "Fourth", "Table columns");
expect(column && column->model()->rowCount(column->model()->index(0, 0)) == 1, "Column hierarchy");
auto *history = main->findChild<QUndoView *>("UndoView9");
expect(history && history->stack()->index() == 1 && qApp->property("doUndo").toString() == "History action" &&
       qApp->property("doRedo").toString() == "History action", "Undo/redo emits original label");
auto *frame = main->findChild<QFrame *>("Frame10");
auto *mdi = main->findChild<QMdiArea *>("MdiArea11");
auto *oldHost = main->findChild<QMainWindow *>("DockWidget12");
auto *dock = oldHost ? oldHost->findChild<QDockWidget *>() : nullptr;
expect(frame && frame->frameShape() == QFrame::HLine, "Horizontal line");
expect(mdi && mdi->subWindowList().size() == 1 && mdi->subWindowList().first()->widget()->objectName() == "Panel26",
       "Named MDI content");
expect(dock && dock->widget() && dock->widget()->objectName() == "Panel25", "Named dock content");
auto *dockHost = main->findChild<QMainWindow *>("DockWidget80");
auto *nestedDock = dockHost ? dockHost->findChild<QDockWidget *>() : nullptr;
auto *nestedButton = nestedDock && nestedDock->widget() ? nestedDock->widget()->findChild<QPushButton *>("Button83") : nullptr;
expect(nestedButton && nestedButton->text() == "Nested button" && nestedDock->windowTitle() == "Nested dock",
       "Nested dock contents and work points");
expect(dockHost && !dockHost->isWindow() && dockHost->geometry().right() == main->contentsRect().right() &&
       dockHost->height() == main->contentsRect().height(), "Dock area");
expect(nestedDock && nestedDock->features().testFlag(QDockWidget::DockWidgetFloatable), "Floating at runtime");
if (nestedButton) nestedButton->click();
expect(qApp->property("dockButtonClicked").toBool() && readData("DockText").toString() == "Inside the dock",
       "Nested dock event and data points");
auto *fonts = main->findChild<QFontComboBox *>("FontComboBox13");
auto *spin = main->findChild<QDoubleSpinBox *>("DoubleSpinBox14");
auto *time = main->findChild<QTimeEdit *>("TimeEdit15");
auto *date = main->findChild<QDateEdit *>("DateEdit16");
auto *dateTime = main->findChild<QDateTimeEdit *>("DateTimeEdit17");
expect(fonts && fonts->fontFilters() == QFontComboBox::MonospacedFonts && spin && spin->value() == 1.25,
       "Font and decimal input");
expect(time && time->time() == QTime(12, 34, 56) && date && date->date() == QDate(2025, 6, 7) &&
       dateTime && dateTime->dateTime().time() == QTime(4, 5, 6), "Date and time input");
expect(qApp->property("doDial").toInt() == 42 && readData("DialValue").toInt() == 42 &&
       readData("DateValue").toString() == "2025-06-07", "Scheme event and data ports");
auto *keys = main->findChild<QKeySequenceEdit *>("KeySequenceEdit19");
auto *browser = main->findChild<QTextBrowser *>("TextBrowser20");
auto *scene = main->findChild<QGraphicsView *>("GraphicsView21");
auto *calendar = main->findChild<QCalendarWidget *>("CalendarWidget22");
auto *lcd = main->findChild<QLCDNumber *>("LCDNumber23");
expect(keys && keys->keySequence().count() == 2 && browser && browser->toPlainText() == "Hello" &&
       scene && scene->scene()->items().size() == 2, "Shortcut, document and graphics scene");
expect(calendar && calendar->selectedDate() == QDate(2025, 3, 4) && lcd && lcd->value() == 12.5 &&
       main->findChild<QOpenGLWidget *>("OpenGLWidget24"), "Calendar, LCD and OpenGL widget");
auto *toolbox = main->findChild<QToolBox *>("ToolBox30");
auto *stack = main->findChild<QStackedWidget *>("StackedWidget40");
expect(toolbox && toolbox->count() == 2 && toolbox->itemText(1) == "Page 2" &&
       toolbox->currentIndex() == 1 && stack && stack->count() == 2 &&
       stack->currentIndex() == 1 && readData("PageName").toString() == "Second", "Nested pages");
if (stack) stack->setCurrentIndex(0);
expect(readData("PageName").toString() == "First", "Page selected from the Qt widget");
QCoreApplication::exit(failures ? 1 : 0);
"""
    add("InlineCode", 70, "WorkPoints=" + lines("doCheck", "doDial", "doUndo", "doRedo", "doDockClick"),
        "DataPoints=" + lines("DialValue", "DateValue", "PageName", "DockText"), "link(DialValue,18:Value,[])",
        "link(DateValue,16:Value,[])", "link(PageName,40:##name,[])", "link(DockText,80:Var1,[])",
        "Code=" + lines(*handler.strip().splitlines()))
    scheme.write_text("\n".join(elements) + "\n", encoding="utf-8")
    run(app, "--build", scheme, program)
    run(program)


def main():
    app, root = map(Path, sys.argv[1:])
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_FORCE_STDERR_LOGGING="1")
    env["PATH"] = env.get("PATH", "") + os.pathsep + str(app.parent)

    def run(*args):
        result = subprocess.run(args, capture_output=True, env=env, timeout=120)
        if result.returncode:
            log = (result.stdout + result.stderr).decode("utf-8", "replace")
            raise RuntimeError(f"{args}: exit code {result.returncode}\n{log}")

    with TemporaryDirectory(prefix="hiasm-widget-ports-") as temp:
        work = Path(temp)
        scheme = work / "ports.sha"
        source = work / "ports.cpp"
        program = work / ("ports.exe" if os.name == "nt" else "ports")
        elements = ["Make(cpp)"]

        def add(name, element, *lines):
            elements.extend([f"Add({name},{element},{28 + element // 8 * 90},{28 + element % 8 * 42})",
                             "{", *(" " + line for line in lines), "}"])

        def data(element, value, target):
            add("DoData", element, f"Data={value}", f"link(onEventData,{target},[])")

        def file(name):
            return f'"{(work / name).as_posix()}"'

        def emit_tuple(element, values, target):
            data(element, f"String({';'.join(values)})", f"{element + 1}:doAdd")
            columns = "#" + "".join(f"1:{chr(65 + index)}|" for index in range(len(values)))
            add("StringTableMT", element + 1, f"Columns={columns}", "Point(doMT_EMatrix)",
                "Point(onMT_EMatrix)", f"link(onMT_EMatrix,{target},[])")
            data(element + 2, "Integer(-1)", f"{element + 1}:doMT_EMatrix")
            return [f"{element}:doData", f"{element + 2}:doData"]

        add("MainForm", 1, "Backend=1", "Color=#FFFFFF", "Color.Dark=#171C22", "link(onCreate,2:doEvent1,[])")
        actions = [
            "5:doGetCol_MT", "4:doSave", "6:doFind", "7:doData", "8:doData", "9:doData", "10:doSave",
            "6:doSave", "11:doData", "6:doSaveAutoCompl", "6:doSaveHiLight",
            "12:doData", "13:doData", "14:doData", "15:doData", "21:doSave",
            "22:doData", "26:doData", "28:doLoadIcon", "29:doData",
            "32:doData", "33:doData", "34:doRead", "35:doSave", "36:doSave", "37:doData", "40:doSave",
            "41:doData", "42:doData", "43:doData", "44:doMT_FindNext", "45:doSave",
            "46:doData", "47:doSave", "50:doData", "92:doEvent1",
        ]
        new_actions = (
            emit_tuple(60, ["-1", "2"], "51:doMT_CheckBox")
            + emit_tuple(63, ["0", "Inserted=100=4=1"], "51:doMT_InsertCol")
            + emit_tuple(66, ["1", "Renamed=120=3=2"], "51:doMT_ReplaceCol")
            + ["52:doData", "53:doSave", "55:doSave", "51:doSave"]
            + emit_tuple(69, ["A & <B>", "#2468ac"], "72:doAddRow")
            + ["74:doTabToHTML", "75:doSave", "93:doEvent1"]
        )
        compatibility = (
            emit_tuple(110, ["-1", "16711680"], "113:doSetTheme")
            + emit_tuple(114, ["-1", "65280"], "49:doSetTheme")
            + emit_tuple(117, ["0", "9", "65280"], "51:doMT_ColorsStr")
            + ["51:doSaveFStream", "120:doLoadFStream", "120:doSave", "123:doEnum", "127:doSave",
               "98:doData", "99:doData", "100:doData", "101:doSave", "94:doEvent1"]
        )
        for hub, targets in ((2, actions[:20] + ["48:doEvent1"]), (48, actions[20:]),
                             (92, new_actions), (93, compatibility),
                             (94, ["131:doData", "132:doData", "133:doRead", "136:doSave", "137:doSaveIList",
                                   "140:doData", "138:doSortStrLst", "138:doSaveStrLst", "138:doClearStrLst",
                                   "138:doLoadStrLst", "138:doTblStrLst", "138:doSave", "143:doData", "1:doClose"])):
            add("Hub", hub, f"OutCount={len(targets)}",
                *(f"link(onEvent{index},{target},[])" for index, target in enumerate(targets, 1)))

        add("ToolBar", 3, "Buttons=['+Checked'=[], '^More'=[]]", "Point(doCheck)", "Point(onTBDropDown)",
            "link(onClick,4:doAdd,[])", "link(onTBDropDown,5:doMT_WidthCol,[])")
        add("Memo", 4, f"FileName={file('check.txt')}")
        add("StringTableMT", 5, "Columns=#4:True|4:More|", "Point(doGetCol_MT)", "Point(onMT_GetCol)", "Point(doMT_WidthCol)",
            "link(onMT_GetCol,3:doCheck,[])")
        add("HilightMemo", 6, "Strings=#7:foo foo|6:second|", "FindReplace=0", "ReplaceAll=0",
            "Color=#FFF8EF", "Color.Dark=#111A21", "ColorRightMargin=#253A63", "ColorRightMargin.Dark=#839DCD",
            'SearchStr="foo"', 'ReplaceStr="bar"', "HilightStrings=#10:bar=Blue=B|",
            f"FileName={file('memo.txt')}", f"FileNameComplete={file('completion.txt')}",
            f"FileNameHiLight={file('rules.txt')}", "Point(doFind)", "Point(doSetCaret)", "Point(doSetBookMIdx)",
            "Point(doGetBookMIdx)", "Point(onGetBookMIdx)", "Point(doAutoCompStrings)",
            "Point(doSaveAutoCompl)", "Point(doSaveHiLight)", "link(onGetBookMIdx,10:doAdd,[])")
        data(7, "Integer(65538)", "6:doSetCaret")
        data(8, "Integer(4)", "6:doSetBookMIdx")
        data(9, "Integer(4)", "6:doGetBookMIdx")
        add("Memo", 10, f"FileName={file('bookmark.txt')}")
        data(11, "String(TestWord)", "6:doAutoCompStrings")

        data(12, "String(First)", "16:doAdd")
        data(13, "String(Updated)", "16:doWrite")
        data(14, "String(NewColumn=110)", "18:doWrite")
        data(15, "String(Extra=90)", "18:doAdd")
        add("ArrayRW", 16, "Index=Integer(0)", "link(Array,17:Strings,[])")
        add("MST_ArrayRows", 17, 'MSTControl="SmokeTable"')
        add("ArrayRW", 18, "Index=Integer(0)", "link(Array,19:ColumnArray,[])")
        add("MST_ArrayCols", 19, 'MSTControl="SmokeTable"')
        add("MTStrTbl", 20, 'Name="SmokeTable"', "Columns=#8:Base=100|")
        add("MST_Save", 21, 'MSTControl="SmokeTable"', f"FileName={file('table.txt')}")

        data(22, "Integer(1)", "23:doSaveIcon")
        palette = (root / "packs/cpp/example/Widgets/Palette.sha").read_text(encoding="utf-8-sig", errors="replace")
        icon = re.search(r"(?m)^ Icons=\['Icon'=(\[ZIP[0-9A-F]+\])", palette)[1]
        other = (root / "resources/icons/hiasm.ico").read_bytes()
        other_icon = f"[ZIP{(len(other)).to_bytes(4, 'little').hex()}{compress(other).hex()}]"
        add("IconsManager", 24, 'Name="SmokeIcons"', f"Icons=['A'={icon},'B'={other_icon}]")
        add("WorkIconsManager", 23, 'IconsManager="SmokeIcons"', f"IconFileName={file('indexed.ico')}", "Point(doSaveIcon)")
        add("WorkIconsManager", 25, 'IconsManager="SmokeIcons"', f"IconFileName={file('protected.ico')}",
            "Point(doSaveIcon)", "Point(SFileExists_MT)", "link(SFileExists_MT,27:Text,[])")
        data(26, "Integer(1)", "25:doSaveIcon")
        add("Edit", 27, 'Text="1"')
        add("WorkIconsManager", 28, 'IconsManager="SmokeIcons"', f"IconFileName={file('missing.ico')}",
            "Point(doLoadIcon)", "Point(LFileExists_MT)", "link(LFileExists_MT,30:Count,[])")
        data(29, "Integer(0)", "31:doSaveIcon")
        add("Memo", 30)
        add("WorkIconsManager", 31, 'IconsManager="SmokeIcons"', f"IconFileName={file('first.ico')}", "Point(doSaveIcon)")

        data(32, "String(Initial)", "36:doAdd")
        data(33, "String(Matrix Cell)", "34:doWrite")
        add("MatrixRW", 34, "X=1", "link(Matrix,36:Matrix,[])", "link(onRead,35:doAdd,[])")
        add("Memo", 35, f"FileName={file('cell.txt')}")
        add("StringTable", 36, "Columns=#4:Name|5:Value|", f"FileName={file('matrix.txt')}", "Point(Matrix)")
        data(37, "Integer(2)", "38:doWrite")
        add("MatrixRW", 38, "link(Matrix,40:Matrix,[])")
        add("TreeViewEx", 40, "Strings=#18:<0,-1,0,0>RootNode|", "IconByIndex=0", "Point(Matrix)",
            f"FileName={file('tree.txt')}")

        data(41, "String(Alpha alpha;beta)", "44:doAdd")
        data(42, "String(ALPHA)", "44:doMT_Add")
        data(43, "String(alpha)", "44:doMT_FindText")
        add("StringTableMT", 44, "Columns=#1:A|1:B|", "Point(doMT_Add)", "Point(doMT_FindText)", "Point(doMT_FindNext)",
            "Point(onMT_FindText)", "Point(doMT_EMatrix)", "Point(onMT_EMatrix)",
            "link(onMT_FindText,45:doMT_Add,[])", "link(onMT_EMatrix,47:doMT_Add,[])")
        add("StringTableMT", 45, "Columns=#1:Y|1:X|4:Text|2:P1|2:P2|", f"FileName={file('found.txt')}", "Point(doMT_Add)")
        data(46, "Integer(-1)", "44:doMT_EMatrix")
        add("StringTableMT", 47, "Columns=#1:A|1:B|", f"FileName={file('mt_matrix.txt')}", "Point(doMT_Add)")
        add("TrackBarRush", 49, "ActSlideColorFrom=#366EC7", "ActSlideColorFrom.Dark=#779EEF", "Point(doSetTheme)")

        data(50, "String(kept;right)", "51:doAdd")
        add("StringTableMT", 51, "Columns=#1:A|1:B|", "SaveWidth=0", "SaveColProp=0", "ColorItems=0",
            "SaveItemsColor=0", f"FileName={file('mt_columns.txt')}",
            "Point(doMT_InsertCol)", "Point(doMT_ReplaceCol)", "Point(doMT_CheckBox)", "Point(doMT_ChkEMatrix)",
            "Point(doMT_ColorsStr)", "Point(doSaveFStream)", "Point(FStream)",
            "Point(onMT_EMatrix)", "Point(onChangeColLst)", "link(onMT_EMatrix,53:doAdd,[])",
            "link(onChangeColLst,54:doData,[])")
        data(52, "Integer(1)", "51:doMT_ChkEMatrix")
        add("Memo", 53, f"FileName={file('mt_checked.txt')}")
        data(54, "String(changed)", "55:doAdd")
        add("Memo", 55, f"FileName={file('mt_column_events.txt')}")
        add("MST_DB", 72, 'MSTControl="HtmlTable"')
        add("MTStrTbl", 73, 'Name="HtmlTable"', "Columns=#9:Name=100=|", "Grid=0", "ColorItems=0", "NColorRow=1")
        add("MST_HTML", 74, 'MSTControl="HtmlTable"', 'TitleText="A < B"', 'NoteText="Footer"',
            "TitleBackColor=#e7f3fd", "TitleTextAlign=0", "TitlePadLeft=7", "TitleFont=[Arial,14,3,255,1]", "HeadBackColor=#aecdf2",
            "HeadBackColor.Dark=#21486e", "HeadBorderColor=#365879", "CellsBorderWeight=3",
            "CellsBorderColor=#7796ae", "NoteBackColor=#f5f5e0", "link(onTabToHTML,75:doText,[])")
        add("Memo", 75, f"FileName={file('table.html')}")

        add("ButtonRush", 113, "Point(doSetTheme)")
        add("StringTableMT", 120, "SaveWidth=0", "SaveColProp=0", "SaveItemsColor=0", "ColorItems=0",
            "Point(doLoadFStream)", "Point(FTblStream)", "link(FTblStream,51:FStream,[])",
            f"FileName={file('mt_stream.txt')}")
        add("DS_UserData", 122, 'Name="IndexedSource"', "link(Count,124:Count,[])",
            "link(Columns,125:Text,[])", "link(Row,126:Var,[])")
        add("MEnumerator", 123, 'DataSource="IndexedSource"', 'Column="Value"', "link(onEnum,127:doAdd,[])")
        add("Memo", 124, "Strings=#1:x|1:y|")
        add("Memo", 125, "Strings=#5:Value|")
        add("GetIndexData", 126, "link(Data1,128:Text,[])", "link(Data2,129:Count,[])")
        add("Memo", 127, f"FileName={file('indexed-data.txt')}")
        add("Edit", 128, 'Text="one"')
        add("Memo", 129, "Strings=#1:a|1:b|1:c|")

        add("PageControl", 85, "Childrens=#5:Notes|", "AutoCreate=0")
        elements.extend("""BEGIN_SDK
  Add(EditPolyMulti,86,0,0)
  {
   WorkCount=#8:##select|14:SetText=unused|
   VarCount=#14:GetText=unused|
  }
END_SDK
BEGIN_SDK
  Add(EditPolyMulti,87,0,0)
  {
   WorkCount=#8:##select|14:SetText=unused|
   VarCount=#14:GetText=unused|
   link(SetText,89:doText,[])
   link(GetText,89:Text,[])
  }
  Add(PagePanel,88,0,0)
  {
   Point(doCaption)
  }
  Add(Edit,89,0,0)
  {
   Text="before"
   link(onChange,88:doCaption,[])
  }
END_SDK""".splitlines())
        data(98, "Integer(0)", "85:##select")
        data(99, "String(after)", "85:SetText")
        add("DoData", 100, "link(Data,85:GetText,[])", "link(onEventData,101:doText,[])")
        add("Memo", 101, f"FileName={file('selected-page.txt')}")
        add("MenuEx", 130, "IconByIndex=0", "Menu=#8:<0>Start|", "Point(Array)", "Point(Matrix)",
            "BackColor=#F2F4F8", "BackColor.Dark=#20252B", "EndItemRight=0", f"Bitmaps=['A'={icon}]")
        data(131, "String(<0>Renamed)", "133:doWrite")
        data(132, "Integer(2)", "134:doWrite")
        add("ArrayRW", 133, "Index=Integer(0)", "link(Array,130:Array,[])", "link(onRead,136:doAdd,[])")
        add("MatrixRW", 134, "X=1", "link(Matrix,130:Matrix,[])")
        add("Memo", 136, f"FileName={file('menu-array.txt')}")
        add("StringTableMT", 137, "Point(doSaveIList)", f"IListFileName={file('table-icons.ico')}", f"Icons=['A'={icon}]")
        add("StringTableMT", 138, "Columns=#4:Name|", "StringsStrLst=#4:zeta|", "RowSelect=0",
            "Point(doAddStrLst)", "Point(doSortStrLst)", "Point(doSaveStrLst)", "Point(doClearStrLst)",
            "Point(doLoadStrLst)", "Point(doTblStrLst)", "Point(onMT_Check)", "Point(onMT_CellClick)",
            "link(onMT_Check,139:doAdd,[])", "link(onMT_CellClick,141:doAdd,[])",
            f"FileName={file('stored-table.txt')}", f"StrLstFName={file('stored-lines.txt')}")
        add("Memo", 139)
        data(140, "String(Строка)", "138:doAddStrLst")
        add("Memo", 141)
        add("StringTableMT", 142, "Redaction=0", "CheckBoxes=0", "ExtIconsCheck=0",
            f"IconsCheck=['Unchecked'={icon},'Checked'={icon}]", "Point(doEndEdit)")
        data(143, "Integer(1)", "142:doEndEdit")
        add("LayoutSpacer", 144, "Align=4", "Height=8")

        (work / "protected.ico").write_bytes(b"existing file")
        scheme.write_text("\n".join(elements) + "\n", encoding="utf-8")
        run(app, "--generate", scheme, source)
        generated = source.read_text(encoding="utf-8")
        assert 'new HiasmWidgetAlign(form,' in generated
        assert 'spacer->setObjectName(QStringLiteral("LayoutSpacer144"));' in generated
        for light, dark in (("#FFFFFF", "#171C22"), ("#FFF8EF", "#111A21"),
                            ("#253A63", "#839DCD"), ("#366EC7", "#779EEF")):
            assert f'HiasmColors::themedValue("{light}","{dark}")' in generated
        assert "toolbar->dropped = [&form](int buttonIndex, qint32 screenPosition)" in generated
        assert "qt_text(buttonIndex).toInt()" in generated and "qt_text(screenPosition).toInt()" in generated
        assert "editor->checkChanged = [&form](int row, int checked)" in generated
        assert "table->cellAction = [&form](const QRect &rect)" in generated
        assert "table->setStyle(new HiasmCheckIconStyle" in generated and "editor->finish(" in generated
        assert 'menu->menuBackground = HiasmColors::resolve(qt_text(HiasmColors::themedValue("#F2F4F8","#20252B"))' in generated
        run(app, "--build", scheme, program)
        run(program)
        assert (work / "check.txt").read_text().strip() == "0"
        assert (work / "bookmark.txt").read_text().strip() == "65538"
        assert (work / "memo.txt").read_text().splitlines() == ["bar bar", "second"]
        assert (work / "completion.txt").read_text().strip() == "TestWord"
        assert (work / "rules.txt").read_text().strip() == "bar=Blue=B"
        columns, row = (work / "table.txt").read_text().splitlines()
        assert columns.startswith("NewColumn=110=") and ";Extra=90=" in columns
        assert row.split(";")[0] == "Updated"
        saved = (work / "indexed.ico").read_bytes()
        assert saved.startswith(b"\x00\x00\x01\x00") and saved != (work / "first.ico").read_bytes()
        assert (work / "protected.ico").read_bytes() == b"existing file"
        assert (work / "cell.txt").read_text().strip() == "Matrix Cell"
        assert (work / "matrix.txt").read_text().splitlines() == ["Name;Value", "Initial;Matrix Cell"]
        assert (work / "tree.txt").read_text().strip() == "<2,-1,0,0>RootNode"
        assert (work / "found.txt").read_text().splitlines()[1:] == ["0;0;Alpha alpha;1;7", "1;0;ALPHA;1;"]
        assert (work / "mt_matrix.txt").read_text().splitlines()[1:] == ["Alpha alpha;beta"]
        assert (work / "mt_columns.txt").read_text().splitlines() == ["Inserted=100=4=1;Renamed=120=3=2;B=80=-1=0", "0#0;;kept;right"]
        assert (work / "mt_stream.txt").read_text().splitlines() == ["Inserted=100=4=1;Renamed=120=3=2;B=80=-1=0", "9#65280;;kept;right"]
        assert (work / "indexed-data.txt").read_text().splitlines() == ["one", "3"]
        assert (work / "selected-page.txt").read_text().strip() == "after"
        assert (work / "menu-array.txt").read_text().strip() == "<0,2>Renamed"
        assert (work / "table-icons.ico").read_bytes().startswith(b"\x00\x00\x01\x00")
        assert (work / "stored-lines.txt").read_bytes() == "zeta\r\nСтрока\r\n".encode("cp1251")
        assert (work / "stored-table.txt").read_text(encoding="cp1251").splitlines() == ["Name", "zeta", "Строка"]
        assert (work / "mt_checked.txt").read_text().strip() == "kept"
        assert (work / "mt_column_events.txt").read_text().splitlines() == ["changed", "changed"]
        html = (work / "table.html").read_text(encoding="utf-8")
        assert "<h2>A &lt; B</h2>" in html and "<th>Name</th>" in html and "<p>Footer</p>" in html
        assert "background:#e7f3fd;text-align:left;padding:4px 4px 4px 7px" in html
        assert 'font-family:"Arial";font-size:14pt;font-weight:bold;font-style:italic;color:#ff0000;' in html
        assert re.search(r"th\{border:2px solid #365879;background:#(?:aecdf2|21486e);", html)
        assert "border:3px solid #7796ae" in html and "background:#f5f5e0" in html
        assert '<td style="background:#2468ac;">A &amp; &lt;B&gt;</td>' in html
        check_form_themes(run, app, work)
        check_designer_widgets(run, app, work)


if __name__ == "__main__":
    main()
