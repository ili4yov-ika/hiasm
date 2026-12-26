#pragma once

#include "../../packs/cpp/qt/align_geometry.h"

#include "scheme_diagram.h"
#include <QByteArray>
#include <QHash>
#include <QSet>

namespace PackagePorts {

inline bool nestedPanel(const QString &pack, const QString &name) {
    return pack == "fasm2" && name == "Panel";
}

inline const QSet<QByteArray> network{"Host", "HTTP_Get", "HTTPS_Get", "FTPS_Client",
    "NetInterfaces", "HTTP_PostBuilder", "URLBuilder"};
inline const QSet<QByteArray> sockets{"TCP_Server", "TCP_ServerEx", "TCP_Client", "UDP"};
inline const QSet<QByteArray> internetServices{"Ping", "TCPStat", "TimeOnHost", "NetInterfaceInfo",
    "NetworkLocator", "ModemDial", "HTTP_FileUpload"};
inline const QSet<QByteArray> ftp{"FTP_Client", "WinFTP", "FTPC_DirAction", "FTPC_ReadWrite",
    "FTPC_FileSearch", "FTPC_Rename", "FTPC_DeleteFile"};
inline const QSet<QByteArray> mail{"SMTP", "POP3", "POP3_Parse"};
inline const QSet<QByteArray> jabber{"JB_Base", "JB_Messages", "JB_RosterList", "JB_Subscribe", "JB_XMLConsole"};
inline bool usesNetwork(const QByteArray &name) {
    return network.contains(name) || sockets.contains(name) || internetServices.contains(name) ||
           ftp.contains(name) || mail.contains(name) || jabber.contains(name) || name == "Proxy" || name == "DynDNS";
}

inline const QSet<QByteArray> sql{"MSSQL", "DataGrid", "dbMySQL", "dbMySQL_Query", "dbMySQL_Databases",
    "dbMySQL_Tables", "dbMySQL_Exec", "dbMySQL_ShowQuery", "SQLite_DB", "SQLite_Query", "SQLite_Exec",
    "SQLite_QueryScalar", "ODBC", "OLEdb", "OLEdb_Query", "OLEdb_Session", "DS_SQLite", "DS_OLEDB",
    "DS_ODBC", "DS_MySQL", "DSC_Query", "DSC_Exec", "DSC_QueryScalar"};
inline const QSet<QByteArray> strings{"StrList", "Delete", "Copy", "Insert", "Length", "Charset",
    "StrCat", "StrCatDelim", "StrPad", "FormatStr", "StrPart", "MultiStrData", "MultiStrPart", "Str_Enum",
    "Position", "SearchInFile", "BlockFind", "MultiBlockFind", "StrMask", "StrCase", "Replace",
    "MultiReplace", "Trim", "RE_Search", "RE_Check", "RE_Replace"};
inline const QSet<QByteArray> logical{"Math", "CounterEx", "Random", "MathParse", "If_else",
    "Between", "For", "Repeat", "IntToBits", "BitsToInt", "FastMathParse"};
inline const QSet<QByteArray> arrays{"IntegerArray", "RealArray", "CharArray", "ArrayEnum", "ArrayRW", "Matrix",
    "MatrixRW", "ArrayFilterRepeats", "ArrayCountRepeats", "ArraySort", "ArrayFind", "ArraySum", "ArrayMathStat"};
inline const QSet<QByteArray> tools{"StringBuilder", "Hub", "GetIndexData", "DoData", "EventFromData", "Memory", "ChanelToIndex",
    "IndexToChanel", "Case", "Switch", "Stack", "SampleDelta", "MemFifo", "ChangeMon", "GlobalVar",
    "TimeCounter", "KeyMask", "Informer", "Project", "VisualStrings", "MultiSetParam", "EnvVars",
    "PointXY", "Rect", "PointInRect", "PointInRectParam", "CrossLine", "Convertor", "ConvertorEx", "DateConvertor",
    "FTCG_Tools", "InlineCode", "VBScript", "VBJScript", "Gentee", "PolymorphMulti", "PolyGate", "EnCrypt", "DeCrypt", "EnumKeyContainers", "KeyContainer", "GenKeyPairs", "ExportSessionKey",
    "ImportSessionKey", "CreateSignature", "VerifySignature", "Cryptography", "Hashsum", "CRC16_32", "RSRepair"};
inline const QSet<QByteArray> crypto{"EnCrypt", "DeCrypt", "EnumKeyContainers", "KeyContainer", "GenKeyPairs",
    "ExportSessionKey", "ImportSessionKey", "CreateSignature", "VerifySignature", "Cryptography", "Hashsum", "CRC16_32", "RSRepair"};
inline const QSet<QByteArray> utilities{"Matrix", "FileStream", "MemoryStream", "StreamCopy",
    "Clipboard", "Rect", "Version", "EnvVars", "DirectoryChanges", "DataToFile", "Debug"};
inline const QSet<QByteArray> fileTools{"Dir", "DirTools", "FileTools", "FilePartElm", "FileSearch",
    "FileAttributes", "ShortCut", "Ini", "GlobalVar", "GVarContainer", "Browse", "FilesContextMenu",
    "FileSecurity", "ChangeFileSecurity", "FSOwner", "SIDConvertor", "SIDInfo"};
inline const QSet<QByteArray> fileStreams{"FileStream", "MemoryStream", "DataToFile", "StreamCopy",
    "StreamConvertor", "Stream2Hex", "TempFileStream", "SharedStream", "StreamArray", "StreamPack", "StreamUnPack",
    "ZLIB", "LZH", "LZMA"};
inline const QSet<QByteArray> storage{"SStorage_DS", "STG_Enumerator", "STG_Pack", "STG_Merge",
    "STG_CreateFolder", "STG_Rename", "STG_MoveTo", "STG_CopyTo", "STG_Delete", "STG_GetSize",
    "STG_Exists", "STG_AddFileTo", "STG_ExtractFileFrom"};
inline const QSet<QByteArray> multimedia{"MediaPlayer", "PlaySound", "WaveArray", "Beep", "Volume",
    "Record", "VolControl", "PlayMIDI", "DirectShowPlayer"};
inline const QSet<QByteArray> audioProcessors{"SoundBuffer", "VolumeDetector", "VolumeSummator",
    "VolumeSmoothing", "VolumeEdge", "VolumeComparator"};
inline const QSet<QByteArray> serial{"COM", "COMEX", "EnumCOM", "SerialPort"};
inline const QSet<QByteArray> linguist{"TsExport", "TsImport", "TranslationCatalog", "TranslateText"};
inline const QSet<QByteArray> designerWidgets{
    "ToolButton", "CommandLinkButton", "DialogButtonBox", "ListView", "ModelTreeView", "TableView", "ColumnView",
    "UndoView", "Frame", "MdiArea", "DockWidget", "FontComboBox", "DoubleSpinBox", "TimeEdit", "DateEdit",
    "DateTimeEdit", "Dial", "KeySequenceEdit", "TextBrowser", "GraphicsView", "CalendarWidget", "LCDNumber", "OpenGLWidget"
};

inline bool designerWidget(const QString &pack, const QByteArray &name) {
    return (pack == "cpp" || pack == "fasm2") && designerWidgets.contains(name);
}

inline int dockAlignment(int area) {
    constexpr int sides[]{HiasmAlign::Left, HiasmAlign::Right, HiasmAlign::Top, HiasmAlign::Bottom};
    return sides[qBound(0, area, 3)];
}
inline bool pageContainer(QByteArrayView name) {
    return name == "PageControl" || name == "ToolBox" || name == "StackedWidget";
}

enum class PlatformFlag { None, Win32, Posix, Linux, MacOS, Other };
inline const QHash<QByteArray, PlatformFlag> platformFlags{
    {"Win32Flag", PlatformFlag::Win32}, {"POSIXFlag", PlatformFlag::Posix},
    {"LinuxFlag", PlatformFlag::Linux}, {"MacOSFlag", PlatformFlag::MacOS},
    {"OtherOSFlag", PlatformFlag::Other}
};

inline PlatformFlag containerFlag(const QByteArray &name) {
    constexpr QByteArrayView suffix("Container");
    return name.endsWith(suffix) ? platformFlags.value(name.chopped(suffix.size())) : PlatformFlag::None;
}

inline bool matchesPlatform(PlatformFlag flag, bool windowsTarget = false) {
    if (windowsTarget) return flag == PlatformFlag::Win32;
#if defined(Q_OS_WIN)
    constexpr auto platform = PlatformFlag::Win32;
#elif defined(Q_OS_MACOS)
    constexpr auto platform = PlatformFlag::MacOS;
#elif defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    constexpr auto platform = PlatformFlag::Linux;
#else
    constexpr auto platform = PlatformFlag::Other;
#endif
#ifdef Q_OS_UNIX
    if (flag == PlatformFlag::Posix) return true;
#endif
    return flag == platform;
}

inline bool platformControl(const QByteArray &name) {
    return platformFlags.contains(name) || containerFlag(name) != PlatformFlag::None || name == "PlatformFlagFrame";
}

inline void pruneInactivePlatformSchemes(SchemeDiagram &diagram, bool windowsTarget = false) {
    enum class LayerContents { All, Frame, None };
    QList<LayerContents> modes(diagram.layers.size(), LayerContents::All);
    for (qsizetype i = 0; i < diagram.layers.size(); ++i) {
        auto &layer = diagram.layers[i];
        const auto mode = modes.at(i);
        for (const auto &element : layer.elements) {
            if (mode != LayerContents::All) {
                for (const int child : element.childLayers) modes[child] = LayerContents::None;
            } else {
                const auto flag = containerFlag(element.name.toUtf8());
                if (flag != PlatformFlag::None && !matchesPlatform(flag, windowsTarget))
                    for (const int child : element.childLayers) modes[child] = LayerContents::Frame;
            }
        }
        if (mode == LayerContents::All) continue;
        // The frame keeps the port names usable in the outer scheme.
        layer.elements.removeIf([mode](const SchemeElement &element) {
            return mode == LayerContents::None ||
                (element.name != "PlatformFlagFrame" && element.name != "EditMulti" && element.name != "EditMultiEx");
        });
        layer.connections.clear();
    }
}

inline const QSet<QByteArray> specialDevices{"KeyHook", "LPT", "GamePort", "PortIO"};
inline const QSet<QByteArray> specialLibraries{"CallDLL", "UseHiDLL", "DynamicHiDLL", "UseLoadDLL"};
inline bool namedLibrary(const QByteArray &name) { return name == "UseHiDLL" || name == "DynamicHiDLL"; }
inline const QSet<QByteArray> bass{"BASS_Init", "BASS_Device", "BASS_Volume", "BASS_Version",
    "BASS_StreamCreateFile", "BASS_ChannelPlay", "BASS_ChannelPause", "BASS_ChannelStop",
    "BASS_ChannelPosition", "BASS_ChannelAttribute", "BASS_CPU"};
inline const QSet<QByteArray> systemSync{"Events", "WaitObject", "Sleep", "DeferredEvent", "Thread",
    "MutexThread", "SafeMode", "Mutex", "Synchronize"};
inline const QSet<QByteArray> systemInfo{"MemoryStatus", "CPUUsage", "ComputerInfo", "CPU",
    "Time", "DateDiff", "MonthCalendar"};
inline const QSet<QByteArray> systemProcess{"WinExec", "EnumProcess"};
inline const QSet<QByteArray> systemBenchmark{"BenchmarkCPU", "BenchmarkRAM", "BenchmarkHDD"};
inline const QSet<QByteArray> systemDesktop{"Screen", "Keyboard", "KeyEvent", "MouseEvent", "LedKey", "GHotKey", "DSKSwitch"};
inline const QSet<QByteArray> systemNative{"ExitWindows", "HardDisk", "FSMonitor", "Registry", "CDROM",
    "KeyboardLayout", "Desktop", "SCR", "DefragMemory"};
inline const QSet<QByteArray> systemInventory{"ProcInfo", "AdapterInfo", "DiskInfo", "ProcessInfo", "MotherBoardInfo", "MemoryInfo"};
inline const QSet<QByteArray> systemMail{"MailSlot_Server", "MailSlot_Client"};
inline const QSet<QByteArray> systemDde{"DDEServer", "DDEClient"};

inline bool systemWorkStart(const QByteArray &name) {
    return name == "TimeCounter" || name == "Thread" || name == "MutexThread" || name == "DDEServer" || name == "ServiceTools";
}

inline bool contains(const QByteArray &name) {
    return usesNetwork(name) || sql.contains(name) || utilities.contains(name) || strings.contains(name) || logical.contains(name) || arrays.contains(name) || tools.contains(name) ||
        fileTools.contains(name) || fileStreams.contains(name) || storage.contains(name) ||
        multimedia.contains(name) || audioProcessors.contains(name) || name == "MP3_Info" || name == "MediaCapture" ||
        serial.contains(name) || linguist.contains(name) || bass.contains(name) || name == "PlatformInfo" || platformControl(name) ||
        specialDevices.contains(name) || specialLibraries.contains(name) ||
        systemSync.contains(name) || systemInfo.contains(name) || systemProcess.contains(name) ||
        systemBenchmark.contains(name) || systemDesktop.contains(name) || systemNative.contains(name) ||
        systemInventory.contains(name) || systemMail.contains(name) || systemDde.contains(name) ||
        name == "Printer" || name == "ServiceTools" || name == "WebCam" || name == "TWAIN" ||
        name == "DeviceInfo" || name == "Zipper";
}

}
