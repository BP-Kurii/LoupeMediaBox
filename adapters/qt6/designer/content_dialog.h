#pragma once
// Qt Designer: "Edit Layers..." on a LoupeMediaBoxWidget (its context menu, or a double click):
// the layer definitions (JSON), the base directory, the document file and the sync partner,
// with buttons to add picture files, import a .lmb file's layers and check the result.

#include <QDialog>
#include <QExtensionFactory>
#include <QPointer>
#include <QtDesigner/QDesignerTaskMenuExtension>

class QDesignerFormWindowInterface;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
namespace lmb::qt { class LoupeMediaBoxWidget; }

class LoupeMediaBoxContentDialog : public QDialog {
    Q_OBJECT
public:
    LoupeMediaBoxContentDialog(lmb::qt::LoupeMediaBoxWidget* box, QDesignerFormWindowInterface* form, QWidget* parent = nullptr);

private:
    QString formDirectory() const;
    QString baseDirectory() const;
    QString descriptionJson() const; // the text as a whole description
    void addFiles();
    void importLmb();
    void check();
    void save();

    lmb::qt::LoupeMediaBoxWidget* box_;
    QPointer<QDesignerFormWindowInterface> form_;
    QPlainTextEdit* json_;
    QLineEdit* base_;
    QLineEdit* document_;
    QLineEdit* sync_;
    QLabel* status_;
};

class LoupeMediaBoxTaskMenu : public QObject, public QDesignerTaskMenuExtension {
    Q_OBJECT
    Q_INTERFACES(QDesignerTaskMenuExtension)
public:
    LoupeMediaBoxTaskMenu(lmb::qt::LoupeMediaBoxWidget* box, QObject* parent);
    QAction* preferredEditAction() const override { return edit_; }
    QList<QAction*> taskActions() const override { return {edit_}; }

private:
    lmb::qt::LoupeMediaBoxWidget* box_;
    QAction* edit_;
};

class LoupeMediaBoxTaskMenuFactory : public QExtensionFactory {
    Q_OBJECT
public:
    explicit LoupeMediaBoxTaskMenuFactory(QExtensionManager* parent) : QExtensionFactory(parent) {}

protected:
    QObject* createExtension(QObject* object, const QString& iid, QObject* parent) const override;
};
