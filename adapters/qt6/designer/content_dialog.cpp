// Qt Designer: the "Edit Layers..." dialog of LoupeMediaBoxWidget.

#include "content_dialog.h"

#include <QAction>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <QtDesigner/QDesignerFormWindowCursorInterface>
#include <QtDesigner/QDesignerFormWindowInterface>

#include "lmb/qt/loupe_media_box_widget.h"

namespace {

// the text as a JSON object with "layers" (an array alone is the layers); invalid: null
QJsonObject parse(const QString& text, QString* error) {
    const QString t = text.trimmed();
    if (t.isEmpty())
        return QJsonObject{{QStringLiteral("layers"), QJsonArray()}};
    QJsonParseError e{};
    const QJsonDocument doc = QJsonDocument::fromJson(t.toUtf8(), &e);
    if (e.error != QJsonParseError::NoError) {
        if (error)
            *error = QStringLiteral("JSON error at %1: %2").arg(e.offset).arg(e.errorString());
        return {};
    }
    if (doc.isArray())
        return QJsonObject{{QStringLiteral("layers"), doc.array()}};
    return doc.object();
}

// what goes into the property: the layers array alone when there is nothing else
QString serialize(const QJsonObject& o) {
    if (o.size() == 1 && o.contains(QStringLiteral("layers")))
        return QString::fromUtf8(QJsonDocument(o[QStringLiteral("layers")].toArray()).toJson(QJsonDocument::Indented));
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Indented));
}

} // namespace

