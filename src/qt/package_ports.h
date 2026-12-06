#pragma once

#include <QByteArray>
#include <QSet>

namespace PackagePorts {

inline const QSet<QByteArray> network{"Host", "HTTP_Get", "HTTPS_Get", "FTPS_Client",
    "NetInterfaces", "HTTP_PostBuilder", "URLBuilder"};
inline const QSet<QByteArray> sql{"SQLite_DB", "SQLite_Query", "SQLite_Exec", "SQLite_QueryScalar",
    "DS_SQLite", "DS_ODBC", "DS_MySQL", "DSC_Query", "DSC_Exec", "DSC_QueryScalar"};
inline const QSet<QByteArray> utilities{"Position", "MultiBlockFind", "RE_Search", "RE_Check", "RE_Replace",
    "Matrix", "MatrixRW", "Random", "MathParse", "FastMathParse", "FileStream", "MemoryStream", "StreamCopy",
    "Clipboard", "Rect", "Version", "EnvVars", "DirectoryChanges", "DataToFile"};
inline const QSet<QByteArray> multimedia{"MediaPlayer", "PlaySound"};
inline const QSet<QByteArray> serial{"COM", "COMEX", "EnumCOM"};
inline const QSet<QByteArray> bass{"BASS_Init", "BASS_Device", "BASS_Volume", "BASS_Version",
    "BASS_StreamCreateFile", "BASS_ChannelPlay", "BASS_ChannelPause", "BASS_ChannelStop",
    "BASS_ChannelPosition", "BASS_ChannelAttribute", "BASS_CPU"};

inline bool contains(const QByteArray &name) {
    return network.contains(name) || sql.contains(name) || utilities.contains(name) ||
        multimedia.contains(name) || serial.contains(name) || bass.contains(name);
}

}
