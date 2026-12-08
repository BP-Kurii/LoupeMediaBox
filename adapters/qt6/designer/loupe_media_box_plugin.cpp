// The Qt Designer plugin for LoupeMediaBoxWidget.

#include "loupe_media_box_plugin.h"

#include "lmb/qt/loupe_media_box_widget.h"

QWidget* LoupeMediaBoxDesignerPlugin::createWidget(QWidget* parent) { return new lmb::qt::LoupeMediaBoxWidget(parent); }

QString LoupeMediaBoxDesignerPlugin::domXml() const {
    return QStringLiteral(R"(<ui language="c++">
 <widget class="lmb::qt::LoupeMediaBoxWidget" name="loupeMediaBox">
  <property name="geometry"><rect><x>0</x><y>0</y><width>320</width><height>240</height></rect></property>
 </widget>
 <customwidgets>
  <customwidget>
   <class>lmb::qt::LoupeMediaBoxWidget</class>
   <extends>QWidget</extends>
   <header>lmb/qt/loupe_media_box_widget.h</header>
  </customwidget>
 </customwidgets>
</ui>)");
}