LoupeMediaBoxContentDialog::LoupeMediaBoxContentDialog(lmb::qt::LoupeMediaBoxWidget* box, QDesignerFormWindowInterface* form,
                                                       QWidget* parent)
    : QDialog(parent), box_(box), form_(form) {
    setWindowTitle(tr("LoupeMediaBox: Layers"));
    resize(720, 560);
    auto* layout = new QVBoxLayout(this);
    auto* help = new QLabel(tr("The layers the box starts with, bottom first, as JSON: "
                               "<code>[{\"source\": \"photo.jpg\"}, {\"name\": \"Title\", \"text\": {\"text\": \"Hello\", \"size\": 48}}, "
                               "{\"kind\": \"group\", \"opacity\": 0.5, \"children\": [...]}]</code>. Each layer may have "
                               "opacity, blendMode, visible, transform, adjustments and a style "
                               "(<code>{\"dropShadow\": {\"enabled\": true}}</code>). Build complex ones in an editor, save a .lmb and import it."),
                            this);
    help->setWordWrap(true);
    layout->addWidget(help);
    json_ = new QPlainTextEdit(this);
    json_->setFont(QFont(QStringLiteral("monospace")));
    json_->setPlainText(box->layerDefinitions());
    layout->addWidget(json_, 1);

    auto* tools = new QHBoxLayout;
    auto* add = new QPushButton(tr("Add Files..."), this);
    auto* import = new QPushButton(tr("Import .lmb..."), this);
    auto* checkButton = new QPushButton(tr("Check"), this);
    tools->addWidget(add);
    tools->addWidget(import);
    tools->addWidget(checkButton);
    tools->addStretch(1);
    layout->addLayout(tools);
    connect(add, &QPushButton::clicked, this, &LoupeMediaBoxContentDialog::addFiles);
    connect(import, &QPushButton::clicked, this, &LoupeMediaBoxContentDialog::importLmb);
    connect(checkButton, &QPushButton::clicked, this, &LoupeMediaBoxContentDialog::check);

    auto* fields = new QFormLayout;
    base_ = new QLineEdit(box->layerBaseDirectory(), this);
    base_->setPlaceholderText(tr("the application's folder (in Designer: the form's folder)"));
    document_ = new QLineEdit(box->documentFile(), this);
    document_->setPlaceholderText(tr("a .lmb or description .json loaded first (optional)"));
    sync_ = new QLineEdit(box->syncWithName(), this);
    sync_->setPlaceholderText(tr("objectName of another LoupeMediaBoxWidget (optional)"));
    fields->addRow(tr("Layer base directory:"), base_);
    fields->addRow(tr("Document file:"), document_);
    fields->addRow(tr("Sync with:"), sync_);
    layout->addLayout(fields);

    status_ = new QLabel(this);
    status_->setWordWrap(true);
    layout->addWidget(status_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        QString error;
        if (!json_->toPlainText().trimmed().isEmpty() && parse(json_->toPlainText(), &error).isEmpty()) {
            status_->setText(error);
            return;
        }
        save();
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

QString LoupeMediaBoxContentDialog::formDirectory() const {
    const QString file = form_ ? form_->fileName() : QString();
    return file.isEmpty() ? QDir::currentPath() : QFileInfo(file).absolutePath();
}

QString LoupeMediaBoxContentDialog::baseDirectory() const {
    return QDir(formDirectory()).absoluteFilePath(base_->text().isEmpty() ? QStringLiteral(".") : base_->text());
}

QString LoupeMediaBoxContentDialog::descriptionJson() const {
    QString error;
    const QJsonObject o = parse(json_->toPlainText(), &error);
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

void LoupeMediaBoxContentDialog::addFiles() {
    QString error;
    QJsonObject o = parse(json_->toPlainText(), &error);
    if (!error.isEmpty()) {
        status_->setText(error);
        return;
    }
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Add Layers"), baseDirectory());
    if (files.isEmpty())
        return;
    QJsonArray layers = o[QStringLiteral("layers")].toArray();
    const QDir base(baseDirectory());
    for (const QString& f : files)
        layers.append(QJsonObject{{QStringLiteral("name"), QFileInfo(f).completeBaseName()},
                                  {QStringLiteral("source"), base.relativeFilePath(f)}});
    o[QStringLiteral("layers")] = layers;
    json_->setPlainText(serialize(o));
    check();
}

void LoupeMediaBoxContentDialog::importLmb() {
    const QString file = QFileDialog::getOpenFileName(this, tr("Import Layers"), baseDirectory(), tr("LoupeMediaBox (*.lmb)"));
    if (file.isEmpty())
        return;
    lmb::LoupeMediaBox scratch;
    std::string error;
    std::vector<std::string> warnings;
    if (!scratch.document.load(file.toStdString(), &error, &warnings)) {
        status_->setText(QString::fromStdString(error));
        return;
    }
    // the document and the layers (the rest are the widget's own properties here)
    const QJsonObject all = QJsonDocument::fromJson(QByteArray::fromStdString(scratch.document.description(baseDirectory().toStdString()))).object();
    QJsonObject o;
    o[QStringLiteral("document")] = all[QStringLiteral("document")];
    o[QStringLiteral("layers")] = all[QStringLiteral("layers")];
    json_->setPlainText(serialize(o));
    check();
}

void LoupeMediaBoxContentDialog::check() {
    QString error;
    parse(json_->toPlainText(), &error);
    if (!error.isEmpty()) {
        status_->setText(error);
        return;
    }
    lmb::LoupeMediaBox scratch;
    std::string err;
    std::vector<std::string> warnings;
    if (!scratch.document.loadDescription(descriptionJson().toStdString(), baseDirectory().toStdString(), &err, &warnings)) {
        status_->setText(QString::fromStdString(err));
        return;
    }
    QString text = tr("%n layer(s) at the top level.", nullptr, static_cast<int>(scratch.layers.count()));
    for (const std::string& w : warnings)
        text += u'\n' + QString::fromStdString(w);
    status_->setText(text);
}

void LoupeMediaBoxContentDialog::save() {
    QString text = json_->toPlainText().trimmed();
    if (!text.isEmpty()) {
        QString error;
        text = serialize(parse(text, &error)).trimmed();
    }
    const auto put = [this](const char* name, const QString& value) {
        if (form_ && form_->cursor())
            form_->cursor()->setWidgetProperty(box_, QString::fromLatin1(name), value); // (undo, marks the form changed)
        else
            box_->setProperty(name, value);
    };
    put("layerDefinitions", text);
    put("layerBaseDirectory", base_->text());
    put("documentFile", document_->text());
    put("syncWithName", sync_->text());
}

LoupeMediaBoxTaskMenu::LoupeMediaBoxTaskMenu(lmb::qt::LoupeMediaBoxWidget* box, QObject* parent)
    : QObject(parent), box_(box), edit_(new QAction(tr("Edit Layers..."), this)) {
    connect(edit_, &QAction::triggered, this, [this] {
        LoupeMediaBoxContentDialog dialog(box_, QDesignerFormWindowInterface::findFormWindow(box_), box_->window());
        dialog.exec();
    });
}

QObject* LoupeMediaBoxTaskMenuFactory::createExtension(QObject* object, const QString& iid, QObject* parent) const {
    if (iid != QLatin1String(Q_TYPEID(QDesignerTaskMenuExtension)))
        return nullptr;
    if (auto* box = qobject_cast<lmb::qt::LoupeMediaBoxWidget*>(object))
        return new LoupeMediaBoxTaskMenu(box, parent);
    return nullptr;
}
