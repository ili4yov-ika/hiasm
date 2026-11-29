#pragma once

#include <QRect>

namespace HiasmAlign {

// These values are serialized in .sha files in the order used by WinControl.
enum Side { None, Left, Top, Right, Bottom, Client };

inline int pass(int side) {
    if (side == Top || side == Bottom) return 0;
    if (side == Left || side == Right) return 1;
    return 2;
}

inline bool vertical(int side) {
    return side == Top || side == Bottom;
}

inline QRect take(QRect &free, int side, int extent) {
    free.setSize(free.size().expandedTo(QSize(0, 0)));
    if (side == Client) return free;
    QRect area = free;
    if (vertical(side)) {
        const int height = qBound(0, extent, free.height());
        area.setHeight(height);
        if (side == Bottom) area.moveTop(free.y() + free.height() - height);
        else free.translate(0, height);
        free.setHeight(free.height() - height);
    } else {
        const int width = qBound(0, extent, free.width());
        area.setWidth(width);
        if (side == Right) area.moveLeft(free.x() + free.width() - width);
        else free.translate(width, 0);
        free.setWidth(free.width() - width);
    }
    return area;
}

}
