// The Qt Designer plugin: found by QUiLoader (like Designer finds it), a .ui file creates the
// widget and sets its Qt properties.
#include <QApplication>
#include <QBuffer>
#include <QColor>
#include <QPluginLoader>
#include <QUiLoader>
#include <QWidget>
#include <QtUiPlugin/QDesignerCustomWidgetInterface>
#include <cstdio>
#include <memory>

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
   <property name="panLimit"><number>3</number></property>
   <property name="backgroundColor"><color><red>10</red><green>20</green><blue>30</blue></color></property>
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
    }
    std::printf("Qt Designer plugin: %s (%d failed check(s))\n", failures == 0 ? "OK" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
