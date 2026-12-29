#include "scheme_codegen.h"
#include "package_ports.h"
#include "element_config.h"
#include "package_paths.h"
#include "path_property.h"
#include "../../packs/cpp/qt/widget_theme_colors.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include "scheme_diagram.h"

#include <QColor>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QLibrary>
#include <QRegularExpression>
#include <QtMath>
#include <QSet>
#include <QStringDecoder>
#include <QTemporaryDir>
#include <QXmlStreamReader>

#include "../RTCG/CGTShare.h"
#include <deque>
#include <stdexcept>

namespace {
[[noreturn]] void fail(const QString &message) {
    throw std::runtime_error(message.toStdString());
}

QByteArray encodedFormIcon(const QString &packs, const QString &pack) {
    QFile file(packageFormIconPath(packs, pack));
    return file.open(QIODevice::ReadOnly) ? file.readAll().toBase64() : QByteArray();
}

struct Property {
    QByteArray name;
    int type = 0;
    QByteArray initial;
    QByteArray value;
    QList<QByteArray> choices;
    QByteArray text;
    int number = 0;
    unsigned char dataType = data_null;
    QByteArray darkColor;
    QByteArray codeExpression;
    bool schemeRelativePath = false;

    void decode() {
        text = value;
        number = value.toInt();
        if (type == data_comboEx) text = choices.value(number);
        if (type == data_str && text.startsWith('"') && text.endsWith('"'))
            text = text.mid(1, text.size() - 2);
        if ((type == data_str || type == data_list) && value.startsWith('#')) {
            QStringList lines;
            if (!decodeSchemeLines(QString::fromUtf8(value), lines))
                fail(QStringLiteral("Invalid string property: %1").arg(QString::fromUtf8(name)));
            text = lines.join(u'\n').toUtf8();
        }
        if (type == data_color && value.startsWith('#')) {
            QColor color(QString::fromUtf8(value));
            number = color.red() | (color.green() << 8) | (color.blue() << 16);
        }
        if (type == data_data && !value.isEmpty()) {
            if (value == "Null()") {
                text.clear();
                return;
            }
            const auto open = value.indexOf('(');
            const auto kind = value.left(open);
            if (open < 0 || !value.endsWith(')')) fail(QStringLiteral("Invalid Data property"));
            if (kind == "String") dataType = data_str;
            else if (kind == "Integer") dataType = data_int;
            else if (kind == "Real") dataType = data_real;
            else fail(QStringLiteral("Unsupported Data type: %1").arg(QString::fromUtf8(kind)));
            text = value.mid(open + 1, value.size() - open - 2);
            number = text.toInt();
        }
    }
};

struct Node;
struct Port {
    QByteArray name;
    Node *owner;
    int kind = 0;
    int type = 0;
    Port *link = nullptr;
    QByteArray dynamicName;
    Port *mirror = nullptr;
};

template<typename Item>
Item *named(std::deque<Item> &items, const QByteArray &name) {
    for (auto &item : items)
        if (item.name.compare(name, Qt::CaseInsensitive) == 0) return &item;
    return nullptr;
}

struct Sdk {
    QList<Node *> elements;
    Node *owner = nullptr;
    QByteArray hostClass;
    Node *host = nullptr;
    QByteArray pageClass;
    bool polyContainer = false;
    bool dynamicContainer = false;
};

struct Node {
    QByteArray name;
    int id;
    bool entry;
    std::deque<Property> props;
    std::deque<Port> ports;
    void *state = nullptr;
    Sdk *parent = nullptr;
    Sdk *child = nullptr;
    QList<Sdk *> childSdks;
    unsigned char classIndex = 0;
    bool controlManager = false;
    bool custom = false;
    QByteArray generatorName;
};

struct Model {
    std::deque<Node> nodes;
    QByteArray codePath;
    QByteArray project;
    QStringList errors;
    bool trace = false;
};

// The RTCG ABI has no host-context parameter. Each build has its own helper process.
thread_local Model *active = nullptr;
Node *node(void *handle) { return static_cast<Node *>(handle); }
Property *prop(void *handle) { return static_cast<Property *>(handle); }
Port *port(void *handle) { return static_cast<Port *>(handle); }

const QSet<QByteArray> &graphicsElements() {
    static const QSet<QByteArray> elements{
        "Img_Point", "Img_Line", "Img_Arc", "Img_Rectangle", "Img_Gradient", "Img_Ellipse", "Img_Polygon",
        "Img_Edge", "Img_Text", "Img_TextInRect", "Img_MultiText", "Img_GetPoint", "Img_FloodFill", "Img_Bmp",
        "Img_Diagram", "VectorFields", "WaveProcessor", "Img_AlphaBmp", "AlphaBitmap", "AlphaResize", "AlphaRotate",
        "AlphaCopy", "AlphaShadow", "Img_Loader", "PictureStream", "BitmapStream", "Img_Copy", "BitmapArray",
        "Resize", "Img_Shift", "Img_Rotate", "Img_ButEff", "Img_Tween", "Bitmap", "Jpeg", "Icon", "Gif", "PNG",
        "PBlur", "Sharpened", "Negative", "GrayScale", "Gamma", "Glow", "ColorDialog", "RGB", "ToRGB",
        "ColorShade", "SelectColor", "Font", "TempFont", "TempFontProc", "FontsList",
        "Img_SetTransform", "Img_UseTransform", "Img_UseScale", "Img_UseFlip", "Img_UseOffset",
        "Img_UseRotate", "Img_UseSkew", "DocumentTemplate", "Print_Text", "Print_Shape", "Print_Table",
        "Print_Image", "Print_GradientRect", "PC_Text", "PC_TextParameters", "PC_Image", "PC_TableSetCell",
        "PC_TableRow", "PC_TableCellStyle", "PC_Position", "PC_Size", "ActionSkin", "AS_Control", "AS_DrawRect"};
    return elements;
}

bool graphicsContainer(const QByteArray &name) {
    return name == "DocumentTemplate" || name == "ActionSkin";
}

const QSet<QByteArray> &windowElements() {
    static const QSet<QByteArray> elements{
        "WinTools", "WinEnum", "WinInfo", "MoveWindow", "ScreenShort", "SizeWindow",
        "PosWindow", "SendMessage", "FindWindow", "SysMenu", "SetParent", "WindowAnimation"};
    return elements;
}

static void applyFormColors(Node &entry, std::deque<Node> &nodes) {
    for (auto &element : nodes) {
        auto *window = &entry;
        for (auto *sdk = element.parent; sdk->owner; sdk = sdk->owner->parent) {
            if (sdk->host && sdk->host->name == "MainForm") {
                window = sdk->host;
                break;
            }
        }
        auto *theme = named(window->props, "Theme");
        const int mode = theme ? int(HiasmColors::formTheme(theme->number)) : 0;
        for (auto &property : element.props) {
            if (property.type != data_color) continue;
            if (property.darkColor.isEmpty() && !property.value.toLower().startsWith("cl") &&
                !property.value.startsWith('$') && !property.value.startsWith('-')) continue;
            const auto args = QJsonDocument(QJsonArray{QString::fromUtf8(property.value),
                QString::fromUtf8(property.darkColor.isEmpty() ? property.value : property.darkColor)})
                .toJson(QJsonDocument::Compact);
            property.codeExpression = "HiasmColors::themedValue(" + args.mid(1, args.size() - 2);
            if (mode) property.codeExpression += ',' + QByteArray::number(mode);
            property.codeExpression += ')';
        }
    }
}

const QSet<QByteArray> &regionElements() {
    static const QSet<QByteArray> elements{
        "RGN_Rect", "RGN_RoundRect", "RGN_Elliptic", "RGN_OutlinePicture", "RGN_Text", "RGN_Script",
        "RGN_Path", "RGN_Form", "RGN_Combine", "RGN_MultiCombine", "RGN_Offset", "RGN_Rotate", "RGN_Transform",
        "RGN_Array", "RGN_GetData", "RGN_File", "RGN_SetToWindow", "RGN_Draw", "RGN_PointXY", "RGN_Collision",
        "RGN_InRect", "RGN_Convertor"};
    return elements;
}

bool graphicsChild(const QByteArray &name) {
    return name == "Print_Text" || name == "Print_Shape" || name == "Print_Table" ||
        name == "Print_Image" || name == "Print_GradientRect" || name == "AS_Control" || name == "DEBackground";
}

QByteArray graphicsLayout(const SchemeLayer &layer, const QString &packs, const QByteArray &owner) {
    QJsonArray children;
    for (const auto &element : layer.elements) {
        const auto kind = element.name.toUtf8();
        if (isCoreAnnotation(element.name) || kind == "DEBackground") continue;
        if (!graphicsChild(kind) || (kind == "AS_Control") != (owner == "ActionSkin") || element.child >= 0)
            fail(QStringLiteral("Invalid %1 child: %2").arg(QString::fromUtf8(owner), element.name));
        const auto config = elementConfig(packs, QStringLiteral("cpp"), element.name);
        if (!config.error.isEmpty()) fail(config.error);
        QJsonObject props;
        for (const auto &property : config.properties) {
            const auto key = QString::fromUtf8(property.name);
            auto value = element.propertyIndex(key) >= 0 ? element.value(key) : QString::fromUtf8(property.initial);
            if (value.startsWith(u'"') && value.endsWith(u'"')) value = value.mid(1, value.size() - 2);
            if (property.type == data_list) {
                QStringList lines;
                if (decodeSchemeLines(value, lines)) value = lines.join(u'\n');
            }
            props.insert(key, value);
        }
        children.append(QJsonObject{{"kind", element.name}, {"x", element.position.x()},
            {"y", element.position.y()}, {"props", props}});
    }
    return QJsonDocument(children).toJson(QJsonDocument::Compact);
}

// These are the event/data endpoints implemented by the Qt branches in the package templates.
bool supportedQtPort(const Node &n, const QByteArray &name) {
    if (PackagePorts::designerWidgets.contains(n.name) || PackagePorts::pageContainer(n.name)) return true;
    if (PackagePorts::contains(n.name)) return true;
    if (graphicsElements().contains(n.name) || windowElements().contains(n.name) || regionElements().contains(n.name)) return true;
    if (n.name == "ChildPanelPoly" || n.name == "ChildFormPoly" || n.name == "PageControl" ||
        n.name == "HubEx" || n.name == "GetDataEx" ||
        (n.name == "EditPolyMulti" && n.parent->polyContainer) ||
        (n.name == "EditMultiEx" && n.parent->dynamicContainer) || n.name == "MultiElementEx") return true;
    if ((n.name == "FormatStr" && name.startsWith("Str")) || (n.name == "GetIndexData" && name.startsWith("Data")))
        return true;
    if (((n.name == "MT_IndexToChanel" || n.name == "IndexToChanel") && name.startsWith("onEvent")) ||
        (n.name == "ChanelToIndex" && name.startsWith("doWork"))) return true;
    static const QHash<QByteArray, QList<QByteArray>> ports{
        {"MST_ArrayRows", {"Strings","Count","EndIdx"}},
        {"MST_ArrayCols", {"ColumnArray","MTCols","CountCol","EndIdxCol"}},
        {"MST_Virtual", {"doNextPage","doPrevPage","doSetPage","doResetPage","doInitPage","doSetVirtIdx","onChangeVirtIdx","CurVirtIdx","CurPage","PerPage","VirtualData","Page","VirtIdx"}},
        {"Case", {"doCase","onTrue","onNextCase","Value","DataOnTrue"}},
        {"Memory", {"doValue","doClear","onData","Value","Data"}},
        {"Switch", {"doSwitch","doReset","doOn","doCheck","State","onOn","onOff","onSwitch"}},
        {"IndexToChanel", {"doEvent","Index","Data","Count","EndIdx"}},
        {"ChanelToIndex", {"onIndex","Data","Count","EndIdx"}},
        {"Registry", {"doRead","doWrite","onRead","Key","Value","Data","RData"}},
        {"Application", {"doProcessMessages","doLoopMessages","doInfo","onTerminate","AppFileName","Params"}},
        {"DragText", {"doDrag","doDragDefaultCursor","onResult","onDrop","onFeedBack","Text"}},
        {"DropFile", {"doAccept","doDrag","doDragDefaultCursor","onStartDrop","onDropFile","onEndDrop","onResult","onDrop","onFeedBack","List"}},
        {"ClipboardHook", {"doSetText","doPut","onChange","onBitmap","Text","Handle"}},
        {"MinMaxSize", {"doEnabledMinMax","doControlMaxLeftTop","doMaxLeft","doMaxTop","doMinWidth","doMinHeight","doMaxWidth","doMaxHeight"}},
        {"BaloonToolTips", {"doCreate","doDestroy","doShow","doTitle","Handle","Text","Point"}},
        {"IconGraph", {"doPosition1","doPosition2","doMax","doSensit","doTranspIcon","doStyle","doKindBar","doFrameBar","doChannelsBar",
                       "doFonColor","doTranspColor","doGraphColor","doTextColor","doFrameColor","doMinColor","doMidColor","doMaxColor","onIconGraph","onBmpGraph"}},
        {"IconAnimation", {"doAnimation","doIndexFrame","doFrame","doStop","doDelay","doDelayCycle","doCircleAnima","onIconFrame",
                           "onBitmapFrame","onEndCycle","Index","Frame","IndexCount","FrameCount"}},
        {"TrayIcon", {"doShow","doHide","doIcon","doAddTrayIcon","doDeleteTrayIcon","doShowBallonTip","doFormHook","doHint",
                      "onClick","onDblClick","onHide","onMouseUp","onBallonShow","onBallonTimeOut","onBallonUserClick","MouseX","MouseY","Text","Title","Icon"}},
        {"TaskProgressBar", {"doMax","doOn","doOff","doPosition","doMarquee","doError","doPaused","Position"}},
        {"VideoPlayer", {"doPlay","doPause","doResume","doStop","doPosition","doVolume","onReady","onPosition",
                         "onEndPlay","onError","Position","Length","Handle","FileName"}},
        {"HiAsmSDK", {"doLoadFromFile","doSaveToFile","doCommand","doLeft","doTop","doWidth","doHeight","doAlign","doHint","doFont","doVisible","doEnabled",
                      "doCursor","Left","Top","Width","Height","Command","Param"}},
        {"UseActiveX", {"doExecute","doGetProp","doSetProp","doSendToBack","doBringToFront","doSetFocus","doLeft","doTop","doWidth","doHeight","doVisible",
                        "doEnabled","doAlign","Left","Top","Width","Height","Handle","onEvent","onGetProp","onError"}},
        {"BitmapArray", {"Array","Count"}},
        {"FilePart", {"doPart","onPath","onName","onExt","FileName"}},
        {"Icon", {"Icon"}},
        {"PointXY", {"Point","X","Y"}},
        {"WinExec", {"doShellExec","FileName"}},
        {"ChangeMon", {"doData","onData","onNoData","Value","Data"}},
        {"MTStrTbl", {"doClientRect","doGrid","doStyle","doInfoTip","doTrackSelect","doMultiSelect","doEnableOnClick","doChangeWidth","doNColorRow","doColor","doSetFocus","doVisible","doEnabled","doHint","onClientRect","onClick","onSelect","onColumnClick","onCheck","onLineChange","Row","Col","Select","Index","Count","CountCol","EndIdx","EndIdxCol","ItemAtPos","TopItem","PerPage","MTStrTbl"}},
        {"MST_DB", {"doAddRow","doAddCols","doClear","doClearAll","onChange","onChangeColLst","Count","EndIdx","CountCol","EndIdxCol"}},
        {"MST_Clear", {"doClear","onChange"}},
        {"MST_RowAction", {"doRowAction","onChange","Index","Count","EndIdx"}},
        {"MST_ColAction", {"doColAction","doMinColWidth","doMaxColWidth","onChange","onChangeColLst","onResult","Index","CountCol","EndIdxCol"}},
        {"MST_SelectRow", {"doSelect","doSelEndStr","doSelectOut","doSelectAll","doSelectInvert","doEnsureVisible","doSetFocus","doAutoMakeVisible","onSelectRow","IndexSelect","Select","Index","Count","EndIdx"}},
        {"MST_Selected", {"AllSelect","SelCount"}},
        {"MST_CheckBoxes", {"doCheckBox","onCheckBox","IndexRow","Mode","AllCheck","CheckCount"}},
        {"MST_Matrix", {"doEMatrix","doChkEMatrix","doSelEMatrix","onEMatrix","X","Y"}},
        {"MST_FindText", {"doFindText","doFindNext","doEnsureVisible","doSetFocus","onFindText","FindText","StartRow","StartCol","ReplaceText","Select","Index","Count","EndIdx"}},
        {"MST_SortInCol", {"doSort","doSortDigit","doMethodSort","onChange"}},
        {"MST_Load", {"doLoad","doLoadFromStream","doDelimiter","onLoad","onLoadFromStream","FileName","Stream"}},
        {"MST_Save", {"doSave","doSaveToStream","doDelimiter","onSave","onSaveToStream","FileName","Stream"}},
        {"MST_HTML", {"doTabToHTML","onTabToHTML","HTMLTab"}},
        {"MST_EditEnd", {"doEditEnd","EditEnd"}},
        {"MST_UseEditCtrl", {"doSetData","doClientRect","onCellSize","onEnterCell","onEscCell","onClientRect","SubItem","Index","Cell","Row","Col"}},
        {"MST_DrawManager", {"doIconSize","doSingleString","doTabGrid","doTabGridFrame","doGutterStyle","doLightTextSel","doBumpText","doGrid3D","doStyleGrid3D","doGradient","doColorRowSel","doGradientColor","doFrameColor","doBkFrameColor","doShadowColor","doLightTxtColor","doGutterColor","onChangeProperty"}},
        {"MST_SetColors", {"doBkColor","doTextColor","doTextBkColor","doIconColColor","onChangeProperty","GenColors"}},
        {"CommandCenter", {"doRefresh","onRefresh","onAction"}},
        {"CMD_State", {"doSetState","onSetState","Name","Enabled","Checked"}},
        {"CMD_PopupMenu", {"doPopupHere","doPopup","onRefresh","onAction"}},
        {"CMD_ToolBar", {"onRefresh","onAction"}},
        {"TreeViewTrain", {"doClear","doExpand","doExpandNode","doExpandToggle","doCollapse","doCollapseNode","doSort","onClick","onDelete","onExpand","onCollapse","onDrop","Select","NextID","DropAccept"}},
        {"TVT_AddNode", {"doAddNode","onAddNode","onAddFailed","Data"}},
        {"TVT_ChangeNode", {"doChangeNode","onChangeNode","onChangeFailed","Data"}},
        {"TVT_DeleteNode", {"doDeleteNode","onDeleteNode","onDeleteFailed","Data"}},
        {"TVT_GetNode", {"doGetNode","onGetNode","onGetFailed","Node","ID"}},
        {"TVT_SelectNode", {"doSelectNode","onSelectNode","onSelectFailed","SelectNode","ID"}},
        {"TVT_FirstNode", {"doFirstNode","onFirstNode","onEmpty","onError","ID"}},
        {"TVT_ItemPath", {"doItemPath","onItemPath","onError","ID"}},
        {"TVT_EnumNodes", {"doEnum","onEnum","onStop","Node","ID"}},
        {"TVT_LoadTree", {"doLoadTree","onLoadTree","FileName"}},
        {"TVT_SaveTree", {"doSaveTree","onSaveTree","FileName"}},
        {"TVT_DataSource", {"doLoad","doSave","onLoad","onError"}},
        {"DoData", {"doData","onEventData","Data"}},
        {"MReadWrite", {"doRead","doWrite","doColumn","onRead","Item","Count","Index","Value"}},
        {"MEnumerator", {"doEnum","doColumn","onEnum","Item","Index"}},
        {"MListBox", {"doRefresh","doCaptionField","doDataType","doDataField","onSelectChange"}},
        {"DS_UserData", {"onInit","onClose","Count","Columns","Row"}},
        {"GetIndexData", {"doIndex","onIndex","Var"}},
        {"Counter", {"doNext","doPrev","doReset","doValue","onNext","Count","Min","Max","Step"}},
        {"MT_String", {"doMT","doMTString","onResult","Str1"}},
        {"MT_IndexToChanel", {"doEvent","Index","Data"}},
        {"ODialog", {"doExecute","onExecute","onCancel","doFilter","doFileName","doStartDir","FileName","StartDir"}},
        {"SDialog", {"doExecute","onExecute","onCancel","doFilter","doFileName","doStartDir","FileName","StartDir"}},
        {"BoxDrawManager", {"doGradient","doHorizontal","doFrame","doInversGrad","doLightColor","doDarkColor","doColorFrame","doStyleBack",
                            "doGutter","doInversGutt","doInversBack","doBumpText","doCutText","doInversClrTxt","doSelComboEdit",
                            "doLightClrGutt","doDarkClrGutt","doLightClrBack","doDarkClrBack","doDepthGradient","doDepthGutter","doDepthBack",
                            "doImageShift","doGutterShift","doGutterWidth"}},
        {"CtrlPalette", {"doCaption","doStrings","doAdd","doClear","doDelete","doReplace","doInsert","doLoad","doSave",
                         "onClick","onChangeState","onChange","Str","FileName","Strings","Count","EndIdx"}},
        {"HBoxLayout", {"doResize","doSort"}},
        {"VBoxLayout", {"doResize","doSort"}},
        {"GridLayout", {"doResize","doSort"}},
        {"ToolBarLayout", {"doResize","doSort"}},
        {"ToolBar", {"doEnable","doDisable","doCheck","onClick","onTBDropDown"}},
        {"TreeView", {"doAdd","doClear","doDelete","doLoad","doSave","doRename","doSelect","doLoadFromText","onChange","onClick","Count","Array","Index","Str","FileName","IconID"}},
        {"StringTable", {"doAdd","doClear","doDelete","doLoad","doSave","doInsert","doAddColumn","doSort","doSortDigit",
                         "doSortExtCmp","doSelect","doEnsureVisible","onClick","onSelect","onColumnClick","onLineChange",
                         "onBeforeLineChange","Count","Select","EndIdx","Index","PerPage","Strings","Matrix","StringTable","Str","FileName","ExtCmp"}},
        {"StringTableMT", {"doAdd","doClear","doDelete","doLoad","doSave","doInsert","doReplace","doSort","doSortDigit","doSelect","doSelEndStr","doEnsureVisible","doAddColumn",
                           "doDeleteCol","doClearCol","doAutoColWidth","doRefresh","doMT_Add","doMT_Insert","doMT_Replace","doMT_AddCols","doMT_NameCol","doMT_WidthCol","onChangeColLst",
                           "doMT_AlignTxtCol","doMT_InsertCol","doMT_ReplaceCol","doMT_CheckBox","doGetCol_MT","onMT_GetCol","doMT_EMatrix","doMT_ChkEMatrix","doMT_SelEMatrix",
                           "onMT_EMatrix","doMT_FindText","doMT_FindNext","onMT_FindText","doMT_ColorsStr","doGetColors_MT","onMT_GetColors",
                           "doMT_ImageCol","doMT_IconStr","doMT_IconCol","doMT_InsertIcon","doMT_ReplaceIcon","doClearIcons","doDeleteIcon",
                           "doGetIcon","doGetIconIdx","doGetMiscIcon","onGetIcon","onGetIconIdx","onGetMiscIcon","onChangeImgLst","CountIcons","EndIdxIcons","ImgSize",
                           "doLoadIcon","doSaveIcon","doLoadPakIcons","doLoadIList","doSaveIList","doMT_LoadExtIcon","onExtIcon","IconFileName","IconsFileName","IListFileName",
                           "doSaveFStream","doLoadFStream","FStream","FTblStream","SFileExists_MT","LFileExists_MT",
                           "doAddStrLst","doClearStrLst","doDeleteStrLst","doLoadStrLst","doSaveStrLst","doAppendStrFile",
                           "doInsertStrLst","doTextStrLst","doAddTextStrLst","doGetStrList","doSortStrLst","doTblStrLst",
                           "onGetStrList","onChangeStrLst","CountStrLst","EndIdxStrLst","TextStrLst","StrLstArray","StrLst","StrLstFName",
                           "onMT_Check","onMT_CellClick",
                           "doEndEdit","EndEdit","onEscCell",
                           "doSortExtCmp","onClick","onSelect","onChange","onColumnClick","onLineChange","onBeforeLineChange",
                           "Count","Select","EndIdx","Index","PerPage","Strings","Matrix","StringTable","CountCol","EndIdxCol","Str","FileName","ExtCmp"}},
        {"TreeViewEx", {"doAdd","doClear","doDelete","doLoad","doSave","doRename","doSelect","doLoadFromText",
                        "doDirectory","SelectedPath",
                        "doExpand","doCollapse","doExpandToggle","doSort","doItemBold","doItemHasChild","doItemPath","doAddChild","doInsert",
                        "doAddIcon","doAddStIcon","doClearIcons","doClearStIcons","onBeginEdit","onEndEdit",
                        "onChange","onClick","onExpand","onCollapse","onItemPath","onMouseMove","onKeyDown","onDblClick","Count","Array","Index","ItemParent","ItemChild",
                        "IconArray","IconStArray","CheckArray","Matrix","ItemAtPos",
                        "Str","FileName","IconID","Parent","Child"}},
        {"PagePanel", {"doCaption","doImageIndex","onChange"}},
        {"MainForm", {"onCreate","onClose","onActivate","onDeactivate","onMouseDown","onResize","doCaption","doClose","doMinimize","doRestore","doVisible","doEnabled","doHint","doShowModal","Handle","Width","Height"}},
        {"Write", {"doWrite", "Data"}},
        {"Message", {"doMessage","doType","doIcon","doDefButton","onMessage","onOK","onCANCEL","onABORT","onRETRY","onIGNORE","onYES","onNO","Message","Caption"}},
        {"Button", {"onClick","doCaption","doEnabled"}}, {"BitBtn", {"onClick","doCaption"}}, {"Panel", {"onClick","doCaption","doBringToFront"}}, {"GroupBox", {"onClick"}}, {"Label", {"Caption","doText","Text","onClick"}},
        {"CheckBox", {"doCheck","onCheck","onClick","Checked"}},
        {"RadioButton", {"doSelect","doCaption","onSelect","Selected"}},
        {"TrackBar", {"doPosition","doPosition2","doMin","doMax","doTickCount","onPosition","onStart","onStop","Position"}},
        {"TrackBarRush", {"doPosition","doPosition2","doMin","doMax","doUpdate","doSetTheme","onPosition","onStart","onStop","Position"}},
        {"ProgressBar", {"doPosition","doMax","Position"}},
        {"ProgressBarRush", {"doPosition","doMax","doRoundWidth","doRoundHeight","doUpdate","doSetTheme","doEnabled","Position"}},
        {"ButtonRush", {"onClick","doUpdate","doSetTheme","doRoundWidth","doRoundHeight"}},
        {"PanelRush", {"onClick","doCaption","doUpdate","doSetTheme","doEnabled"}},
        {"CheckBoxRush", {"doCheck","doCaption","doUpdate","doSetTheme","Checked","onCheck","onClick"}},
        {"RadioButtonRush", {"doSelect","doCaption","doUpdate","doSetTheme","Selected","onSelect"}},
        {"GProgressBar", {"doPosition","doMax","doLightProgress","doDarkProgress","doInvKindGrad","onClick","Position"}},
        {"Grapher", {"doAdd","doClear","doSaveToFile","doMaxValues","Min","Max","ValueY"}},
        {"Plotter", {"doClear","doSaveToFile","doMinH","doMaxH","doMinW","doMaxW","MinX","MaxX","MinY","MaxY","FileName"}},
        {"PlotLines", {"doAdd","doClear","doShow","doColor","doMaxValues","onAdd","MinX","MaxX","MinY","MaxY","ValueY","ValueX"}},
        {"PlotAxis", {"doAxis","onAxis","X","Y","Angle"}},
        {"PlotMarker", {"doAxis","onAxis","X","Y"}},
        {"PlotStream", {"doPlotStream","onPlotStream","Stream"}},
        {"PlotDiffSeries", {"doDiff","onDiff"}},
        {"PlotMouseValues", {"onMouseDown","onMouseUp","onMouseMove","Button"}},
        {"RedrawManager", {"doRedraw","doBeginUpdate","doEndUpdate"}},
        {"FontManager", {"doFont","doSetFont","FontSize","FontColor","FontName","FontStyle","FontCharset"}},
        {"UseExtCursor", {"doSetCursor","doResetCursor","onSetCursor","FileCurName"}},
        {"UseWinAnimation", {"doAnimation","doRedrawWindow","doActivationMode","doCENTER","doSLIDE","doHOR_POSITIVE","doHOR_NEGATIVE","doVER_POSITIVE","doVER_NEGATIVE"}},
        {"UserHintManager", {"onChangeHint","onShow","onHide"}},
        {"TransparentManager", {"doAlphaBlendValue","doPicture"}},
        {"Menu", {"doInit","onSelectNum","onSelectStr","Handle","Array"}},
        {"PopupMenu", {"doPopupHere","doPopup","doAddItem","doClear","onEndPopup","onSelectStr","onClick","Bitmaps","Handle"}},
        {"PopupMenuEx", {"doPopupHere","doPopup","doClear","doInit","onEndPopup","MenuItemName","MenuItemIdx",
                         "onSelectItem","onKeyDown","doHighlight","doIdxHighlight","doFont","doShift",
                         "doGutterLineOn","doLongSeparator","doFrame","doFlatSelect","doLineStyle","doBumpText",
                         "doBackColor","doSelColorLight","doSelColorDark","doLineColorLight","doLineColorDark","doSelColorText","doCheckColor","doSelCheckColor",
                         "doBackColorImage","doPictureLeft","Array","Matrix",
                         "doNameItems","onNameItems","doEnabledItems","onEnabledItems","doVisibleItems","onVisibleItems",
                         "doCheckItems","onCheckItems","doIdxCheck","doIdxEnabled","doidxVisible","doCheckIdx","doEnablIdx",
                         "doVisiblIdx","Index","doInitBmp","Bitmaps","Count","Handle"}},
        {"GLabel", {"doText","doColor","doColorShadow","doColorHover","doFont","doAlignment","doVAlignment",
                     "doTextGradient","doFonGradient","doAntialiased","doUnderline","doHorizontal","doHorizFonGrad",
                     "doInversGrad","doInvFonGrad","doHSymbolGrad","doDepthShadow","doDepthGrad","doContrast","doContrastFon",
                     "onClick","Caption","Text"}},
        {"IndexManager", {"doClear","doDelete","Indexes"}},
        {"IconsManager", {"doClearIcons","doImgBkColor","IconArray","CountIcons","EndIdxIcons","ImgSize"}},
        {"WorkIconsManager", {"doClearIcons","doDeleteIcon","doGetIcon","doLoadIcon","doSaveIcon","doLoadIList","doSaveIList",
                              "doCountPakIcons","doLoadPakIcons","doMT_InsertIcon","doMT_ReplaceIcon","doMT_LoadExtIcon","doTranspColor",
                              "onChangeImgLst","onGetIcon","onExtIcon","onCountPakIcons","IconArray","CountIcons","EndIdxIcons","ImgSize",
                              "CountPakIcons","IconFileName","IListFileName","IconsFileName","TranspColor","SFileExists_MT","LFileExists_MT"}},
        {"DropFileManager", {"doListen","doStop","doDropType","onDrop","onDropEnd","onDragEnter","onDragOver","onDragLeave"}},
        {"DropTextManager", {"doListen","doStop","doDropType","onDrop","onDragEnter","onDragOver","onDragLeave"}},
        {"VisualShape", {"doColor2","doPColor","doShapeType","doPWidth","doPStyle"}},
        {"PaintBox", {"doRefresh","doClear","doColor","onBeforeDraw","onPaint","onClick","Bitmap","Width","Height","Handle"}},
        {"ScrollBox", {"doHScroll","doVScroll","onHScroll","onVScroll","HScroll","VScroll","HPos","VPos"}},
        {"ColorBox", {"doInitList","doAdd","doSelectColor","doSelectName","doFormatColor","onClick","Index","CurrentColor","ColorArray","Str","Value"}},
        {"ScrollBar", {"doPosition","doMin","doMax","doPage","onPosition","onEndScroll","Position"}},
        {"ScrollBarEx", {"doPosition","doMin","doMax","onPosition","Position"}},
        {"UpDown", {"doPosition","doMin","doMax","doStep","onPosition","Position"}},
        {"FontBox", {"doSetFont","doReReadFonts","onResult","CurrentFont","Font"}},
        {"DriveBox", {"doDisk","doLabel","onSelect","onUnreadable","Disk","Label","DefaultDisk"}},
        {"StatusBar", {"doText","doIndexText","doWidth","doVisible","onText","Handle","Count","Text","Panel","Width"}},
        {"StatusBarEx", {"doText","doIndexText","doWidth","doVisible","doPanelPBar","doVisiblePBar","doHintPBar","doMax","doPosPBar","onText","Handle","Count","PosPBar","Text","Panel","Width","Array"}},
        {"Timer", {"doTimer","doStop","doStopAll","doInterval","doAutoStop","onTimer","onStop","Enabled"}},
        {"MMTimer", {"doTimer","doStop","doInterval","doAutoStop","onTimer","onStop","Enabled"}},
        {"TabControl", {"PageInsert","PageTab","PageDelete","DeleteCurrent","ReplaceIdx","onChange","CurTabIndx","CurTabCaption","TabCount","NewPageText","Index","IconIdx"}},
        {"Image", {"doLoad","doClear","doRefresh","doViewStyle","doHalfTone","onClick","Bitmap","ImageBitmap","ImageWidth","ImageHeight"}},
        {"AlphaImage", {"doLoad","doClear","doRefresh","doViewStyle","doAlphaBlendValue","doAlphaMode","onClick","AlphaBitmap","ImageBitmap","ImageWidth","ImageHeight"}},
        {"ImgBtn", {"doNormal","doSelect","doDown","doEnable","onClick","Normal"}},
        {"DatePicker", {"doSetDate","doVisible","doEnabled","doHint","onChange","onDropDown","onCloseUp","Data","DateTime","CurrentDateTime","DateInt","CurrentDateInt"}},
        {"LED", {"doOn","doOff","doChangeValue","doSendToBack","onChange","onClick","Value"}},
        {"LedNumber", {"doText","doAlignment","doShowLines","doColorHover","doFonColor","doSegColor","doNoSegColor","doFonHover","doSegHover","doNoSegHover","onClick","Caption","Text"}},
        {"LedLadder", {"doPosition","doMax","doMinMid","doMidMax","doCount","doSpacing","doGradient","doFonColor","doSegColorMin","doNoSegColorMin","doSegColorMid","doNoSegColorMid","doSegColorMax","doNoSegColorMax","onClick","Position"}},
        {"ComboBox", {"doAdd","doClear","doDelete","doText","doLoad","doSave","doSelect","doEditText","doEditTextNoEvents","doSelectString","doAddDir","doReplace","onChange","onClick","onChangeText","onSelect","String","Text","Count","EndIdx","EditText","Index","Str","FileName"}},
        {"ListBox", {"doAdd","doClear","doDelete","doText","doLoad","doSave","doSelect","doSelectAll","doSelectString","doAddDir","doReplace","doInsert","doAppend","doEnsureVisible","doUp","doDown","onChange","onClick","onSelect","Text","Count","EndIdx","String","Index","Str","Value","FileName"}},
        {"Memo", {"doAdd","doAppend","doClear","doDelete","doText","doText2","doLoad","doSave","doSetSelect","doSetSelStart","doSetSelLength","doEnsureVisible","onChange","Text","Array","Count","EndIdx","SelText","Position","Str","FileName"}},
        {"WebBrowser", {"doNavigate","doRefresh","doBack","doForward","doFromText","doPrint","doPreview","doSavePage","doStop",
                        "onNavigate","onTitle","onStatus","onProgress","onQuit","CurrentURL","Page","URL","Navigate","NewWindow"}},
        {"Flash", {"doPlay","doPause","doStop","doGoToFrame","doBgColor","onPlay","onPause","onStop","CurrentFrame","FileName"}},
        {"HilightMemo", {"doAdd","doClear","doDelete","doText","doLoad","doSave","doHilight","doHilightCaseSens","doAddHilightStrings",
                         "doReadOnly","doOverwrite","doCut","doCopy","doPaste","doUndo","doRedo","doEnsureVisible","onChange","onMouseDown","onMouseMove",
                         "Text","Count","EndIdx","SelText","Str","FileName",
                         "doFindReplace","doFindBack","doFindCase","doFindSpaces","doReplaceAll",
                         "doSelectFound","doAutoComplete","doAllowDelim","doAutoSubSpace","doSmartTabs",
                         "doRightMargin","doAutoFocus","doMinWordLen","doWidthACF","doHeightACF",
                         "doIndent","doWidthRightMargin","doAddType","PositionX","PositionY",
                         "SelBeginX","SelBeginY","SelEndX","SelEndY","SelFromX",
                         "SelFromY","SearchResX","SearchResY","PositionMouseX","PositionMouseY",
                         "SelAvailable","CanUndo","CanRedo","TopLine","LeftCol",
                         "LinesPerPage","LinesVisiblePartial","ColumnsVisiblePartial","LineHeight","CharWidth",
                         "MaxLineWidthOnPage","MaxLineWidthInText","WordAtPosMouse","doColorRightMargin","doColorUnderLine",
                         "doInsert","doSetCaret","doViewToCaret","doTopLine","doLeftCol",
                         "doReplaceSelect","doDeleteSelect","doSetSelBegin","doSetSelEnd","doSetSelFrom",
                         "doSelectWordUnderCursor","doIndentSelect","doSetBookMIdx","doGetBookMIdx","doFind",
                         "doHilightStrings","doHilightFont","doAutoCompStrings","doShowAutoComp","doHideAutoComp",
                         "doClearAutoComp","doLoadAutoCompl","doSaveAutoCompl","doLoadHiLight","doSaveHiLight",
                         "onBookMIdx","onGetBookMIdx","onClickUnderLineStr","onAutoComp","onAddAutoComp",
                         "onHScroll","onVScroll","WordAtPos","WordAtPosStartX","WordAtPosStartY",
                         "FileNameHiLight","FileNameComplete","SearchStr","ReplaceStr","SearchFrom",
                         "WordPosition","Array"}},
        {"RichEdit", {"doAdd","doFormatSel","doText","doClear","doDelete","doLoad","doSave","doSetSelect","doSetSelStart","doSetSelLength","doUndo","doRedo","onChange","Text","Count","EndIdx","Position","SelText","Str","Color","Style","FileName"}},
        {"Edit", {"onChange","onEnter","Text","Str","doText","doText2","doSelectAll","doPosition","Position"}}
    };
    if (n.name == "PlotPoints" || n.name == "PlotHistogram") return ports.value("PlotLines").contains(name);
    if (n.name == "MenuEx") {
        if (name == "doPopup" || name == "doPopupHere" || name == "doClear" || name == "doInit" || name == "onEndPopup") return false;
        return ports.value("PopupMenuEx").contains(name);
    }
    return n.custom || n.classIndex == CI_MultiElement || n.classIndex == CI_EditMulti ||
           n.name == "Hub" || ports.value(n.name).contains(name) ||
           std::any_of(n.ports.cbegin(), n.ports.cend(), [&](const Port &port) { return port.mirror && port.name == name; });
}

TCodeGenTools callbacks() {
    TCodeGenTools t{};
    t.sdkGetCount = [](id_sdk s) { return s ? int(static_cast<Sdk *>(s)->elements.size()) : 0; };
    t.sdkGetElement = [](id_sdk s, int i) -> id_element { return static_cast<Sdk *>(s)->elements.value(i); };
    t.sdkGetParent = [](id_sdk s) -> id_element { return static_cast<Sdk *>(s)->owner; };
    t.elGetSDK = [](id_element e) -> id_sdk { return node(e)->child ? node(e)->child : node(e)->parent; };
    t.elGetParent = [](id_element e) -> id_sdk { return node(e)->parent; };
    t.elGetFlag = [](id_element e) {
        const auto *n = node(e);
        if (n->name == "PagePanel" || n->name == "DockContent" || n->name == "EditPolyMulti" ||
            n->name == "HubEx" || n->name == "GetDataEx" ||
            (n->parent->polyContainer && n->parent->host == n) ||
            (n->parent->dynamicContainer && n->name == "EditMultiEx")) return ELEMENT_FLG_IS_SYSTEM;
        return (n->entry || n->parent->host == n) ? ELEMENT_FLG_IS_PARENT : 0;
    };
    t.elGetClassIndex = [](id_element e) { return node(e)->classIndex; };
    t.elGetClassName = [](id_element e) {
        auto *n = node(e);
        return n->generatorName.isEmpty() ? n->name.data() : n->generatorName.data();
    };
    t.elGetEID = [](id_element e) { return e ? node(e)->id : 0; };
    t.elGetCodeName = [](id_element e) { return node(e)->name.data(); };
    t.elGetSDKByIndex = [](id_element e, int i) -> id_sdk { return node(e)->childSdks.value(i); };
    t.elGetSDKCount = [](id_element e) { return int(node(e)->childSdks.size()); };
    t.resAddFile = [](const char *file) {
        active->errors.append(QStringLiteral("External resource is not packaged: %1").arg(QString::fromUtf8(file)));
        return 0;
    };
    t.propGetLinkedElement = [](id_element e, const char *key) -> id_element {
        auto *p = named(node(e)->props,key);
        if (!p || p->value.isEmpty()) return nullptr;
        for (auto *candidate : node(e)->parent->elements) {
            auto *name = named(candidate->props,"Name");
            if (name && name->text == p->text) return candidate;
        }
        return nullptr;
    };
    t.arrCount = [](id_array a) {
        if (prop(a)->value.startsWith('[') && prop(a)->value != "[]")
            active->errors.append(QStringLiteral("Unsupported RTCG array: %1").arg(QString::fromUtf8(prop(a)->name)));
        return 0;
    };
    t.arrType = [](id_array a) { return prop(a)->initial.toInt(); };
    t.arrGetItem = [](id_array, int) -> id_prop { return nullptr; };
    t.elGetData = [](id_element e) { return node(e)->state; };
    t.elSetData = [](id_element e, void *v) { node(e)->state = v; };
    t.elGetPropCount = [](id_element e) { return int(node(e)->props.size()); };
    t.elGetProperty = [](id_element e, int i) -> id_prop { return &node(e)->props.at(i); };
    t.elIsDefProp = [](id_element e, int i) { const auto &p = node(e)->props.at(i); return p.initial == p.value && p.darkColor.isEmpty(); };
    // RTCG already uses data_comboEx for property values emitted as C++ expressions.
    t.propGetType = [](id_prop p) { return prop(p)->codeExpression.isEmpty() ? prop(p)->type : data_comboEx; };
    t.propGetName = [](id_prop p) { return prop(p)->name.data(); };
    t.propGetValue = [](id_prop p) -> void * { return p; };
    t.propToInteger = t.dtInt = [](void *p) { return prop(p)->number; };
    t.propToReal = t.dtReal = [](void *p) { return prop(p)->text.toDouble(); };
    t.propToString = [](void *p) { auto *property = prop(p); return property->codeExpression.isEmpty() ? property->text.data() : property->codeExpression.data(); };
    t.dtStr = [](void *p) { return prop(p)->text.data(); };
    t.dtType = [](id_data p) { return prop(p)->dataType; };
    t.elGetPtCount = [](id_element e) { return int(node(e)->ports.size()); };
    t.elGetPt = [](id_element e, int i) -> id_point { return &node(e)->ports.at(i); };
    t.elGetPtName = [](id_element e, const char *s) -> id_point { return named(node(e)->ports, s); };
    t.ptGetLinkPoint = [](id_point p) -> id_point { return port(p)->link; };
    t.ptGetName = [](id_point p) { return port(p)->name.data(); };
    t.ptGetParent = [](id_point p) -> id_element { return port(p)->owner; };
    t.ptGetType = [](id_point p) { return port(p)->kind; };
    t.ptGetDataType = [](id_point p) { return port(p)->type; };
    t.ptGetIndex = [](id_point p) {
        int index = 0;
        for (auto &other : port(p)->owner->ports) {
            if (&other == p) break;
            if (other.kind == port(p)->kind) ++index;
        }
        return index;
    };
    t.pt_dpeGetName = [](id_point p) { return port(p)->dynamicName.data(); };
    t.ptGetRLinkPoint = [](id_point p) -> id_point {
        Port *next = port(p)->link;
        QSet<Port *> visited;
        while (next) {
            auto *across = next->mirror;
            if (!across && (next->owner->name == "HubEx" || next->owner->name == "GetDataEx"))
                across = named(next->owner->ports, next->owner->name == "HubEx" ? "onEvent" : "Data");
            else if (!across) break;
            if (visited.contains(next)) return nullptr;
            visited.insert(next);
            next = across && across != next ? across->link : nullptr;
        }
        return next;
    };
    t.elLinkIs = [](id_element) { return false; };
    t.elLinkMain = [](id_element) -> id_element { return nullptr; };
    t.GetParam = [](short index, void *out) {
        if (index == PARAM_QT_TRACE_EVENTS) {
            *static_cast<int *>(out) = active->trace;
            return 0;
        }
        if (index == PARAM_BUILD_CONTER) return 1;
        if (index != PARAM_CODE_PATH && index != PARAM_PROJECT_NAME) return 1;
        qstrncpy(static_cast<char *>(out), index == PARAM_CODE_PATH ? active->codePath.constData() :
                 active->project.constData(), 256);
        return 0;
    };
    t._Debug = [](const char *msg, int color) {
        if (color == 0xff0000) active->errors.append(QString::fromUtf8(msg));
        return 0;
    };
    return t;
}
}

