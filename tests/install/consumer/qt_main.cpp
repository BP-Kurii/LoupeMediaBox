// The installed Qt 6 widget: created headless, a designer property forwards to the core.
#include <QApplication>
#include <cstdio>

#include "lmb/qt/loupe_media_box_widget.h"

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    lmb::qt::LoupeMediaBoxWidget view;
    view.setProperty("minimapVisible", true);
    if (!view.box().minimap.visible.get()) {
        std::printf("property not forwarded\n");
        return 1;
    }
    std::printf("qt ok\n");
    return 0;
}
