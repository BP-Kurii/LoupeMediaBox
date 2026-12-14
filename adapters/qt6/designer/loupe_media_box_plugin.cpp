// The Qt Designer plugin for LoupeMediaBoxWidget.

#include "loupe_media_box_plugin.h"

#include <QFileInfo>
#include <QIcon>
#include "lmb/qt/loupe_media_box_widget.h"

#ifdef LMB_DESIGNER_TASK_MENU
#include <QtDesigner/QDesignerFormEditorInterface>
#include <QtDesigner/QDesignerFormWindowInterface>
#include <QtDesigner/QDesignerFormWindowManagerInterface>
#include <QtDesigner/QExtensionManager>

#include "content_dialog.h"
#endif

QIcon LoupeMediaBoxDesignerPlugin::icon() const { return QIcon(QStringLiteral(":/lmb/designer/loupe_media_box.png")); }

void LoupeMediaBoxDesignerPlugin::initialize(QDesignerFormEditorInterface* core) {
    if (initialized_)
        return;
    initialized_ = true;
    core_ = core;
#ifdef LMB_DESIGNER_TASK_MENU
    if (core && core->extensionManager())
        core->extensionManager()->registerExtensions(new LoupeMediaBoxTaskMenuFactory(core->extensionManager()),
                                                     Q_TYPEID(QDesignerTaskMenuExtension));
#endif
}

QWidget* LoupeMediaBoxDesignerPlugin::createWidget(QWidget* parent) {
    auto* box = new lmb::qt::LoupeMediaBoxWidget(parent);
#ifdef LMB_DESIGNER_TASK_MENU
    if (core_ && core_->formWindowManager()) {
        // the preview finds relative sources next to the .ui file (the program: next to itself)
        auto useFormFolder = [box] {
            if (QDesignerFormWindowInterface* form = QDesignerFormWindowInterface::findFormWindow(box))
                if (!form->fileName().isEmpty())
                    box->setDefaultBaseDirectory(QFileInfo(form->fileName()).absolutePath());
        };
        QMetaObject::invokeMethod(box, useFormFolder, Qt::QueuedConnection); // (in its form by then)
        QObject::connect(core_->formWindowManager(), &QDesignerFormWindowManagerInterface::activeFormWindowChanged, box, useFormFolder);
    }
#endif
    return box;
}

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