// LineBreak saves the near end as a virtual ID. LineBreakEx matches named
// endpoints within the same SDK.
void routeCoreHelpers(SchemeDiagram &diagram, bool coreProject) {
    using Endpoint = QPair<int, QString>;
    QSet<int> reserved, editorLayers;
    for (int i = 0; i < diagram.layers.size(); ++i) {
        for (const auto &element : diagram.layers.at(i).elements) {
            reserved.insert(element.id);
            if (const auto primary = lineBreakPrimary(element)) reserved.insert(primary->first);
            if (editorLayers.contains(i) || isCoreAnnotation(element.name))
                for (int child : element.childLayers) editorLayers.insert(child);
        }
    }
    int nextId = 1;
    for (int i = 0; i < diagram.layers.size(); ++i) {
        auto &layer = diagram.layers[i];
        if (editorLayers.contains(i)) { layer = {}; continue; }
        QHash<Endpoint, QList<Endpoint>> routes, outgoing, namedRoutes;
        QSet<int> helpers;
        const auto caption = [](const SchemeElement &element) {
            auto text = element.value("Caption").trimmed();
            if (text.startsWith(u'"') && text.endsWith(u'"')) text = text.mid(1, text.size() - 2);
            return text.isEmpty() ? QStringLiteral("+") : text;
        };
        for (const auto &link : layer.connections)
            outgoing[{layer.elements.at(link.source).id, link.sourcePoint.toCaseFolded()}]
                .append({link.targetId, link.targetPoint});
        for (const auto &element : layer.elements) {
            if (element.name != "LineBreakEx") continue;
            const auto type = element.value("Type").toInt();
            if (type == 1 || type == 3)
                namedRoutes[{type, caption(element)}] += outgoing.value({element.id, type == 1 ? "onevent" : "_data"});
        }
        for (const auto &element : layer.elements) {
            const int id = element.id;
            if (element.name == "LineBreak") {
                const auto primary = lineBreakPrimary(element);
                const bool data = element.value("Type").toInt() == 1;
                routes.insert({primary ? primary->first : id, data ? "var" : "in"},
                              outgoing.value({id, data ? "data" : "out"}));
            } else if (element.name == "LineBreakEx") {
                const auto type = element.value("Type").toInt();
                if (type == 0 || type == 2)
                    routes.insert({id, type == 0 ? "dowork" : "getvar"}, namedRoutes.value({type + 1, caption(element)}));
            } else if (element.name == "PointHint") {
                routes.insert({id, "method"}, outgoing.value({id, "event"}));
                routes.insert({id, "var"}, outgoing.value({id, "data"}));
            } else if (element.name == "Check") {
                routes.insert({id, "dowork"}, element.value("Check").toInt() == 0 ? outgoing.value({id, "onevent"}) : QList<Endpoint>{});
            } else if (coreProject && element.name == "HubEx") {
                for (int port = 1; port <= 3; ++port)
                    routes.insert({id, QStringLiteral("dowork%1").arg(port)}, outgoing.value({id, "onevent"}));
            } else if (coreProject && element.name == "GetDataEx") {
                for (int port = 1; port <= 3; ++port)
                    routes.insert({id, QStringLiteral("var%1").arg(port)}, outgoing.value({id, "data"}));
            } else if (!isCoreAnnotation(element.name)) {
                continue;
            }
            helpers.insert(id);
        }
        if (helpers.isEmpty()) continue;
        QList<SchemeConnection> wires;
        for (auto link : std::as_const(layer.connections)) {
            if (helpers.contains(layer.elements.at(link.source).id)) continue;
            const Endpoint target{link.targetId, link.targetPoint.toCaseFolded()};
            if (!routes.contains(target) && !helpers.contains(link.targetId)) {
                wires.append(link);
                continue;
            }
            QSet<Endpoint> active;
            QList<Endpoint> targets;
            const auto follow = [&](auto &&visit, const Endpoint &end) -> void {
                const Endpoint key{end.first, end.second.toCaseFolded()};
                if (const auto found = routes.constFind(key); found != routes.cend()) {
                    if (active.contains(key) || active.size() >= 256)
                        fail(QStringLiteral("Cyclic or too deeply nested Core line break"));
                    active.insert(key);
                    for (const auto &next : found.value()) visit(visit, next);
                    active.remove(key);
                } else if (!helpers.contains(end.first)) {
                    if (targets.size() >= 65535) fail(QStringLiteral("Too many Core line break destinations"));
                    targets.append(end);
                }
            };
            follow(follow, {link.targetId, link.targetPoint});
            if (targets.isEmpty()) continue;
            if (targets.size() == 1) {
                link.targetId = targets.first().first;
                link.targetPoint = targets.first().second;
                wires.append(link);
                continue;
            }
            if (target.second == "getvar" || target.second.startsWith("var"))
                fail(QStringLiteral("A Core data line break must have a single destination"));
            while (reserved.contains(nextId)) ++nextId;
            reserved.insert(nextId);
            const int hub = int(layer.elements.size());
            layer.elements.append({coreProject ? QStringLiteral("hcHub") : QStringLiteral("Hub"), nextId,
                {}, {}, {}, {{QStringLiteral("OutCount"), QString::number(targets.size())}}, {}});
            link.targetId = nextId++;
            link.targetPoint = "doEvent1";
            wires.append(link);
            int point = 1;
            for (const auto &end : targets)
                wires.append({hub, end.first, QStringLiteral("onEvent%1").arg(point++), end.second, {}});
        }
        layer.connections = std::move(wires);
        for (auto &element : layer.elements)
            if (helpers.contains(element.id)) { element.name = "InfoTip"; element.child = -1; }
    }
}

