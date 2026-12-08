#ifdef HIASM_TOOLCHAIN_PROBE
#include <QApplication>
#include <QCheckBox>
#include <QTimer>

#ifdef HIASM_QML_TOOLCHAIN_PROBE
#include <QJSEngine>
#endif

int main(int argc, char **argv) {
    QApplication app(argc, argv);
#ifdef HIASM_QML_TOOLCHAIN_PROBE
    QJSEngine javascript;
    if (javascript.evaluate(QStringLiteral("40 + 2")).toInt() != 42) return 1;
#endif
    QCheckBox box;
    box.show();
    QTimer::singleShot(0, &app, [&] { box.click(); app.exit(box.isChecked() ? 0 : 1); });
    return app.exec();
}
#else
#include <iostream>
int main() {
    std::cout << "LLVM-MinGW C++17\n";
    return std::cout ? 0 : 1;
}
#endif
