#pragma once

#include <QPalette>

inline QPalette themePalette(QPalette colors, bool dark, bool explicitLight = true) {
    if (dark) {
        const QColor text("#e6e8eb");
        colors.setColor(QPalette::Window, QColor("#282b30"));
        colors.setColor(QPalette::WindowText, text);
        colors.setColor(QPalette::Base, QColor("#1e2024"));
        colors.setColor(QPalette::AlternateBase, QColor("#30343a"));
        colors.setColor(QPalette::Text, text);
        colors.setColor(QPalette::Button, QColor("#373b42"));
        colors.setColor(QPalette::ButtonText, text);
        colors.setColor(QPalette::Mid, QColor("#747d89"));
        colors.setColor(QPalette::Light, QColor("#545b65"));
        colors.setColor(QPalette::Dark, QColor("#191b1e"));
        colors.setColor(QPalette::ToolTipBase, QColor("#31353b"));
        colors.setColor(QPalette::ToolTipText, text);
        colors.setColor(QPalette::Highlight, QColor("#305e96"));
        colors.setColor(QPalette::HighlightedText, Qt::white);
        colors.setColor(QPalette::Link, QColor("#86bbff"));
        colors.setColor(QPalette::PlaceholderText, QColor("#a1a8b3"));
        for (auto role : {QPalette::WindowText, QPalette::ButtonText, QPalette::Text})
            colors.setColor(QPalette::Disabled, role, QColor("#969da6"));
    }
    if (!dark && explicitLight) {
        // Fusion's standard palette follows the Windows system theme.
        colors = QPalette(QColor("#242629"), QColor("#efefef"), Qt::white, QColor("#b8bcc2"),
                          QColor("#969ba2"), Qt::black, Qt::black, Qt::white, QColor("#f2f3f5"));
        colors.setColor(QPalette::Highlight, QColor("#305e96"));
        colors.setColor(QPalette::HighlightedText, Qt::white);
        colors.setColor(QPalette::AlternateBase, QColor("#f5f6f8"));
        colors.setColor(QPalette::ToolTipBase, QColor("#fffbdc"));
        colors.setColor(QPalette::ToolTipText, Qt::black);
        for (auto role : {QPalette::WindowText, QPalette::ButtonText, QPalette::Text})
            colors.setColor(QPalette::Disabled, role, QColor("#686d73"));
    }
    return colors;
}