static QJsonObject translationDictionary(const SchemeElement &element) {
    QJsonObject words;
    if (const auto items = decodeSchemeArray(element.value("LangWords").trimmed())) {
        for (const auto &item : *items) {
            auto text = item.value.trimmed();
            if (text.startsWith(u'"') && text.endsWith(u'"')) text = text.mid(1, text.size() - 2);
            words.insert(item.name, text);
        }
    }
    return words;
}

static QJsonArray collectCppTranslators(SchemeDiagram &diagram, const QString &packs, bool gui) {
    QJsonArray definitions;
    QJsonObject dictionary;
    for (const auto &layer : diagram.layers)
        for (const auto &element : layer.elements)
            if (element.name == "Translator") {
                const auto words = translationDictionary(element);
                const auto config = elementConfig(packs, QStringLiteral("cpp"), element.name);
                QJsonObject definition{{"LangWords", words}};
                for (const auto &p : config.properties) {
                    const auto name = QString::fromUtf8(p.name);
                    if (name == "LangWords") continue;
                    auto text = element.propertyIndex(name) >= 0 ? element.value(name) : QString::fromUtf8(p.initial);
                    if (text.startsWith(u'"') && text.endsWith(u'"')) text = text.mid(1, text.size() - 2);
                    definition.insert(name, text);
                }
                definitions.append(definition);
                if (!gui)
                    for (auto it = words.constBegin(); it != words.constEnd(); ++it) dictionary.insert(it.key(), it.value());
            }
    for (auto &layer : diagram.layers) {
        for (auto &element : layer.elements) {
            if (element.name == "Translator") { element.name = "InfoTip"; continue; }
            if (gui) continue;
            for (auto &[key, value] : element.properties) {
                if (!element.translatedProperties.contains(key, Qt::CaseInsensitive)) continue;
                auto text = value.trimmed();
                if (text.startsWith(u'"') && text.endsWith(u'"')) text = text.mid(1, text.size() - 2);
                const auto word = dictionary.value(text);
                if (word.isString()) value = u'"' + word.toString() + u'"';
            }
        }
    }
    return definitions;
}

