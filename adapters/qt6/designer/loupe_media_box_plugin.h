#pragma once
// Qt Designer plugin for lmb::qt::LoupeMediaBoxWidget: the widget in Designer's widget box
// (group "LoupeMediaBox") with its Qt properties editable and an "Edit Layers..." dialog;
// .ui files then create it.

#include <QtUiPlugin/QDesignerCustomWidgetInterface>

class LoupeMediaBoxDesignerPlugin : public QObject, public QDesignerCustomWidgetInterface {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QDesignerCustomWidgetInterface")
    Q_INTERFACES(QDesignerCustomWidgetInterface)

public:
    explicit LoupeMediaBoxDesignerPlugin(QObject* parent = nullptr) : QObject(parent) {}

    QString name() const override { return QStringLiteral("lmb::qt::LoupeMediaBoxWidget"); }
    QString group() const override { return QStringLiteral("LoupeMediaBox"); }
    QString toolTip() const override { return QStringLiteral("Image, video and audio view with zoom, layers and a control panel"); }
    QString whatsThis() const override { return toolTip(); }
    QString includeFile() const override { return QStringLiteral("lmb/qt/loupe_media_box_widget.h"); }
    QIcon icon() const override;
    bool isContainer() const override { return false; }
    QWidget* createWidget(QWidget* parent) override;
    bool isInitialized() const override { return initialized_; }
    void initialize(QDesignerFormEditorInterface* core) override; // registers "Edit Layers..." 
    QString domXml() const override;

private:
    bool initialized_ = false;
    QDesignerFormEditorInterface* core_ = nullptr;
};
