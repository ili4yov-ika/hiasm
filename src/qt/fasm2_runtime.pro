TEMPLATE = lib
TARGET = hiasm-fasm2-runtime
QT = core xml serialport
CONFIG += shared c++17

include(qmake_layout.pri)
!isEmpty(hiasmOutput): DESTDIR = $$hiasmOutput

SOURCES += fasm2_runtime.cpp
HEADERS += ../RTCG/fasm2_runtime_abi.h
LIBS += -lcomdlg32

qtBin = $$[QT_INSTALL_BINS]
CONFIG(debug, debug|release): qtSuffix = d
for(module, $$list(Xml SerialPort)) {
    runtime = Qt6$${module}$${qtSuffix}.dll
    QMAKE_POST_LINK += $$escape_expand(\n\t) $(QINSTALL) $$shell_quote($$shell_path($$qtBin/$$runtime)) $$shell_quote("$(strip $(DESTDIR))$$runtime")
}