static QHash<QString, QString> russianWidgetTexts(const QString &package) {
    if (package.isEmpty()) return {};
    QFile file(QDir(package).filePath("lang/ru/widgets.ts"));
    if (!file.open(QIODevice::ReadOnly)) return {};
    QHash<QString, QString> translations;
    QXmlStreamReader xml(&file);
    if (!xml.readNextStartElement() || xml.name() != u"TS") return {};
    while (xml.readNextStartElement()) {
        if (xml.name() != u"context") { xml.skipCurrentElement(); continue; }
        QString context;
        while (xml.readNextStartElement()) {
            if (xml.name() == u"name") { context = xml.readElementText(); continue; }
            if (xml.name() != u"message" || context != "HiAsmProject") { xml.skipCurrentElement(); continue; }
            QString source, translation;
            while (xml.readNextStartElement()) {
                if (xml.name() == u"source") source = xml.readElementText();
                else if (xml.name() == u"translation" && !xml.attributes().hasAttribute("type"))
                    translation = xml.readElementText();
                else xml.skipCurrentElement();
            }
            if (!source.isEmpty() && !translation.isEmpty()) translations.insert(source, translation);
        }
    }
    return xml.hasError() ? QHash<QString, QString>{} : translations;
}

QJsonArray collectLinguistMessages(const SchemeDiagram &diagram, const QString &packs, const QString &pack) {
    QJsonArray messages;
    const auto russian = russianWidgetTexts(pack == "cpp" ? packageDirectory(packs, "cpp") :
                                           pack == "fasm2" ? nativePackagePath("cpp") : QString());
    QHash<QString, ElementConfig> configs;
    QSet<QList<QString>> seen;
    for (const auto &layer : diagram.layers) {
        for (const auto &element : layer.elements) {
            const bool textElement = element.name == "TranslateText";
            auto found = configs.constFind(element.name);
            if (found == configs.constEnd())
                found = configs.insert(element.name, elementConfig(packs, pack, element.name));
            const auto &config = found.value();
            const auto rawProperty = [&](const ConfigProperty &definition) {
                const int index = element.propertyIndex(QString::fromUtf8(definition.name));
                return index < 0 ? definition.initial : element.properties.at(index).second.toUtf8();
            };
            const auto property = [&](const ConfigProperty &definition) {
                Property value{definition.name, definition.type, definition.initial, rawProperty(definition), definition.choices};
                value.decode();
                return value;
            };
            const auto append = [&](const QString &context, const QByteArray &text, const QByteArray &comment = {},
                                    bool plural = false) {
                if (text.trimmed().isEmpty()) return;
                const auto source = QString::fromUtf8(text);
                const auto disambiguation = QString::fromUtf8(comment);
                const QList<QString> key{context, source, disambiguation, plural ? QStringLiteral("plural") : QString()};
                if (seen.contains(key)) return;
                seen.insert(key);
                QJsonObject message{{"context", context}, {"source", source}, {"comment", disambiguation}, {"plural", plural}};
                if (context == "HiAsmProject" && !plural && disambiguation.isEmpty() && russian.contains(source))
                    message.insert("ru", russian.value(source));
                messages.append(message);
            };
            if (textElement) {
                QHash<QByteArray, QByteArray> values;
                for (const auto &p : config.properties) values.insert(p.name, property(p).text);
                append(QString::fromUtf8(values.value("Context")), values.value("Source"), values.value("Disambiguation"),
                       values.value("Number").toInt() >= 0);
                continue;
            }
            const auto context = QStringLiteral("HiAsmProject");
            for (const auto &p : config.properties) {
                if (element.name == "ToolBar" && p.name == "Buttons" && p.type == data_array) {
                    if (const auto buttons = decodeSchemeArray(QString::fromUtf8(rawProperty(p)).trimmed())) {
                        for (const auto &button : *buttons) {
                            auto caption = button.name.section(u'=', 0, 0);
                            if (caption == "-") continue;
                            if (caption.startsWith(u'^')) caption.remove(0, 1);
                            if (caption.startsWith(u'+') || caption.startsWith(u'-')) {
                                caption.remove(0, 1);
                                if (caption.startsWith(u'!')) caption.remove(0, 1);
                            }
                            append(context, caption.toUtf8());
                            append(context, button.name.section(u'=', 1).toUtf8());
                        }
                    }
                    continue;
                }
                if (element.name == "CommandCenter" && p.name == "Commands" && p.type == data_array) {
                    if (const auto commands = decodeSchemeArray(QString::fromUtf8(rawProperty(p)).trimmed())) {
                        for (const auto &command : *commands) {
                            const auto separator = command.name.indexOf(u'=');
                            append(context, command.name.mid(separator + 1).toUtf8());
                        }
                    }
                    continue;
                }
                if (p.type != data_str && p.type != data_list && p.type != data_data) continue;
                const bool filter = (element.name == "ODialog" || element.name == "SDialog") && p.name == "Filter";
                const bool panels = (element.name == "StatusBar" || element.name == "StatusBarEx") && p.name == "Panels";
                const bool whole = interfaceTextProperty(element.name, config, p.name) ||
                    element.translatedProperties.contains(QString::fromUtf8(p.name), Qt::CaseInsensitive);
                if (!filter && !panels && !whole) continue;
                const auto value = property(p);
                if (panels) {
                    for (auto line : value.text.split('\n')) {
                        const auto separator = line.lastIndexOf('=');
                        bool fixed = false;
                        if (separator >= 0) line.mid(separator + 1).toInt(&fixed);
                        if (fixed) line.truncate(separator);
                        append(context, line);
                    }
                }
                if (filter) {
                    static const QRegularExpression separators(QStringLiteral(R"(\|\|?|\r?\n)"));
                    auto filterText = QString::fromUtf8(value.text);
                    if (filterText.startsWith(u'"') && filterText.endsWith(u'"'))
                        filterText = filterText.mid(1, filterText.size() - 2);
                    const auto fields = filterText.split(separators);
                    for (qsizetype i = 0; i + 1 < fields.size(); i += 2)
                        append(context, fields.at(i).toUtf8());
                    if (value.text.isEmpty() && pack == "fasm2") append(context, "All files");
                }
                if (whole && (p.type != data_data || value.dataType == data_str)) append(context, value.text);
            }
        }
    }
    return messages;
}

static QByteArray cppStringLiteral(const QString &text) {
    const auto literal = QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact);
    return literal.mid(1, literal.size() - 2);
}

static void appendJsonArray(QByteArray &source, const QJsonArray &array) {
    const auto encoded = QJsonDocument(array).toJson(QJsonDocument::Compact).toBase64();
    source += "QJsonDocument::fromJson(QByteArray::fromBase64(\n";
    for (qsizetype i = 0; i < encoded.size(); i += 512)
        source += '"' + encoded.mid(i, 512) + "\"\n";
    source += ")).array()";
}

