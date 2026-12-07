#pragma once

#include <QByteArray>
#include <QSet>

namespace PackagePorts {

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

inline const QSet<QByteArray> sql{"SQLite_DB", "SQLite_Query", "SQLite_Exec", "SQLite_QueryScalar",
    "DS_SQLite", "DS_ODBC", "DS_MySQL", "DSC_Query", "DSC_Exec", "DSC_QueryScalar"};
inline const QSet<QByteArray> utilities{"Position", "MultiBlockFind", "RE_Search", "RE_Check", "RE_Replace",
    "Matrix", "MatrixRW", "Random", "MathParse", "FastMathParse", "FileStream", "MemoryStream", "StreamCopy",
    "Clipboard", "Rect", "Version", "EnvVars", "DirectoryChanges", "DataToFile"};
inline const QSet<QByteArray> multimedia{"MediaPlayer", "PlaySound"};
inline const QSet<QByteArray> serial{"COM", "COMEX", "EnumCOM"};
inline const QSet<QByteArray> specialDevices{"KeyHook", "LPT", "GamePort", "PortIO"};
inline const QSet<QByteArray> specialLibraries{"CallDLL", "UseHiDLL", "DynamicHiDLL", "UseLoadDLL"};
inline bool namedLibrary(const QByteArray &name) { return name == "UseHiDLL" || name == "DynamicHiDLL"; }
inline const QSet<QByteArray> bass{"BASS_Init", "BASS_Device", "BASS_Volume", "BASS_Version",
    "BASS_StreamCreateFile", "BASS_ChannelPlay", "BASS_ChannelPause", "BASS_ChannelStop",
    "BASS_ChannelPosition", "BASS_ChannelAttribute", "BASS_CPU"};

inline bool contains(const QByteArray &name) {
    return usesNetwork(name) || sql.contains(name) || utilities.contains(name) ||
        multimedia.contains(name) || serial.contains(name) || bass.contains(name) ||
        specialDevices.contains(name) || specialLibraries.contains(name);
}

}
