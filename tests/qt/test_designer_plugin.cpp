// The Qt Designer plugin: found by QUiLoader (like Designer finds it), a .ui file creates the
// widget and sets its Qt properties.
#include <QApplication>
#include <QCoreApplication>
#include <QBuffer>
#include <QColor>
#include <QPluginLoader>
#include <QUiLoader>
#include <QWidget>
#include <QtUiPlugin/QDesignerCustomWidgetInterface>
#include <cstdio>
#include <memory>

#include "lmb/qt/loupe_media_box_widget.h"

static int failures = 0;
#define CHECK(c)                                                                 \
    do {                                                                         \
        if (!(c)) {                                                              \
            std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c);          \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    // the plugin itself
    QPluginLoader plugin(QStringLiteral(LMB_DESIGNER_PLUGIN));
    QObject* instance = plugin.instance();
    CHECK(instance != nullptr);
    if (!instance) {
        std::printf("%s\n", qPrintable(plugin.errorString()));
        return 1;
    }
    auto* iface = qobject_cast<QDesignerCustomWidgetInterface*>(instance);
    CHECK(iface != nullptr);
    if (iface) {
        CHECK(iface->name() == QStringLiteral("lmb::qt::LoupeMediaBoxWidget"));
        CHECK(iface->includeFile() == QStringLiteral("lmb/qt/loupe_media_box_widget.h"));
        CHECK(iface->group() == QStringLiteral("LoupeMediaBox"));
        CHECK(iface->domXml().contains(QStringLiteral("<extends>QWidget</extends>")));
        std::unique_ptr<QWidget> w(iface->createWidget(nullptr));
        CHECK(w && w->metaObject()->className() == QByteArray("lmb::qt::LoupeMediaBoxWidget"));
    }
    // a .ui file through QUiLoader, which finds the plugin in <plugin path>/designer
    QUiLoader loader;
    loader.addPluginPath(QStringLiteral(LMB_DESIGNER_DIR));
    CHECK(loader.availableWidgets().contains(QStringLiteral("lmb::qt::LoupeMediaBoxWidget")));
    QByteArray ui = R"(<?xml version="1.0" encoding="UTF-8"?>
<ui version="4.0">
 <class>Form</class>
 <widget class="QWidget" name="Form">
  <widget class="lmb::qt::LoupeMediaBoxWidget" name="view">
   <property name="fitOnLoad"><bool>false</bool></property>
   <property name="autoFit"><bool>true</bool></property>
   <property name="markersEnabled"><bool>true</bool></property>
   <property name="panLimit"><enum>lmb::qt::LoupeMediaBoxWidget::PanLimit::Center</enum></property>
   <property name="backgroundColor"><color><red>10</red><green>20</green><blue>30</blue></color></property>
   <property name="markerSize"><double>11.5</double></property>
   <property name="documentName"><string>Card</string></property>
   <property name="layerBaseDirectory"><string>@DATA@</string></property>
   <property name="layerDefinitions"><string>[{"source": "png/rgba8.png", "opacity": 0.5, "style": {"stroke": {"enabled": true}}},
                                             {"source": "png/missing.png"}]</string></property>
   <property name="syncWithName"><string>other</string></property>
  </widget>
  <widget class="lmb::qt::LoupeMediaBoxWidget" name="other">
  </widget>
 </widget>
 <customwidgets>
  <customwidget>
   <class>lmb::qt::LoupeMediaBoxWidget</class>
   <extends>QWidget</extends>
   <header>lmb/qt/loupe_media_box_widget.h</header>
  </customwidget>
 </customwidgets>
</ui>)";
    ui.replace("@DATA@", QByteArray(LMB_TEST_DATA_DIR));
    QBuffer buffer(&ui);
    std::unique_ptr<QWidget> form(loader.load(&buffer));
    CHECK(form != nullptr);
    QWidget* view = form ? form->findChild<QWidget*>(QStringLiteral("view")) : nullptr;
    CHECK(view != nullptr);
    if (view) {
        CHECK(view->metaObject()->className() == QByteArray("lmb::qt::LoupeMediaBoxWidget"));
        CHECK(view->property("fitOnLoad").toBool() == false);
        CHECK(view->property("autoFit").toBool() == true);
        CHECK(view->property("markersEnabled").toBool() == true);
        CHECK(view->property("panLimit").toInt() == 3);
        CHECK(view->property("backgroundColor").value<QColor>() == QColor(10, 20, 30));
        auto* box = qobject_cast<lmb::qt::LoupeMediaBoxWidget*>(view);
        CHECK(box != nullptr);
        if (box) {
            CHECK(box->box().zoom.panLimit.get() == lmb::PanLimit::Center);
            CHECK(box->box().markers.size.get() == 11.5);
            CHECK(box->box().document.name.get() == "Card");
            CHECK(box->layers.count() == 0); // (built when the event loop runs)
            QCoreApplication::processEvents();
            CHECK(box->layers.count() == 2);
            if (box->layers.count() == 2) {
                CHECK(box->layers[0].opacity.get() == 0.5);
                CHECK(!box->layers[0].image().isNull());
                CHECK(box->layers[0].style().stroke.enabled);
                CHECK(box->layers[1].image().isNull());
            }
            CHECK(box->contentWarnings().size() == 1 && box->contentWarnings().value(0).contains(QStringLiteral("missing.png")));
            CHECK(box->box().syncedBoxes().size() == 1);
            box->setLayerDefinitions(QString());
            box->applyContent();
            CHECK(box->layers.count() == 0);
        }
    }
    std::printf("Qt Designer plugin: %s (%d failed check(s))\n", failures == 0 ? "OK" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