static GeneratedScheme generateCoreScheme(const SchemeDiagram &diagram, const QString &packs, bool trace) {
    using Endpoint = QPair<int, QString>;
    QHash<Endpoint, Endpoint> wires;
    QHash<int, int> mirrors;
    QHash<int, int> layerParent, layerContent;
    QSet<int> allIds;
    SchemeLayer layer;
    QHash<int, int> parents;
    for (int i = 0; i < diagram.layers.size(); ++i) {
        const auto &current = diagram.layers.at(i);
        QHash<Endpoint, int> portKinds;
        for (const auto &e : current.elements)
            for (const auto &port : schemeElementPorts(packs, "_base", diagram, e))
                portKinds.insert({e.id,QString::fromUtf8(port.name)},port.kind);
        for (const auto &connection : current.connections) {
            const Endpoint source{current.elements.at(connection.source).id, connection.sourcePoint};
            const Endpoint target{connection.targetId, connection.targetPoint};
            const int a = portKinds.value(source), b = portKinds.value(target);
            if (!((a == pt_Event && b == pt_Work) || (a == pt_Data && b == pt_Var)))
                fail(QStringLiteral("Invalid Core link: %1 -> %2").arg(source.second, target.second));
            if (wires.contains(source)) fail(QStringLiteral("Duplicate Core connection"));
            wires.insert(source, target);
        }
        const auto append = [&](const SchemeElement &element, int parent) {
            layer.elements.append(element);
            parents.insert(element.id, parent);
        };
        const int content = layerContent.value(i, -1);
        // Create the nested container before its child widgets, regardless of file order.
        for (const auto &e : current.elements)
            if (e.id == content) append(e, layerParent.value(i, -1));
        for (const auto &e : current.elements) {
            if (allIds.contains(e.id)) fail(QStringLiteral("Duplicate element ID: %1").arg(e.id));
            allIds.insert(e.id);
            if (e.id == content || mirrors.contains(e.id)) continue;
            const int parent = content >= 0 ? content : layerParent.value(i, -1);
            if (e.child < 0) { append(e, parent); continue; }
            const auto config = elementConfig(packs, "_base", e.name);
            if (config.className != "HCMultiElement" && config.className != "MultiElement" && e.name != "hcChildForm")
                fail(QStringLiteral("Unsupported Core container: %1").arg(e.name));
            int frame = -1, wrapper = -1;
            for (const auto &child : diagram.layers.at(e.child).elements) {
                if (elementConfig(packs, "_base", child.name).isSdkFrame()) frame = child.id;
                if (!config.sub.isEmpty() && child.name == QString::fromUtf8(config.sub)) wrapper = child.id;
            }
            if (frame < 0 || (!config.sub.isEmpty() && wrapper < 0))
                fail(QStringLiteral("Incomplete Core container: %1").arg(e.name));
            mirrors.insert(e.id, frame);
            mirrors.insert(frame, e.id);
            layerParent.insert(e.child, parent);
            layerContent.insert(e.child, wrapper);
        }
    }
    for (int i = 0; i < layer.elements.size(); ++i) {
        const auto &e = layer.elements.at(i);
        // Only actual source points produce runtime connections. Cross frame
        // boundaries in both directions for events and data requests.
        for (const auto &port : elementPorts(elementConfig(packs, "_base", e.name), e.properties)) {
            if (port.kind != pt_Event && port.kind != pt_Data) continue;
            const QString name = QString::fromUtf8(port.name);
            Endpoint point{e.id, name};
            QSet<Endpoint> visited;
            while (wires.contains(point)) {
                if (visited.contains(point)) fail(QStringLiteral("Cyclic Core frame connection"));
                visited.insert(point);
                const auto target = wires.value(point);
                if (!mirrors.contains(target.first)) {
                    layer.connections.append({i, target.first, name, target.second});
                    break;
                }
                point = {mirrors.value(target.first), target.second};
            }
        }
    }
    QJsonArray nodes;
    QJsonArray translators;
    QSet<int> ids;
    QHash<int, QList<ConfigPort>> ports;
    int root = -1;
    for (const auto &e : layer.elements) {
        if (ids.contains(e.id)) fail(QStringLiteral("Duplicate element ID: %1").arg(e.id));
        ids.insert(e.id);
        if (e.name == "InfoTip") continue;
        const auto config = elementConfig(packs, "_base", e.name);
        if (!config.error.isEmpty()) fail(config.error);
        const auto kind = config.className;
        if (!kind.startsWith("HCWE_") && kind != "HCMessage" && kind != "HCOpenDialog" &&
            kind != "HCSaveDialog" && kind != "HCPopupMenu" && kind != "HCDoData" && kind != "HCConsole" &&
            kind != "HCMemory" && kind != "HCHub" && kind != "HCFormatStr" && kind != "HCStrPos" &&
            kind != "HCStrList" && kind != "HCArrayRead" && kind != "HCArrayEnum" && kind != "Translator")
            fail(QStringLiteral("Unsupported Core element: %1").arg(e.name));
        if (kind == "HCWE_Form" || kind == "HCWE_MainForm" || kind == "HCWE_Dialog") {
            const auto &topLevel = diagram.layers.first().elements;
            if (std::any_of(topLevel.cbegin(), topLevel.cend(), [&](const auto &item) { return item.id == e.id; })) {
                if (root != -1) fail(QStringLiteral("Multiple top-level Core forms"));
                root = e.id;
            }
        }
        ports.insert(e.id, elementPorts(config, e.properties));
        QJsonObject props;
        for (const auto &p : config.properties) {
            Property prop{p.name, p.type, p.initial, p.initial, p.choices};
            for (const auto &[name,value] : e.properties)
                if (name.toUtf8().compare(p.name, Qt::CaseInsensitive) == 0) prop.value = value.toUtf8();
            prop.decode();
            QString value = QString::fromUtf8(prop.text);
            if (p.type == data_comboEx) value = QString::number(prop.number);
            if (p.type == data_array) {
                QStringList items;
                if (value.startsWith('[')) {
                    static const QRegularExpression item(QStringLiteral(R"core('(?:[^']*)'\s*=\s*"([^"]*)")core"));
                    auto matches = item.globalMatch(value);
                    while (matches.hasNext()) items.append(matches.next().captured(1));
                }
                value = items.join(u'\n');
            }
            props.insert(QString::fromUtf8(p.name), value);
        }
        if (kind == "Translator") {
            props.insert("LangWords", translationDictionary(e));
            translators.append(props);
            continue;
        }
        nodes.append(QJsonObject{{"id",e.id},{"parent",parents.value(e.id,-1)},{"kind",QString::fromUtf8(kind)},{"props",props},
                                  {"translate",QJsonArray::fromStringList(e.translatedProperties)}});
    }
    if (root == -1) fail(QStringLiteral("Core project requires a form or dialog"));
    QJsonArray links;
    for (const auto &link : layer.connections) {
        const int from = layer.elements.at(link.source).id;
        auto portKind = [&](int id, const QString &name) {
            for (const auto &p : ports.value(id)) if (p.name == name.toUtf8()) return p.kind;
            return 0;
        };
        const int a = portKind(from, link.sourcePoint), b = portKind(link.targetId, link.targetPoint);
        if (!((a == pt_Event && b == pt_Work) || (a == pt_Data && b == pt_Var)))
            fail(QStringLiteral("Invalid Core link: %1 -> %2").arg(link.sourcePoint,link.targetPoint));
        links.append(QJsonArray{from,link.sourcePoint,link.targetId,link.targetPoint});
    }
    QJsonObject project{{"root",root},{"nodes",nodes},{"links",links},
        {"formIcon", QString::fromLatin1(encodedFormIcon(packs, "_base"))}, {"translators",translators}};
    if (trace) project.insert("trace", true);
    const QJsonDocument model(project);
    GeneratedScheme result;
    result.type = ProjectType::Form;
    result.gui = result.core = true;
    result.source = "#include <QByteArray>\nint runCore(int, char **, const QByteArray &);\n"
        "int main(int argc, char **argv) { return runCore(argc, argv, QByteArray::fromBase64(\n";
    const auto encoded = model.toJson(QJsonDocument::Compact).toBase64();
    for (qsizetype i = 0; i < encoded.size(); i += 512)
        result.source += '"' + encoded.mid(i,512) + "\"\n";
    result.source += ")); }\n";
    return result;
}

void expandSchemeLinks(SchemeDiagram &diagram, bool coreProject) {
    const auto cloneLayer = [&](auto &&copy, int sourceLayer) -> int {
        auto clone = diagram.layers.at(sourceLayer);
        const int target = int(diagram.layers.size());
        diagram.layers.append(SchemeLayer{});
        for (auto &element : clone.elements) {
            for (auto &child : element.childLayers) child = copy(copy, child);
            element.child = element.childLayers.value(0, -1);
        }
        diagram.layers[target] = std::move(clone);
        return target;
    };
    const auto layerCount = diagram.layers.size();
    for (qsizetype layerIndex = 0; layerIndex < diagram.layers.size(); ++layerIndex) {
        const auto layer = diagram.layers.at(layerIndex);
        for (qsizetype elementIndex = 0; elementIndex < layer.elements.size(); ++elementIndex) {
            auto element = layer.elements.at(elementIndex);
            if (!element.linkOwner) continue;
            const auto owner = std::find_if(layer.elements.cbegin(), layer.elements.cend(), [&](const auto &candidate) {
                return candidate.id == *element.linkOwner && !candidate.linkOwner && candidate.name == element.name;
            });
            if (owner == layer.elements.cend() || (element.child >= 0 && owner->child < 0) || (coreProject && owner->child >= 0))
                fail(QStringLiteral("Invalid linked element %1").arg(element.id));
            element.properties = linkedProperties(element, *owner);
            if (owner->child >= 0 && element.child < 0) {
                // Keep each linked instance's connections and state independent.
                if (diagram.layers.size() - layerCount > 10000) fail(QStringLiteral("Too many linked child schemes"));
                for (int child : owner->childLayers) element.childLayers.append(cloneLayer(cloneLayer, child));
                element.child = element.childLayers.first();
            }
            diagram.layers[layerIndex].elements[elementIndex] = std::move(element);
        }
    }
}

GeneratedScheme generateCppScheme(const QString &source, const QString &packs,
                                  const QString &library, const QString &projectName, bool trace, bool windowsTarget) {
    static const QRegularExpression make(QStringLiteral(R"(^\s*Make\(([a-zA-Z0-9_]+)\)\s*$)"),
                                         QRegularExpression::MultilineOption);
    const auto package = make.match(source).captured(1).toLower();
    const auto pack = package == "_base" ? package : rtcgPackageBackend(package);
    if (pack.isEmpty()) fail(QStringLiteral("Unknown scheme package"));
    const bool coreProject = pack == "_base";
    static const QRegularExpression externalElement(QStringLiteral(R"(^\s*MakeExt\()"),
        QRegularExpression::MultilineOption);
    if (externalElement.match(source).hasMatch()) fail(QStringLiteral("External elements are not supported yet."));
    auto diagram = readSchemeDiagram(source, pack);
    if (diagram.errorLine) fail(QStringLiteral("Invalid scheme at line %1").arg(diagram.errorLine));
    expandSchemeLinks(diagram, coreProject);
    const auto unfiltered = diagram;
    if (pack == "cpp") PackagePorts::pruneInactivePlatformSchemes(diagram, windowsTarget);
    const auto &root = diagram.layers.first().elements;
    const bool nativeForm = std::any_of(root.cbegin(), root.cend(), [&](const SchemeElement &element) {
        return projectType(element.name, pack) == ProjectType::Form;
    });
    const auto translators = pack == "cpp" ? collectCppTranslators(diagram, packs, nativeForm) : QJsonArray();
    QSet<QByteArray> linguist;
    if (nativeForm && pack == "cpp")
        for (const auto &layer : diagram.layers)
            for (const auto &element : layer.elements)
                if (const auto name = element.name.toUtf8(); PackagePorts::linguist.contains(name)) linguist.insert(name);
    if (coreProject || pack == "cpp") routeCoreHelpers(diagram, coreProject);
    if (coreProject) return generateCoreScheme(diagram, packs, trace);
    Model model;
    const QDir packDir(packs);
    const QDir baseCode(packDir.absoluteFilePath(pack + "/code"));
    QHash<QString, QString> scripts;
    for (const auto &layer : diagram.layers) {
        for (const auto &element : layer.elements) {
            if (scripts.contains(element.name)) continue;
            auto path = packageExtensionFile(package, element.name, "template.hws");
            if (path.isEmpty() && pack != package) path = packageExtensionFile(pack, element.name, "template.hws");
            if (!path.isEmpty() && elementConfig(packs, package, element.name).custom)
                scripts.insert(element.name, path);
        }
    }
    std::unique_ptr<QTemporaryDir> staged;
    if (!scripts.isEmpty()) {
        staged = std::make_unique<QTemporaryDir>(QDir::temp().filePath("hiasm-rtcg-XXXXXX"));
        if (!staged->isValid()) fail(staged->errorString());
        const QDir code(staged->path());
        QDirIterator files(baseCode.path(), QDir::Files, QDirIterator::Subdirectories);
        while (files.hasNext()) {
            const auto path = files.next();
            const auto relative = baseCode.relativeFilePath(path);
            if (!code.mkpath(QFileInfo(relative).path()) || !QFile::copy(path, code.filePath(relative)))
                fail(QStringLiteral("Could not stage RTCG template %1").arg(relative));
        }
        for (auto it = scripts.cbegin(); it != scripts.cend(); ++it)
            if (!QFile::copy(it.value(), code.filePath(it.key() + ".hws")))
                fail(QStringLiteral("Could not stage user RTCG template %1").arg(it.key()));
    }
    model.codePath = ((staged ? staged->path() : baseCode.absolutePath()) + '/').toUtf8();
    model.project = projectName.toUtf8();
    if (model.codePath.size() >= 256 || model.project.size() >= 256) fail(QStringLiteral("RTCG path exceeds its ABI limit."));
    QList<QHash<int, Node *>> layerIds(diagram.layers.size());
    QSet<int> reserved, assigned;
    for (const auto &layer : diagram.layers)
        for (const auto &e : layer.elements) reserved.insert(e.id);
    int spareId = 1;
    Node *entry = nullptr;
    std::deque<Sdk> sdks(diagram.layers.size());
    QSet<int> graphicsChildren;
    QStringList unsupported;
    for (int li = 0; li < diagram.layers.size(); ++li) {
      if (graphicsChildren.contains(li)) continue;
      auto &ids = layerIds[li];
      for (const auto &e : diagram.layers[li].elements) {
        if (ids.contains(e.id)) fail(QStringLiteral("Duplicate element ID: %1").arg(e.id));
        if (e.name == "InfoTip" || (pack == "cpp" && e.name == "Version" && !nativeForm)) {
            ids.insert(e.id, nullptr);
            continue;
        }
         const bool isEntry = projectType(e.name,pack) != ProjectType::Unknown &&
             !(li != 0 && e.name.toUtf8() == sdks[li].hostClass);
        int codeId = e.id;
        if (assigned.contains(codeId)) {
            while (reserved.contains(spareId)) ++spareId;
            codeId = spareId++;
        }
        assigned.insert(codeId);
        auto className = e.name.toUtf8();
        if (pack == "cpp" && className.compare("MemFifo", Qt::CaseInsensitive) == 0) className = "MemFifo";
        model.nodes.push_back({className, codeId, isEntry});
        auto &n = model.nodes.back();
        ids.insert(e.id, &n);
        n.parent = &sdks[li];
        n.parent->elements.append(&n);
        if (!n.parent->host && n.parent->hostClass == n.name) n.parent->host = &n;
        const auto config = elementConfig(packs, package, e.name);
        if (!config.error.isEmpty()) fail(config.error);
        if (pack == "cpp" && graphicsChild(n.name))
            fail(QStringLiteral("Place %1 inside a graphics container").arg(e.name));
        n.custom = config.custom && pack == "cpp";
        const auto platformFlag = pack == "cpp" ? PackagePorts::platformFlags.value(n.name) : PackagePorts::PlatformFlag::None;
        if (platformFlag != PackagePorts::PlatformFlag::None)
            n.props.push_back({"qtPlatformMatch", data_int, {}, PackagePorts::matchesPlatform(platformFlag, windowsTarget) ? "1" : "0", {}});
        if (pack == "cpp" && e.child < 0 && PackagePorts::containerFlag(n.name) != PackagePorts::PlatformFlag::None)
            fail(QStringLiteral("%1 is missing its child scheme").arg(e.name));
        const bool genericPoly = n.name == "PolymorphMulti";
        const bool poly = genericPoly || n.name == "ChildFormPoly" || n.name == "ChildPanelPoly";
        if (pack == "cpp" && graphicsContainer(n.name)) {
            QByteArray items = "[]";
            if (e.child >= 0) {
                if (e.childLayers.size() != 1 || !diagram.layers.at(e.child).connections.isEmpty())
                    fail(QStringLiteral("Invalid graphics container: %1").arg(e.name));
                graphicsChildren.insert(e.child);
                items = graphicsLayout(diagram.layers.at(e.child), packs, n.name);
            }
            n.props.push_back({"qtGraphicsItems", data_str, {}, items, {}});
        } else if (PackagePorts::pageContainer(n.name) || poly) {
            const QString host = poly ? QString::fromUtf8(config.sub) : QStringLiteral("PagePanel");
            QStringList classes;
            for (const auto &[key, value] : e.properties)
                if (key == "Childrens" && !value.isEmpty() && !decodeSchemeLines(value, classes))
                    fail(QStringLiteral("Invalid PageControl class list"));
            if (e.childLayers.size() != classes.size() + 1) fail(QStringLiteral("PageControl class and scheme counts differ"));
            QSet<QString> seen;
            for (qsizetype i = 0; i < e.childLayers.size(); ++i) {
                const auto layer = e.childLayers[i];
                const auto &elements = diagram.layers[layer].elements;
                if (elements.isEmpty() || elements.first().name != "EditPolyMulti" ||
                    (i && !genericPoly && (elements.size() < 2 || elements[1].name != host)))
                    fail(QStringLiteral("Invalid PageControl child scheme"));
                auto *sdk = &sdks[layer];
                sdk->owner = &n;
                sdk->polyContainer = true;
                n.childSdks.append(sdk);
                if (i) {
                    const auto &name = classes[i - 1];
                    if (name.isEmpty() || seen.contains(name.toCaseFolded())) fail(QStringLiteral("Invalid PageControl class name"));
                    seen.insert(name.toCaseFolded());
                    sdk->pageClass = name.toUtf8();
                    sdk->hostClass = host.toUtf8();
                }
            }
            n.child = n.childSdks.first();
            n.props.push_back({poly ? "qtPolyClassCount" : "qtPageClassCount", data_int, {}, QByteArray::number(classes.size()), {}});
        } else if (e.child >= 0) {
            if (n.name != "Panel" && config.className != "MultiElement" && config.className != "MultiElementEx")
                fail(QStringLiteral("Unsupported nested container: %1").arg(e.name));
            if (e.childLayers.size() != 1) fail(QStringLiteral("Unexpected multiple child schemes: %1").arg(e.name));
            const auto mode = n.name == "MultiElementEx" ? e.value("Mode").toInt() : 0;
            n.child = &sdks[e.child];
            n.childSdks.append(n.child);
            n.child->owner = &n;
            n.child->hostClass = config.sub;
            if (mode == 1 || mode == 2) {
                const auto &children = diagram.layers.at(e.child).elements;
                if (children.isEmpty() || children.first().name != "EditMultiEx")
                    fail(QStringLiteral("Invalid MultiElementEx child scheme"));
                n.child->dynamicContainer = true;
                n.generatorName = "qtDynamicMultiElementEx";
                n.props.push_back({"qtPolyClassCount", data_int, {}, "1", {}});
            } else if (n.name != "Panel") n.classIndex = CI_MultiElement;
        } else if (config.className == "EditMulti" || config.className == "EditMultiEx") {
            if (!n.parent->owner) fail(QStringLiteral("Unexpected top-level EditMulti"));
            if (n.parent->dynamicContainer) n.generatorName = "qtDynamicEditMultiEx";
            else n.classIndex = CI_EditMulti;
        }
        if (config.className == "DPLElement" || config.className == "InlineCode" || n.name == "DockWidget" ||
            PackagePorts::namedLibrary(n.name)) n.classIndex = CI_DPLElement;
        if (config.className == "DPElement") n.classIndex = CI_DPElement;
        for (const auto &interfaceName : config.interfaces.split(','))
            if (interfaceName.trimmed() == "ControlManager") n.controlManager = true;
        if (isEntry) {
            if (entry || li != 0) fail(QStringLiteral("Multiple project entry elements"));
            entry = &n;
        }
        for (const auto &p : config.properties)
            n.props.push_back({p.name, ((n.name == "BitBtn" && p.name == "Bitmap") ||
                ((n.name == "Image" || n.name == "AlphaImage") && p.name == "Picture") || (n.name == "PlaySound" && p.name == "Sound") ||
                (n.name == "WaveArray" && p.name == "Waves") ||
                (n.name == "MonthCalendar" && p.name == "Holidays") ||
                (n.name == "ImgBtn" && p.type == data_bitmap) || ((n.name == "ButtonRush" || n.name == "PanelRush") && p.name == "Glyphs") ||
                (n.name == "TransparentManager" && p.name == "Picture") ||
                ((n.name == "TabControl" || n.name == "MenuEx" || n.name == "PopupMenuEx") && p.name == "Bitmaps") || (n.name == "ToolBar" && p.name == "Buttons") ||
                (n.name == "RGN_OutlinePicture" && p.name == "Picture") || (n.name == "RGN_Text" && p.name == "Font") ||
                (graphicsElements().contains(n.name) && (p.type == data_array || p.type == data_bitmap ||
                    p.type == data_icon || p.type == data_jpeg || p.type == data_stream || p.type == data_font)) ||
                (n.name == "IconAnimation" && (p.name == "Bitmaps" || p.name == "IndexArray")) ||
                (n.name == "IndexManager" && p.name == "Index") || (n.name == "CommandCenter" && p.name == "Commands") ||
                ((n.name == "IconsManager" || n.name == "TreeView" || n.name == "TreeViewEx") && p.name == "Icons") ||
                (n.name == "StringTableMT" && (p.name == "Icons" || p.name == "MiscIcons" || p.name == "IconsCheck")) ||
                (n.name == "TreeViewEx" && p.name == "IconsState")) ? data_pixbuf : p.type,
                 p.initial, p.initial, p.choices});
        if (n.name == "PolyGate") {
            if (!n.parent->polyContainer)
                fail(QStringLiteral("Place PolyGate inside a polymorphic container"));
            n.props.push_back({"qtGateSide", data_int, {}, n.parent->pageClass.isEmpty() ? "0" : "1", {}});
        }
        if (n.name == "PagePanel") n.props.push_back({"qtPageClassName", data_str, {}, n.parent->pageClass, {}});
        if (n.name == "MainForm")
            n.props.push_back({"qtPolyForm", data_int, {}, n.parent->polyContainer ? "1" : "0", {}});
        if (n.name == "Panel")
            n.props.push_back({"qtPanelChildren", data_int, {}, n.child ? "1" : "0", {}});
        if ((n.name == "EditPolyMulti" && n.parent->polyContainer) || (n.name == "EditMultiEx" && n.parent->dynamicContainer))
            n.props.push_back({"qtPolyClassName", data_str, {}, n.parent->pageClass, {}});
        if (n.name == "TreeView" || n.name == "TreeViewEx")
            n.props.push_back({"qtExtendedTree", data_int, {}, n.name == "TreeViewEx" ? "1" : "0", {}});
        if (n.name == "StringTable" || n.name == "StringTableMT")
            n.props.push_back({"qtExtendedTable", data_int, {}, n.name == "StringTableMT" ? "1" : "0", {}});
        if (n.name == "MenuEx" || n.name == "PopupMenuEx")
            n.props.push_back({"qtExtendedMainMenu", data_int, {}, n.name == "MenuEx" ? "1" : "0", {}});
        for (const auto &p : elementPorts(config, e.properties)) {
            if (pack == "web" && p.optional && !e.explicitPorts.contains(QString::fromUtf8(p.name), Qt::CaseInsensitive)) {
                const auto &layer = diagram.layers.at(li);
                const bool used = std::any_of(layer.connections.cbegin(), layer.connections.cend(), [&](const auto &wire) {
                    return (layer.elements.at(wire.source).id == e.id && wire.sourcePoint.toUtf8() == p.name) ||
                           (wire.targetId == e.id && wire.targetPoint.toUtf8() == p.name);
                });
                if (!used) continue;
            }
            const auto name = p.name == "doStart" && PackagePorts::systemWorkStart(n.name) ? QByteArray("doStartWork") : p.name;
            n.ports.push_back({name, &n, p.kind, p.type});
            if (n.name == "EditPolyMulti" && n.parent->polyContainer) {
                const int inverted = p.kind % 2 ? p.kind + 1 : p.kind - 1;
                if (n.parent->pageClass.isEmpty()) {
                    auto *owner = n.parent->owner;
                    const int kind = inverted;
                    owner->ports.push_back({p.name, owner, kind, p.type});
                    if (PackagePorts::pageContainer(owner->name)) {
                        static const QHash<QByteArray, QByteArray> lifecycle{
                            {"##add", "pageAdd"}, {"##select", "pageSelect"}, {"##delete", "pageDelete"},
                            {"##clear", "pageClear"}, {"##nselect", "pageSelectName"}, {"##count", "pageCount"},
                            {"##index", "pageIndex"}, {"##name", "pageName"}};
                        owner->ports.back().dynamicName = lifecycle.value(p.name);
                        if (owner->ports.back().dynamicName.isEmpty() && kind == pt_Work) owner->ports.back().dynamicName = "pageDispatch";
                        if (owner->ports.back().dynamicName.isEmpty() && kind == pt_Var) owner->ports.back().dynamicName = "pageRead";
                    } else {
                        if (kind == pt_Work) owner->ports.back().dynamicName = "polyWork";
                        if (kind == pt_Var) owner->ports.back().dynamicName = "polyVar";
                    }
                }
                if (!n.parent->pageClass.isEmpty() || n.parent->owner->name == "PolymorphMulti") {
                    auto &port = n.ports.back();
                    if (port.kind == pt_Work) port.dynamicName = "polyEmit";
                    if (port.kind == pt_Var) port.dynamicName = "polyData";
                }
            }
            if (n.name == "EditMultiEx" && n.parent->dynamicContainer) {
                auto *owner = n.parent->owner;
                const int mirror = p.kind % 2 ? p.kind + 1 : p.kind - 1;
                owner->ports.push_back({p.name, owner, mirror, p.type});
                if (mirror == pt_Work) owner->ports.back().dynamicName = "polyWork";
                if (mirror == pt_Var) owner->ports.back().dynamicName = "polyVar";
                if (p.kind == pt_Work) n.ports.back().dynamicName = "polyEmit";
                if (p.kind == pt_Var) n.ports.back().dynamicName = "polyData";
            }
            if (config.className == "Hub") {
                const auto fields = config.sub.split(',').value(p.kind - 1).split('|');
                if (fields.size() == 2) n.ports.back().dynamicName = fields[1];
            }
            if (PackagePorts::namedLibrary(n.name)) {
                if (p.kind == pt_Work) n.ports.back().dynamicName = "qtDllWork";
                if (p.kind == pt_Var) n.ports.back().dynamicName = "qtDllRead";
            } else if (n.name == "CallDLL") {
                if (p.kind == pt_Work) n.ports.back().dynamicName = "doEvent";
                if (p.kind == pt_Var) n.ports.back().dynamicName = "EVar";
            } else if (n.name == "DockWidget") {
                if (p.kind == pt_Work) n.ports.back().dynamicName = "designerWork";
                if (p.kind == pt_Var) n.ports.back().dynamicName = "designerValue";
            } else if (n.classIndex == CI_DPLElement) {
                n.ports.back().dynamicName = config.sub.split(',').value(p.kind - 1).split('|').value(0);
            }
            if (n.classIndex == CI_DPElement && (n.name == "ChanelToIndex" || n.name == "MemFifo")) {
                const auto prefix = config.sub.split(',').value(p.kind - 1).split('|').value(1);
                if (!prefix.isEmpty() && p.name.startsWith(prefix)) n.ports.back().dynamicName = prefix;
            }
            if (n.name == "MultiStrPart" && p.kind == pt_Var)
                n.ports.back().dynamicName = "Part";
            if (n.classIndex == CI_EditMulti) {
                const int mirror = p.kind % 2 ? p.kind + 1 : p.kind - 1;
                auto *owner = n.parent->owner;
                const bool directContainer = owner->name == "DockWidget" || owner->name == "Panel";
                if (directContainer && named(owner->ports, p.name))
                    fail(QStringLiteral("%1 already has a point named %2").arg(QString::fromUtf8(owner->name), QString::fromUtf8(p.name)));
                owner->ports.push_back({p.name, owner, mirror, p.type});
                if (directContainer) {
                    // Forward the frame points while preserving the widget's own points.
                    n.ports.back().mirror = &owner->ports.back();
                    owner->ports.back().mirror = &n.ports.back();
                } else if (pack == "web" && config.className == "EditMulti") {
                    static const QByteArray frameMethods[] = {"", "onEvent", "doWork", "Data", "Var"};
                    static const QByteArray ownerMethods[] = {"", "doWork", "onEvent", "Var", "Data"};
                    n.ports.back().dynamicName = frameMethods[p.kind];
                    owner->ports.back().dynamicName = ownerMethods[mirror];
                } else if (config.className == "EditMultiEx") {
                    static const QByteArray methods[] = {"", "doWork", "onEvent", "getVar", "_Data"};
                    n.ports.back().dynamicName = methods[p.kind];
                    owner->ports.back().dynamicName = methods[mirror];
                }
            }
        }
        for (const auto &[name, value] : e.properties) {
            const auto key = name.toUtf8();
            if (auto *p = named(n.props, key)) p->value = value.toUtf8();
            else if (pack == "cpp" && key.toLower().endsWith(QByteArray(HiasmColors::darkSuffix).toLower())) {
                if (auto *color = named(n.props, key.chopped(qstrlen(HiasmColors::darkSuffix))); color && color->type == data_color)
                    color->darkColor = value.trimmed().toUtf8();
            }
        }
        if (PackagePorts::namedLibrary(n.name)) {
            int events = 0, inputs = 0;
            for (const auto &point : n.ports) {
                if (point.kind == pt_Event && point.name != "onError")
                    n.props.push_back({"qtDllEvent" + QByteArray::number(events++), data_str, {}, point.name, {}});
                if (point.kind == pt_Data)
                    n.props.push_back({"qtDllData" + QByteArray::number(inputs++), data_str, {}, point.name, {}});
            }
            n.props.push_back({"qtDllEventCount", data_int, {}, QByteArray::number(events), {}});
            n.props.push_back({"qtDllDataCount", data_int, {}, QByteArray::number(inputs), {}});
        }
        for (auto &p : n.props) {
            if (pack == "cpp" && n.name == "MainForm" && p.name == "Theme") {
                const auto theme = formThemeValue(diagram, li, e);
                if (!theme.isEmpty()) p.value = theme.toUtf8();
            }
            p.decode();
            const auto name = QString::fromUtf8(p.name);
            if (pack == "cpp" && p.type == data_str && PathProperty::isPath(name) && !p.text.isEmpty() &&
                e.value(name + PathProperty::modeSuffix) == "1") {
                const auto path = PathProperty::normalizedRelativePath(QString::fromUtf8(p.text));
                p.text = path.toUtf8();
                if (n.name == "TranslationCatalog" || n.name == "TsExport" || n.name == "TsImport") {
                    p.schemeRelativePath = true;
                    p.codeExpression = "QDir::current().absoluteFilePath(QString::fromUtf8(" +
                        cppStringLiteral(path) + "))";
                    continue;
                }
            }
            const bool marked = e.translatedProperties.contains(name, Qt::CaseInsensitive);
            const bool automatic = !linguist.isEmpty() && interfaceTextProperty(e.name, config, p.name);
            if (!nativeForm || (translators.isEmpty() && linguist.isEmpty()) || (!marked && !automatic) || p.text.isEmpty() ||
                (p.type != data_str && p.type != data_list && !(p.type == data_data && p.dataType == data_str))) continue;
            p.codeExpression = "hiasm_project_translate(" + cppStringLiteral(QString::fromUtf8(p.text)) + ')';
        }
        if (n.name == "InlineCode" || n.name == "VBScript" || n.name == "VBJScript" || n.name == "Gentee") {
            const auto *prop = named(n.props, n.name == "InlineCode" || n.name == "Gentee" ? QByteArray("Code") : QByteArray("Script"));
            QString code = QString::fromUtf8(prop->value);
            QStringList lines;
            if (decodeSchemeLines(code, lines)) code = lines.join(u'\n');
            else code.replace(QStringLiteral("#13#10"), QStringLiteral("\n"));
            n.props.push_back({"qtToolsCode", data_str, {}, code.toUtf8(), {}});
            n.props.back().decode();
        }
        if (n.name == "StreamArray") {
            QJsonArray initial;
            if (const auto items = decodeSchemeArray(e.value("Streams").trimmed()))
                for (const auto &item : *items) initial.append(QJsonArray{item.name, item.value});
            n.props.push_back({"qtStreamSeed", data_str, {}, QJsonDocument(initial).toJson(QJsonDocument::Compact), {}});
            n.props.back().decode();
        } else if (pack == "cpp" && (n.name == "IntegerArray" || n.name == "RealArray")) {
            const auto *property = named(n.props, n.name == "IntegerArray" ? QByteArray("IntArray") : n.name);
            QJsonArray initial;
            if (const auto items = decodeSchemeArray(QString::fromUtf8(property->value).trimmed()))
                for (const auto &item : *items) initial.append(QJsonArray{item.name, item.value});
            n.props.push_back({"qtArraySeed", data_str, {}, QJsonDocument(initial).toJson(QJsonDocument::Compact), {}});
            n.props.back().decode();
        } else if (n.name == "MemoryStream" || n.name == "TempFileStream") {
            n.props.push_back({"qtStreamSeed", data_str, {}, e.value("Stream").trimmed().toUtf8(), {}});
            n.props.back().decode();
        }
      }
    }
    if (!entry) fail(QStringLiteral("Project entry element not found"));
    GeneratedScheme result;
    result.type = projectType(QString::fromUtf8(entry->name),pack);
    if (trace && (pack != "cpp" || (result.type != ProjectType::Console && result.type != ProjectType::Form)))
        fail(QStringLiteral("Scheme debugging requires a native C++ form or console project."));
    model.trace = trace;
    result.gui = result.type == ProjectType::Form;
    if (pack == "cpp") {
        for (const auto &element : diagram.layers.first().elements) {
            if (element.name != "Version") continue;
            const auto field = [&](const char *name) {
                auto text = element.value(QString::fromLatin1(name));
                if (text.startsWith(u'"') && text.endsWith(u'"')) text = text.mid(1, text.size() - 2);
                return text;
            };
            result.version = field("Version");
            result.description = field("Description");
            result.internalName = field("InternalName");
            result.contact = field("E-mail");
            break;
        }
    }
    result.webWidgets = pack == "cpp" ? schemeWebWidgets(diagram) : SchemeWebWidgets{};
    if (result.webWidgets.needsWebEngine() && !result.gui)
        fail(QStringLiteral("WebBrowser and Flash require a C++ form project."));
    if (auto *mode = named(entry->props, "BuildMode")) result.release = mode->number == 1;
    const auto *target = named(entry->props, "TargetPlatform");
#ifdef Q_OS_WIN
    constexpr int nativeTarget = 1;
#else
    constexpr int nativeTarget = 2;
    if (result.type == ProjectType::WindowsLibrary || result.type == ProjectType::WindowsService ||
        result.type == ProjectType::ControlPanel || result.type == ProjectType::ComExtension)
        fail(QStringLiteral("This project requires Windows"));
#endif
    if (target && target->number && target->number != (windowsTarget ? 1 : nativeTarget))
        fail(QStringLiteral("Select the Native target platform."));
    for (auto &sdk : sdks) if (sdk.polyContainer && sdk.host) {
        auto *frame = sdk.elements.first();
        frame->props.push_back({"qtPolyHostId", data_int, {}, QByteArray::number(sdk.host->id), {}});
        frame->props.back().decode();
    }
    const auto boxLayout = [](const Node &n) {
        return n.name == "HBoxLayout" || n.name == "VBoxLayout" || n.name == "GridLayout" || n.name == "ToolBarLayout";
    };
    const auto layoutName = [](Node &n) {
        const auto *reference = named(n.props, "Layout");
        auto value = reference ? reference->text : QByteArray();
        if (value.startsWith('"') && value.endsWith('"')) value = value.mid(1, value.size() - 2);
        return value == "(empty)" ? QByteArray() : value;
    };
    QHash<Node *, Node *> layoutParents;
    if (result.gui) {
        for (auto &member : model.nodes) {
            auto name = layoutName(member);
            if (name.isEmpty()) continue;
            auto *scope = member.parent;
            while (name.startsWith("parent.") && scope->owner) {
                name.remove(0, 7);
                scope = scope->owner->parent;
            }
            Node *layout = nullptr;
            for (auto *candidate : scope->elements) {
                const auto *property = named(candidate->props, "Name");
                if (!boxLayout(*candidate) || !property || property->text != name) continue;
                if (layout) fail(QStringLiteral("Ambiguous layout: %1").arg(QString::fromUtf8(name)));
                layout = candidate;
            }
            if (!layout) fail(QStringLiteral("Missing or unsupported layout: %1").arg(QString::fromUtf8(name)));
            layoutParents.insert(&member, layout);
        }
        for (auto &member : model.nodes) {
            if (!boxLayout(member)) continue;
            QSet<Node *> ancestors;
            for (auto *ancestor = &member; ancestor; ancestor = layoutParents.value(ancestor)) {
                if (ancestors.contains(ancestor)) fail(QStringLiteral("Cyclic layout reference"));
                ancestors.insert(ancestor);
            }
        }
        QJsonArray alignItems;
        bool usesAlign = false;
        const auto collectAlign = [&](auto &&collect, const Sdk &sdk) -> void {
            for (auto *member : sdk.elements) {
                const auto *alignment = named(member->props, "Align");
                if (alignment && !layoutParents.contains(member)) {
                    int side = qBound(0, alignment->number, 5);
                    if (!side && member->name == "DockWidget" && member->child)
                        side = PackagePorts::dockAlignment(named(member->props, "Area")->number);
                    if (member->name == "LayoutSpacer" && side != 0) {
                        member->props.push_back({"qtDockSpacer", data_int, {}, "1", {}});
                        member->props.back().decode();
                    }
                    alignItems.append(QJsonArray{QString::fromUtf8(member->name + QByteArray::number(member->id)), side});
                    usesAlign |= side != 0 || member->name == "Splitter" || member->name == "HiAsmSDK" || member->name == "UseActiveX";
                }
                for (const auto *child : member->childSdks) collect(collect, *child);
            }
        };
        collectAlign(collectAlign, sdks.front());
        if (usesAlign) {
            entry->props.push_back({"qtAlignItems", data_str, {}, QJsonDocument(alignItems).toJson(QJsonDocument::Compact), {}});
            entry->props.back().decode();
        }
    }
    static const QSet<QByteArray> controls{
        "Application", "BaloonToolTips", "ClipboardHook", "DragText", "DropFile", "HiAsmSDK", "IconAnimation",
        "IconGraph", "Message", "MinMaxSize", "MMTimer", "PopupMenu", "StyleXP", "TaskProgressBar", "Timer", "TrayIcon", "UseActiveX"};
    for (auto &n : model.nodes) {
        if (result.gui && n.name == "DockWidget" && n.child && (!n.child->host || n.child->host->name != "DockContent"))
            fail(QStringLiteral("DockWidget is missing its content area"));
        if (result.gui && n.name == "DockContent") {
            if (!n.parent->owner || n.parent->owner->name != "DockWidget" || n.parent->host != &n)
                fail(QStringLiteral("Place DockContent inside DockWidget"));
            continue;
        }
        if (result.gui && (n.name == "ChildPanel" || n.name == "ChildForm" || n.name == "ChildGroupBox" || n.name == "ChildScrollBox" ||
                          n.name == "ChildPanelEx" || n.name == "ChildFormEx" || n.name == "ChildPanelRush") && (!n.child || !n.child->host))
            fail(QStringLiteral("%1 is missing its inner control").arg(QString::fromUtf8(n.name)));
        static const QList<QByteArray> gui{"DoData", "Hub", "BoxDrawManager", "DS_StaticData", "DS_UserData", "GetIndexData", "FormatStr", "ODialog", "SDialog", "MReadWrite", "MEnumerator", "MListBox", "CtrlPalette", "MenuEx", "PopupMenuEx", "MainForm", "Button", "BitBtn", "Edit", "Label", "CheckBox", "Panel", "ChildPanel", "GroupBox", "ChildForm", "WebBrowser", "Flash",
                                             "ChildGroupBox", "ChildPanelEx", "ChildFormEx", "RadioButton", "TrackBar", "ProgressBar", "ProgressBarRush", "ScrollBar", "UpDown", "ComboBox", "ListBox", "Memo", "HilightMemo", "LED", "FontBox", "ToolBar", "TreeView", "TreeViewEx", "StringTable", "StringTableMT",
                                             "LedNumber", "LedLadder", "StatusBar", "DatePicker", "Image", "AlphaImage", "ImgBtn", "GProgressBar", "Grapher", "Plotter", "PlotLines", "PlotPoints", "PlotHistogram", "VisualShape", "PaintBox", "DriveBox", "ColorBox", "TabControl", "ChildScrollBox", "ScrollBox", "ScrollBarEx", "MultiElement", "MultiElementEx", "EditMulti", "EditMultiEx", "VideoPlayer"};
        static const QList<QByteArray> console{"Entry", "DoData", "hcConsole", "MultiElement", "EditMulti", "MultiElementEx", "EditMultiEx", "Hub", "Data", "Write", "Print", "Math", "Memory", "If", "For", "Counter", "StrCat", "HubEx", "GetDataEx", "Debug", "Code"};
        static const QList<QByteArray> guiUtilities{"Counter", "StrList", "MT_String", "MT_IndexToChanel", "GetDataEx", "HubEx",
            "Case", "Memory", "Switch", "IndexToChanel", "ChanelToIndex", "Registry",
            "BlockFind", "DirTools", "FileSearch", "FileAttributes", "PointXY",
            "FilePart", "WinExec", "Trim", "StrCat", "ChangeMon", "Write"};
        const bool controlClient = n.name == "RedrawManager" || n.name == "DropFileManager" ||
            n.name == "DropTextManager" || n.name == "FontManager" || n.name == "UseExtCursor" ||
            n.name == "UseWinAnimation" || n.name == "RGN_Form";
        const bool mstClient = n.name.startsWith("MST_") && QFileInfo::exists(QDir(packs).filePath(QStringLiteral("cpp/code/hi%1.hws").arg(QString::fromUtf8(n.name))));
        const bool managedWidget = mstClient ||
            PackagePorts::designerWidgets.contains(n.name) || PackagePorts::pageContainer(n.name) ||
            n.name == "ChildFormPoly" || n.name == "ChildPanelPoly" || n.name == "MTStrTbl" || n.name == "CommandCenter" || n.name == "CMD_State" || n.name == "CMD_PopupMenu" ||
            n.name == "CMD_ToolBar" || n.name == "TreeViewTrain" || n.name.startsWith("TVT_") || n.name == "PlotMarker" || n.name == "PlotStream" || n.name == "PlotSeriesMarker" || n.name == "PlotDiffSeries";
        if (!textArtifact(result.type) && !n.entry && !n.custom && !(result.gui ? gui : console).contains(n.name) &&
            !(pack == "cpp" && PackagePorts::platformControl(n.name)) &&
            !(result.gui && (controls.contains(n.name) || PackagePorts::contains(n.name) || graphicsElements().contains(n.name) || windowElements().contains(n.name) ||
                             regionElements().contains(n.name) || guiUtilities.contains(n.name) || managedWidget || n.name == "PlotAxis" || n.name == "PlotMouseValues")) &&
            !(result.gui && (n.name == "ButtonRush" || n.name == "CheckBoxRush" || n.name == "RadioButtonRush" || n.name == "TrackBarRush" || n.name == "ChildPanelRush" || n.name == "PanelRush")) &&
            !(result.gui && (boxLayout(n) || n.name == "LayoutSpacer" || controlClient || n.name == "RichEdit" || n.name == "Splitter" || n.name == "Menu" || n.name == "GLabel" || n.name == "StatusBarEx" || n.name == "TransparentManager" || n.name == "HintManager" || n.name == "UserHintManager" || n.name == "IndexManager" || n.name == "IconsManager" || n.name == "WorkIconsManager" || n.name == "PageControl" || n.name == "PagePanel" || n.name == "EditPolyMulti")))
            fail(QStringLiteral("Unsupported element for this project: %1").arg(QString::fromUtf8(n.name)));
        if (result.gui && PackagePorts::designerWidgets.contains(n.name)) {
            QJsonObject properties;
            QJsonArray translatedWidgetProperties;
            for (const auto &p : n.props) {
                const auto name = QString::fromUtf8(p.name);
                properties.insert(name, QString::fromUtf8(p.text));
                if (p.codeExpression.startsWith("hiasm_project_translate(")) translatedWidgetProperties.append(name);
            }
            const auto json = QJsonDocument(properties).toJson(QJsonDocument::Compact);
            n.props.push_back({"qtDesignerProperties", data_str, {}, json, {}});
            n.props.back().decode();
            if (!translatedWidgetProperties.isEmpty()) {
                const auto fields = QJsonDocument(translatedWidgetProperties).toJson(QJsonDocument::Compact);
                n.props.back().codeExpression = "hiasm_translate_widget_json(" + cppStringLiteral(QString::fromUtf8(json)) +
                    ',' + cppStringLiteral(QString::fromUtf8(fields)) + ')';
            }
            if (n.name == "DockWidget") {
                const bool ownsContent = n.child && std::any_of(n.child->elements.cbegin(), n.child->elements.cend(),
                    [](const Node *child) { return child->name != "DockContent" && child->classIndex != CI_EditMulti; });
                n.props.push_back({"qtDockChildren", data_int, {}, n.child ? "1" : "0", {}});
                n.props.back().decode();
                n.props.push_back({"qtDockOwnContent", data_int, {}, ownsContent ? "1" : "0", {}});
                n.props.back().decode();
            }
            if (n.name == "MdiArea" || n.name == "DockWidget") {
                QJsonObject targets;
                for (auto *candidate : n.parent->elements) {
                    if (candidate == &n || candidate->name == "MainForm" || !candidate->controlManager) continue;
                    const auto *name = named(candidate->props, "Name");
                    if (!name || name->text.isEmpty()) continue;
                    const auto key = QString::fromUtf8(name->text);
                    if (!targets.contains(key))
                        targets.insert(key, QString::fromUtf8(candidate->name + QByteArray::number(candidate->id)));
                }
                n.props.push_back({"qtDesignerTargets", data_str, {}, QJsonDocument(targets).toJson(QJsonDocument::Compact), {}});
                n.props.back().decode();
            }
        }
        const bool printClient = n.name.startsWith("PC_") && graphicsElements().contains(n.name);
        const bool bassClient = n.name.startsWith("BASS_Channel") && PackagePorts::bass.contains(n.name);
        const bool sqlClient = n.name.startsWith("DSC_") && PackagePorts::sql.contains(n.name);
        const bool ftpClient = n.name.startsWith("FTPC_") && PackagePorts::ftp.contains(n.name);
        const bool jabberClient = n.name != "JB_Base" && PackagePorts::jabber.contains(n.name);
        const bool storageClient = n.name.startsWith("STG_") && PackagePorts::storage.contains(n.name);
        const bool dllClient = n.name == "UseLoadDLL";
        if (result.gui && (managedWidget || printClient || bassClient || sqlClient || ftpClient || jabberClient || storageClient || dllClient)) {
            const auto resolve = [&](const char *key, const char *output, const QList<QByteArray> &types) {
                const auto *reference = named(n.props, key);
                auto name = reference ? reference->text : QByteArray();
                if (name.startsWith('"') && name.endsWith('"')) name = name.mid(1, name.size() - 2);
                QByteArray target;
                if (!name.isEmpty() && name != "(empty)") {
                    auto *scope = n.parent;
                    while (name.startsWith("parent.") && scope && scope->owner) {
                        scope = scope->owner->parent;
                        name.remove(0, 7);
                    }
                    for (auto *candidate : scope->elements) {
                        const auto *property = named(candidate->props, "Name");
                        if (!types.contains(candidate->name) || !property || property->text.compare(name, Qt::CaseInsensitive)) continue;
                        if (!target.isEmpty()) fail(QStringLiteral("Ambiguous %1: %2").arg(QString::fromLatin1(key), QString::fromUtf8(name)));
                        target = candidate->name + QByteArray::number(candidate->id);
                    }
                    if (target.isEmpty()) fail(QStringLiteral("Missing %1: %2").arg(QString::fromLatin1(key), QString::fromUtf8(name)));
                }
                n.props.push_back({output, data_str, {}, target, {}});
                n.props.back().decode();
            };
            if (storageClient) resolve("SStorage_DS", "qtStorageTarget", {"SStorage_DS"});
            if (bassClient) resolve("Channel", "qtBassTarget", {"BASS_StreamCreateFile"});
            if (sqlClient) resolve("DSManager", "qtSqlTarget", {"DS_SQLite", "DS_ODBC", "DS_MySQL", "DS_OLEDB"});
            if (ftpClient) resolve("FTP_Client", "qtFtpTarget", {"FTP_Client"});
            if (dllClient) resolve("LoadDllManager", "qtDllTarget", {"DynamicHiDLL"});
            if (jabberClient) resolve("Jabber", "qtJabberTarget", {"JB_Base"});
            if (n.name.startsWith("CMD_")) resolve("CommandCenter", "qtCommandCenter", {"CommandCenter"});
            if (n.name == "CMD_ToolBar") resolve("ToolBar", "qtCommandToolBar", {"ToolBar"});
            if (n.name.startsWith("TVT_")) resolve("TreeView", "qtTreeView", {"TreeViewTrain"});
            if (n.name == "TreeViewTrain") resolve("IconsManager", "qtIconsManager", {"IconsManager"});
            if (n.name == "TVT_DataSource") resolve("DataSource", "qtDataSource", {"DS_StaticData", "DS_UserData"});
            if (mstClient && n.name != "MST_DrawManager") resolve("MSTControl", "qtMstTarget", {"MTStrTbl"});
            if (n.name == "MTStrTbl") {
                resolve("DrawManager", "qtMstDrawManager", {"MST_DrawManager"});
                resolve("SmallIconsManager", "qtMstSmallIcons", {"IconsManager"});
                resolve("LargIconsManager", "qtMstLargeIcons", {"IconsManager"});
            }
            if (printClient) resolve("Document", "qtDocumentTarget", {"DocumentTemplate"});
            if (n.name == "PlotMarker") {
                resolve("Grapher", "qtPlotterTarget", {"Plotter"});
                resolve("AxisX", "qtPlotAxisX", {"PlotAxis"});
                resolve("AxisY", "qtPlotAxisY", {"PlotAxis"});
            }
            if (n.name == "PlotStream" || n.name == "PlotSeriesMarker") resolve("Series", "qtPlotSeries", {"PlotLines", "PlotPoints", "PlotHistogram"});
            if (n.name == "PlotSeriesMarker") resolve("Grapher", "qtPlotterTarget", {"Plotter"});
            if (n.name == "PlotDiffSeries") {
                const QList<QByteArray> types{"PlotLines", "PlotPoints", "PlotHistogram"};
                resolve("Series1", "qtPlotFirst", types);
                resolve("Series2", "qtPlotSecond", types);
                resolve("ResultSeries", "qtPlotResult", types);
                const auto *mask = named(n.props, "Mask");
                const auto formula = mask ? QString::fromUtf8(mask->text) : QString();
                static const QRegularExpression token(QStringLiteral(
                    R"(\s*(%[12]|(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?|[()+*/-]))"));
                QByteArray expression;
                int depth = 0;
                bool operand = true;
                const auto source = formula.trimmed();
                for (qsizetype offset = 0; offset < source.size();) {
                    const auto match = token.match(source, offset, QRegularExpression::NormalMatch,
                        QRegularExpression::AnchorAtOffsetMatchOption);
                    if (!match.hasMatch()) fail(QStringLiteral("Unsupported PlotDiffSeries formula: %1").arg(formula));
                    offset = match.capturedEnd();
                    const auto part = match.captured(1);
                    if (operand && (part == "+" || part == "-" || part == "(")) {
                        if (part == "(") ++depth;
                        expression += part.toLatin1();
                    } else if (!operand && part == ")" && depth > 0) {
                        --depth;
                        expression += ')';
                    } else if (!operand && (part == "+" || part == "-" || part == "*" || part == "/")) {
                        expression += part.toLatin1();
                        operand = true;
                    } else if (operand && (part == "%1" || part == "%2")) {
                        expression += part == "%1" ? "first" : "second";
                        operand = false;
                    } else if (operand) {
                        bool valid = false;
                        const double value = part.toDouble(&valid);
                        if (!valid || !qIsFinite(value)) fail(QStringLiteral("Invalid PlotDiffSeries formula: %1").arg(formula));
                        expression += "double(" + QByteArray::number(value, 'g', 17) + ')';
                        operand = false;
                    } else fail(QStringLiteral("Invalid PlotDiffSeries formula: %1").arg(formula));
                    expression += ' ';
                }
                if (operand || depth) fail(QStringLiteral("Invalid PlotDiffSeries formula: %1").arg(formula));
                n.props.push_back({"qtPlotExpression", data_str, {}, expression, {}});
                n.props.back().decode();
            }
            if (n.name == "MTStrTbl") {
                const auto *style = named(n.props, "Style");
                if (!style || (style->number != 3 && style->number != 4))
                    fail(QStringLiteral("MTStrTbl supports the Report and NoHeader styles on Qt"));
            }
            if (n.name == "MST_RowAction") {
                const auto *action = named(n.props, "Action");
                if (action && action->number >= 4) fail(QStringLiteral("MST_RowAction: this action is not supported on Qt"));
            }
        }
        if (result.gui && boxLayout(n)) {
            QJsonArray children;
            for (auto &memberNode : model.nodes) {
                auto *member = &memberNode;
                if (layoutParents.value(&memberNode) != &n) continue;
                const auto number = [member](const char *key) {
                    const auto *property = named(member->props, key);
                    return property ? property->number : 0;
                };
                children.append(QJsonArray{QString::fromUtf8(member->name + QByteArray::number(member->id)),
                    boxLayout(*member), member->name == "LayoutSpacer", number("Left"), number("Top"),
                    number("Width"), number("Height"), number("WidthScale"), number("HeightScale")});
            }
            n.props.push_back({"qtLayoutItems", data_str, {}, QJsonDocument(children).toJson(QJsonDocument::Compact), {}});
            n.props.back().decode();
            n.props.push_back({"qtNestedLayout", data_int, {}, layoutParents.contains(&n) ? "1" : "0", {}});
            n.props.back().decode();
        }
        if (result.gui && (n.name == "PlotLines" || n.name == "PlotPoints" || n.name == "PlotHistogram" || n.name == "PlotAxis" || n.name == "PlotMouseValues")) {
            const auto *reference = named(n.props, "Grapher");
            auto name = reference ? reference->text : QByteArray();
            if (name.startsWith('"') && name.endsWith('"')) name = name.mid(1, name.size() - 2);
            QByteArray target;
            if (!name.isEmpty() && name != "(empty)") {
                for (auto *candidate : n.parent->elements) {
                    if (candidate->name != "Plotter") continue;
                    const auto *property = named(candidate->props, "Name");
                    if (!property || property->text != name) continue;
                    if (!target.isEmpty()) fail(QStringLiteral("Ambiguous Plotter: %1").arg(QString::fromUtf8(name)));
                    target = candidate->name + QByteArray::number(candidate->id);
                }
                if (target.isEmpty()) fail(QStringLiteral("Missing Plotter: %1").arg(QString::fromUtf8(name)));
            }
            n.props.push_back({"qtPlotterTarget", data_str, {}, target, {}});
            n.props.back().decode();
        }
        if (result.gui && (n.name == "PlotLines" || n.name == "PlotPoints" || n.name == "PlotHistogram")) {
            const auto *shape = named(n.props, "Shape");
            const int marker = n.name == "PlotPoints" ? qBound(0, shape ? shape->number : 0, 3) : -1;
            n.props.push_back({"qtPlotMarker", data_int, {}, QByteArray::number(marker), {}});
            n.props.back().decode();
            n.props.push_back({"qtPlotHistogram", data_int, {}, n.name == "PlotHistogram" ? "1" : "0", {}});
            n.props.back().decode();
            if (n.name == "PlotHistogram") {
                const auto *reference = named(n.props, "Axis");
                auto name = reference ? reference->text : QByteArray();
                if (name.startsWith('"') && name.endsWith('"')) name = name.mid(1, name.size() - 2);
                QByteArray target;
                if (!name.isEmpty() && name != "(empty)") {
                    for (auto *candidate : n.parent->elements) {
                        if (candidate->name != "PlotAxis") continue;
                        const auto *property = named(candidate->props, "Name");
                        if (!property || property->text != name) continue;
                        if (!target.isEmpty()) fail(QStringLiteral("Ambiguous PlotAxis: %1").arg(QString::fromUtf8(name)));
                        target = candidate->name + QByteArray::number(candidate->id);
                    }
                    if (target.isEmpty()) fail(QStringLiteral("Missing PlotAxis: %1").arg(QString::fromUtf8(name)));
                }
                n.props.push_back({"qtPlotBaseline", data_str, {}, target, {}});
                n.props.back().decode();
            }
        }
        if (result.gui && (n.name == "MReadWrite" || n.name == "MEnumerator" || n.name == "MListBox")) {
            const auto *reference = named(n.props, "DataSource");
            auto name = reference ? reference->text : QByteArray();
            if (name.startsWith('"') && name.endsWith('"')) name = name.mid(1, name.size() - 2);
            QByteArray target;
            if (!name.isEmpty() && name != "(empty)") {
                for (auto *candidate : n.parent->elements) {
                    if (candidate->name != "DS_StaticData" && candidate->name != "DS_UserData") continue;
                    const auto *property = named(candidate->props, "Name");
                    if (!property || property->text != name) continue;
                    if (n.name == "MReadWrite" && candidate->name == "DS_UserData")
                        fail(QStringLiteral("MReadWrite requires a data source with indexed access: %1").arg(QString::fromUtf8(name)));
                    if (!target.isEmpty()) fail(QStringLiteral("Ambiguous DataSource: %1").arg(QString::fromUtf8(name)));
                    target = candidate->name + QByteArray::number(candidate->id);
                }
                if (target.isEmpty()) fail(QStringLiteral("Missing or unsupported DataSource: %1").arg(QString::fromUtf8(name)));
            }
            n.props.push_back({"qtDataSource", data_str, {}, target, {}});
            n.props.back().decode();
        }
        if (result.gui && controlClient) {
            QByteArray targetName;
            const auto *reference = named(n.props, "ControlManager");
            auto name = reference ? reference->text : QByteArray();
            if (name.startsWith('"') && name.endsWith('"')) name = name.mid(1, name.size() - 2);
            if (!name.isEmpty() && name != "(empty)") {
                for (auto *candidate : n.parent->elements) {
                    const auto *property = named(candidate->props, "Name");
                    if (!candidate->controlManager || !property || property->text != name) continue;
                    if (!targetName.isEmpty()) fail(QStringLiteral("Ambiguous ControlManager: %1").arg(QString::fromUtf8(name)));
                    targetName = candidate->name + QByteArray::number(candidate->id);
                }
                if (targetName.isEmpty()) fail(QStringLiteral("Missing ControlManager: %1").arg(QString::fromUtf8(name)));
            }
            auto &target = n.props.emplace_back();
            target.name = "qtControlTarget";
            target.type = data_str;
            target.text = targetName;
        }
        const bool listView = n.name == "ComboBox" || n.name == "ListBox" || n.name == "MListBox" || n.name == "CtrlPalette";
        const bool boxDrawOnly = n.name == "DriveBox" || n.name == "ColorBox";
        if (result.gui && (listView || boxDrawOnly || n.name == "WorkIconsManager" ||
                           PackagePorts::pageContainer(n.name))) {
            for (const QByteArray &kind : {QByteArray("IconsManager"), QByteArray("IndexManager"), QByteArray("BoxDrawManager")}) {
                if (!listView && kind != (boxDrawOnly ? "BoxDrawManager" : "IconsManager")) continue;
                const auto *reference = named(n.props, kind);
                auto name = reference ? reference->text : QByteArray();
                if (name.startsWith('"') && name.endsWith('"')) name = name.mid(1, name.size() - 2);
                QByteArray target;
                if (!name.isEmpty() && name != "(empty)") {
                    for (auto *candidate : n.parent->elements) {
                        if (candidate->name != kind) continue;
                        const auto *property = named(candidate->props, "Name");
                        if (!property || property->text != name) continue;
                        if (!target.isEmpty()) fail(QStringLiteral("Ambiguous %1: %2").arg(QString::fromLatin1(kind), QString::fromUtf8(name)));
                        target = candidate->name + QByteArray::number(candidate->id);
                    }
                    if (target.isEmpty()) fail(QStringLiteral("Missing %1: %2").arg(QString::fromLatin1(kind), QString::fromUtf8(name)));
                }
                auto &property = n.props.emplace_back();
                property.name = QByteArray("qt") + kind;
                property.type = data_str;
                property.text = target;
            }
        }
        if (result.gui && n.name == "TransparentManager") {
            if (const auto *aero = named(n.props, "AeroMode"); aero && aero->number != 0)
                fail(QStringLiteral("TransparentManager: AeroMode is not supported by the Qt backend"));
            QByteArray targetName;
            const auto *name = named(n.props, "Name");
            if (name && !name->text.isEmpty()) {
                for (auto *candidate : n.parent->elements) {
                    if (candidate->name != "MainForm") continue;
                    const auto *reference = named(candidate->props, "TransparentManager");
                    if (!reference) continue;
                    auto value = reference->text;
                    if (value.startsWith('"') && value.endsWith('"')) value = value.mid(1, value.size() - 2);
                    if (value != name->text) continue;
                    if (!targetName.isEmpty()) fail(QStringLiteral("TransparentManager is assigned to multiple forms"));
                    targetName = candidate->name + QByteArray::number(candidate->id);
                }
            }
            auto &target = n.props.emplace_back();
            target.name = "qtTransparentTarget";
            target.type = data_str;
            target.text = targetName;
        }
        if (result.gui && (n.name == "HintManager" || n.name == "UserHintManager")) {
            QByteArray targets;
            const auto *name = named(n.props, "Name");
            if (name && !name->text.isEmpty()) {
                for (auto *candidate : n.parent->elements) {
                    if (!candidate->controlManager) continue;
                    const auto *reference = named(candidate->props, "HintManager");
                    if (!reference) continue;
                    auto value = reference->text;
                    if (value.startsWith('"') && value.endsWith('"')) value = value.mid(1, value.size() - 2);
                    if (value != name->text) continue;
                    if (!targets.isEmpty()) targets += ',';
                    targets += candidate->name + QByteArray::number(candidate->id);
                }
            }
            auto &property = n.props.emplace_back();
            property.name = "qtHintTargets";
            property.type = data_str;
            property.text = targets;
        }
    }
    // Existing MainForm schemes keep their serialized Backend index. Generate
    // the Qt implementation for both old and new files without rewriting them.
    if (result.gui) {
        auto *backend = named(entry->props, "Backend");
        if (!backend) fail(QStringLiteral("MainForm has no Backend property"));
        backend->number = 1;
        const auto icon = encodedFormIcon(packs, pack);
        entry->props.push_back({"qtFormIconData", data_str, {}, icon, {}});
        entry->props.back().decode();
        QJsonArray catalogs;
        if (linguist.contains("TranslationCatalog")) {
            for (auto &element : model.nodes) {
                if (element.name != "TranslationCatalog") continue;
                const auto *file = named(element.props, "NameDir");
                const auto *load = named(element.props, "AutoLoad");
                if (file && load && load->number == 0) {
                    const auto name = QString::fromUtf8(file->text);
                    catalogs.append(file->schemeRelativePath ? QJsonValue(QJsonObject{{"schemePath", name}}) : QJsonValue(name));
                }
            }
        }
        const auto catalogFiles = catalogs.isEmpty() ? QByteArray() : QJsonDocument(catalogs).toJson(QJsonDocument::Compact).toBase64();
        entry->props.push_back({"qtLinguistFiles", data_str, {}, catalogFiles, {}});
        entry->props.back().decode();
        applyFormColors(*entry, model.nodes);
    }
    for (int li = 0; li < diagram.layers.size(); ++li) {
      if (graphicsChildren.contains(li)) continue;
      const auto &layer = diagram.layers.at(li);
      const auto &ids = layerIds.at(li);
      for (const auto &wire : layer.connections) {
        auto *sourceNode = ids.value(layer.elements.at(wire.source).id);
        auto *targetNode = ids.value(wire.targetId);
        if (!sourceNode || !targetNode || sourceNode->parent != targetNode->parent) fail(QStringLiteral("Missing link endpoint"));
        auto *from = named(sourceNode->ports, wire.sourcePoint.toUtf8());
        auto targetPoint = wire.targetPoint.toUtf8();
        if (targetPoint == "doStart" && PackagePorts::systemWorkStart(targetNode->name)) targetPoint = "doStartWork";
        if (targetNode->name == "RGN_Convertor" && (targetPoint == "doConvert0" || targetPoint == "doConvert1"))
            targetPoint = "doConvert";
        auto *to = named(targetNode->ports, targetPoint);
        if (!from || !to || (result.gui && (!supportedQtPort(*sourceNode, from->name) || !supportedQtPort(*targetNode, to->name)))) {
            unsupported.append(QStringLiteral("Unsupported link: %1.%2 -> %3.%4")
                .arg(QString::fromUtf8(sourceNode->name), wire.sourcePoint, QString::fromUtf8(targetNode->name), wire.targetPoint));
            continue;
        }
        if (from->link || !((from->kind == pt_Event && to->kind == pt_Work) ||
                                        (from->kind == pt_Data && to->kind == pt_Var)))
            fail(QStringLiteral("Invalid connection: %1 -> %2").arg(wire.sourcePoint, wire.targetPoint));
        from->link = to;
        if (!to->link) to->link = from;
      }
    }
    if (!unsupported.isEmpty()) {
        unsupported.removeDuplicates();
        fail(unsupported.join(u'\n'));
    }
    QLibrary rtcg(library);
    using Build = int (*)(TBuildProcessRec *);
    const auto build = reinterpret_cast<Build>(rtcg.resolve("buildProcessProc"));
    if (!build) fail(rtcg.errorString());
    auto api = callbacks();
    TBuildProcessRec request{&api, &sdks.front(), nullptr};
    active = &model;
    const int status = build(&request);
    active = nullptr;
    if (status || !request.result || !model.errors.isEmpty())
        fail(QStringLiteral("RTCG (%1): %2").arg(status).arg(model.errors.join(u'\n')));
    result.source = static_cast<const char *>(request.result);
    if (result.gui && (!translators.isEmpty() || !linguist.isEmpty())) {
        QByteArray translationSource = "#include <QCoreApplication>\n#include <QJsonArray>\n#include <QJsonObject>\n#include <QJsonDocument>\n#include <string>\n";
        if (!linguist.isEmpty()) translationSource += "#include \"linguist_translations.h\"\n";
        if (!translators.isEmpty()) translationSource += "#include \"project_translation.h\"\n";
        if (linguist.contains("TsExport")) {
            translationSource += "static const QJsonArray &hiasm_ts_messages() {\n    static const auto messages = ";
            appendJsonArray(translationSource, collectLinguistMessages(unfiltered, packs, "cpp"));
            translationSource += ";\n    return messages;\n}\n";
        }
        translationSource += "static std::string hiasm_project_translate(const char *source) {\n"
            "    const auto text = QString::fromUtf8(source);\n";
        if (!linguist.isEmpty())
            translationSource += "    const auto translated = QCoreApplication::translate(\"HiAsmProject\", source);\n"
                "    if (translated != text) return translated.toStdString();\n";
        if (!translators.isEmpty()) {
            translationSource += "    static const auto translations = HiasmHelpers::projectTranslations(";
            appendJsonArray(translationSource, translators);
            translationSource += ");\n    return translations.value(text, text).toStdString();\n}\n";
        } else translationSource += "    return text.toStdString();\n}\n";
        translationSource += "[[maybe_unused]] static QString hiasm_translate_widget_json(const char *values, const char *fields) {\n"
            "    auto object = QJsonDocument::fromJson(values).object();\n"
            "    const auto keys = QJsonDocument::fromJson(fields).array();\n"
            "    for (const auto &key : keys) {\n"
            "        const auto name = key.toString();\n"
            "        const auto text = object.value(name).toString().toUtf8();\n"
            "        object.insert(name, QString::fromStdString(hiasm_project_translate(text.constData())));\n"
            "    }\n"
            "    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));\n}\n";
        result.source.prepend(translationSource);
    }
    if (result.gui) {
        QSet<QByteArray> used;
        for (const auto &node : model.nodes) used.insert(node.name);
        if (used.contains("Write")) result.source.prepend("#include <iostream>\n");
        result.sdkControl = used.contains("HiAsmSDK");
        result.activeX = used.contains("UseActiveX");
        result.taskProgress = used.contains("TaskProgressBar");
        if (result.sdkControl)
            result.source.prepend("#include \"sdk_control.h\"\n");
        if (result.activeX || result.taskProgress || used.contains("MinMaxSize") || used.contains("StyleXP"))
            result.source.prepend("#include \"controls_platform.h\"\n");
        const QSet<QByteArray> runtimeControls{"BaloonToolTips", "ClipboardHook", "DragText", "DropFile",
            "IconAnimation", "IconGraph", "Message", "TrayIcon"};
        if (used.intersects(runtimeControls))
            result.source.prepend("#include \"controls_runtime.h\"\n");
        if (used.contains("RGN_Draw"))
            result.source.prepend("#include \"region_draw.h\"\n");
        else if (used.intersects(regionElements()) || used.contains("ScreenShort"))
            result.source.prepend("#include \"region_runtime.h\"\n");
        else if (used.intersects(windowElements()))
            result.source.prepend("#include \"window_runtime.h\"\n");
        if (used.contains("Application"))
            result.source.prepend("#include <QAbstractEventDispatcher>\n");
        if (std::any_of(used.cbegin(), used.cend(), PackagePorts::usesNetwork))
            result.source.prepend("#include \"network_ports.h\"\n");
        if (used.intersects(PackagePorts::sockets)) result.source.prepend("#include \"network_sockets.h\"\n");
        if (used.intersects(PackagePorts::internetServices)) result.source.prepend("#include \"network_services.h\"\n");
        if (used.intersects(PackagePorts::ftp)) result.source.prepend("#include \"network_ftp.h\"\n");
        if (used.intersects(PackagePorts::mail)) result.source.prepend("#include \"network_mail.h\"\n");
        if (used.intersects(PackagePorts::jabber)) result.source.prepend("#include \"network_jabber.h\"\n");
        if (used.contains("Proxy")) result.source.prepend("#include \"network_proxy.h\"\n");
        if (used.intersects(PackagePorts::utilities) || used.contains("StrList") || used.contains("Random"))
            result.source.prepend("#include \"package_utilities.h\"\n");
        if (used.intersects(PackagePorts::logical)) result.source.prepend("#include \"logical_ports.h\"\n");
        if (used.intersects(PackagePorts::tools)) result.source.prepend("#include \"tool_ports.h\"\n");
        if (used.contains("Gentee")) result.source.prepend("#include \"tool_gentee.h\"\n");
        if (used.intersects(QSet<QByteArray>{"InlineCode", "VBScript", "VBJScript", "Gentee"}))
            result.source.prepend("#include \"tool_script.h\"\n");
        if (used.intersects(PackagePorts::crypto)) result.source.prepend("#include \"tool_crypto.h\"\n");
        if (used.contains("Debug")) result.source.prepend("#include \"helper_debug.h\"\n");
        if (used.contains("RSRepair")) result.source.prepend("#include \"tool_rs_repair.h\"\n");
        if (used.intersects(QSet<QByteArray>{"Convertor", "ConvertorEx", "DateConvertor"}))
            result.source.prepend("#include \"tool_conversion.h\"\n");
        if (used.intersects(PackagePorts::arrays)) result.source.prepend("#include \"array_ports.h\"\n");
        if (used.contains("MathParse") || used.contains("FastMathParse"))
            result.source.prepend("#include \"legacy_formula.h\"\n");
        if (used.intersects(PackagePorts::strings) || used.intersects(PackagePorts::logical) ||
            used.intersects(PackagePorts::tools) ||
            used.intersects(PackagePorts::fileTools) ||
            used.intersects(PackagePorts::fileStreams) || used.intersects(PackagePorts::storage) ||
            used.contains("DirectoryChanges"))
            result.source.prepend("#include \"string_ports.h\"\n");
        if (used.intersects(PackagePorts::fileTools) || used.contains("GlobalVar")) result.source.prepend("#include \"file_ports.h\"\n");
        if (used.intersects(QSet<QByteArray>{"FileAttributes", "ShortCut", "Browse", "FilesContextMenu",
                                           "FileSecurity", "ChangeFileSecurity", "FSOwner", "SIDConvertor", "SIDInfo"}))
            result.source.prepend("#include \"file_shell.h\"\n");
        if (used.intersects(PackagePorts::fileStreams) || used.intersects(PackagePorts::storage))
            result.source.prepend("#include \"file_streams.h\"\n");
        if (used.intersects(PackagePorts::storage)) result.source.prepend("#include \"file_storage.h\"\n");
        if (used.intersects(QSet<QByteArray>{"ZLIB", "LZH", "LZMA"}))
            result.source.prepend("#include \"file_compression.h\"\n");
        if (used.contains("LZH")) result.source.prepend("#include \"file_lzh.h\"\n");
        if (used.contains("LZMA")) result.source.prepend("#include \"file_lzma.h\"\n");
        if (used.contains("Charset") || used.contains("StrList") || used.contains("SearchInFile") ||
            used.contains("IntegerArray") || used.contains("RealArray") || used.intersects(PackagePorts::fileStreams) || used.intersects(PackagePorts::storage))
            result.source.prepend("#include \"string_encoding.h\"\n");
        if (used.contains("DirectoryChanges")) result.source.prepend("#include \"directory_watch.h\"\n");
        if (used.contains("DataToFile")) result.source.prepend("#include \"typed_stream.h\"\n");
        if (used.intersects(PackagePorts::serial)) result.source.prepend("#include \"serial_ports.h\"\n");
        if (used.contains("PlatformInfo")) result.source.prepend("#include <QSysInfo>\n");
        if (used.intersects(PackagePorts::designerWidgets))
            result.source.prepend("#include \"designer_widgets.h\"\n");
        if (used.contains("OpenGLWidget")) result.source.prepend("#define HIASM_DESIGNER_OPENGL\n");
        if (used.contains("ToolBox")) result.source.prepend("#include <QToolBox>\n");
        if (used.contains("StackedWidget")) result.source.prepend("#include <QStackedWidget>\n");
        if (used.intersects(PackagePorts::specialDevices)) result.source.prepend("#include \"special_devices.h\"\n");
        if (used.intersects(PackagePorts::specialLibraries)) result.source.prepend("#include \"special_dll.h\"\n");
        if (used.intersects(PackagePorts::multimedia)) result.source.prepend("#include \"media_ports.h\"\n");
        if (used.contains("VideoPlayer")) result.source.prepend("#include \"video_player.h\"\n");
        if (used.contains("MediaCapture")) result.source.prepend("#include \"media_capture.h\"\n");
        if (used.intersects(PackagePorts::audioProcessors)) result.source.prepend("#include \"media_audio.h\"\n");
        if (used.contains("MP3_Info")) result.source.prepend("#include \"media_tags.h\"\n");
        if (used.contains("PlayMIDI")) result.source.prepend("#include \"media_midi.h\"\n");
        if (used.intersects(PackagePorts::bass)) result.source.prepend("#include \"bass_ports.h\"\n");
        if (used.intersects(PackagePorts::sql)) result.source.prepend("#include \"sql_ports.h\"\n");
        if (used.contains("ODBC")) result.source.prepend("#include \"sql_odbc.h\"\n");
        if (used.intersects(PackagePorts::systemSync)) result.source.prepend("#include \"system_sync.h\"\n");
        if (used.intersects(PackagePorts::systemInfo)) result.source.prepend("#include \"system_info.h\"\n");
        if (used.intersects(PackagePorts::systemProcess)) result.source.prepend("#include \"system_process.h\"\n");
        if (used.intersects(PackagePorts::systemBenchmark)) result.source.prepend("#include \"system_benchmark.h\"\n");
        if (used.intersects(PackagePorts::systemMail))
            result.source.prepend("#include \"system_mailslot.h\"\n");
        if (used.intersects(PackagePorts::systemDesktop)) result.source.prepend("#include \"system_desktop.h\"\n");
        if (used.intersects(PackagePorts::systemNative)) result.source.prepend("#include \"system_native.h\"\n");
        if (used.contains("Registry")) result.source.prepend("#include \"package_utilities.h\"\n");
        if (used.intersects(PackagePorts::systemInventory)) result.source.prepend("#include \"system_inventory.h\"\n");
        if (used.intersects(PackagePorts::systemDde)) result.source.prepend("#include \"system_dde.h\"\n");
        if (used.contains("Printer")) result.source.prepend("#include \"system_printer.h\"\n");
        if (used.contains("ServiceTools")) result.source.prepend("#include \"system_services.h\"\n");
        if (used.contains("WebCam")) result.source.prepend("#include \"system_camera.h\"\n");
        if (used.contains("TWAIN")) result.source.prepend("#include \"system_scanner.h\"\n");
        if (used.contains("DeviceInfo")) result.source.prepend("#include \"system_devices.h\"\n");
        if (used.contains("Zipper")) result.source.prepend("#include \"system_zip.h\"\n");
        if (used.intersects(graphicsElements())) {
            result.source.prepend("#include \"graphics_raster.h\"\n");
            const QSet<QByteArray> media{"BitmapArray", "Icon", "Jpeg", "PNG", "Gif", "ColorDialog", "ColorShade", "Font",
                "FontsList", "TempFont", "TempFontProc"};
            if (used.intersects(media))
                result.source.prepend("#include \"graphics_media.h\"\n");
            if (used.contains("VectorFields") || used.contains("WaveProcessor"))
                result.source.prepend("#include \"graphics_motion.h\"\n");
            if (std::any_of(used.cbegin(), used.cend(), [](const auto &name) {
                return graphicsContainer(name) || name == "AS_DrawRect" || (name.startsWith("PC_") && graphicsElements().contains(name));
            })) result.source.prepend("#include \"graphics_document.h\"\n");
        }
    }
    if (trace) result.source.prepend("#include \"scheme_trace.h\"\n");
    if (result.gui && result.source.contains("HiasmColors::"))
        result.source.prepend("#include \"widget_theme_colors.h\"\n");
    if (result.gui && result.source.contains("new HiasmVisualShape("))
        result.source.prepend("#include \"visual_shape.h\"\n");
    if (std::any_of(model.nodes.cbegin(), model.nodes.cend(), [](const auto &node) { return node.name == "HilightMemo"; }))
        result.source.prepend("#include \"hilight_memo.h\"\n");
    return result;
}
