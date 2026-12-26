#pragma once

#include <string_view>

inline bool fasm2PlatformFlag(std::string_view type) {
    return type == "Win32Flag" || type == "POSIXFlag" || type == "LinuxFlag" ||
           type == "MacOSFlag" || type == "OtherOSFlag";
}

inline bool fasm2PlatformContainer(std::string_view type) {
    constexpr std::string_view suffix = "Container";
    return type.size() > suffix.size() && type.substr(type.size() - suffix.size()) == suffix &&
           fasm2PlatformFlag(type.substr(0, type.size() - suffix.size()));
}

inline bool fasm2ThemedControl(std::string_view type) {
    return type == "MainForm" || type == "Button" || type == "Label" || type == "Edit" ||
           type == "CheckBox" || type == "RadioButton" || type == "GroupBox" || type == "Panel" ||
           type == "Memo" || type == "ComboBox";
}

inline bool supportsFasm2Element(std::string_view type) {
    return fasm2ThemedControl(type) ||
           type == "Hub" || type == "DoData" || type == "Timer" ||
           type == "PlatformInfo" || fasm2PlatformFlag(type) || fasm2PlatformContainer(type) ||
           type == "TsExport" || type == "TsImport" || type == "TranslationCatalog" || type == "TranslateText" ||
           type == "Write" || type == "SerialPort" ||
           type == "ODialog" || type == "SDialog";
}
