TEMPLATE = subdirs

!versionAtLeast(QT_VERSION, 6.9.0): error("HiAsm requires Qt 6.9 or later")

include(src/qt/qmake_layout.pri)

SUBDIRS += main_window rtcg core_qt
rtcg.file = src/RTCG/rtcg.pro
main_window.depends = rtcg
main_window.file = src/qt/main_window.pro
core_qt.file = src/qt/core_qt.pro

win32 {
    SUBDIRS += fasm2_runtime
    fasm2_runtime.file = src/qt/fasm2_runtime.pro
    main_window.depends += fasm2_runtime
}
