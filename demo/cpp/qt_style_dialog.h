#pragma once
// The image editor's "Layer Style" dialog for Qt6, built from the library's schema
// (lmb::layerStyleSchema): the effects on the left (like Photoshop), their settings on the
// right; every change goes straight to the layer (the core's setStyleValue), OK keeps it
// (one undo step), Cancel puts the old style back.

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QListWidget>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdio>
#include <string>

#include "lmb/layer_style.h"

namespace demo {

// the core's part (EditorCore): values as JSON text by path
template <typename Core>
class StyleDialog : public QDialog {
public:
    StyleDialog(Core& core, QWidget* parent) : QDialog(parent), core_(core) {
        setWindowTitle(QStringLiteral("Layer Style"));
        list_ = new QListWidget;
        pages_ = new QStackedWidget;
        connect(list_, &QListWidget::currentRowChanged, pages_, &QStackedWidget::setCurrentIndex);
        connect(list_, &QListWidget::itemChanged, this, [this](QListWidgetItem* it) {
            for (auto& [item, path] : items_)
                if (item == it && !updating_) {
                    core_.setStyleValue(path, it->checkState() == Qt::Checked ? "true" : "false");
                    refresh();
                }
        });
        build(0);
        list_->setFixedWidth(180);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        auto* row = new QHBoxLayout;
        row->addWidget(list_);
        row->addWidget(pages_, 1);
        auto* v = new QVBoxLayout(this);
        v->addLayout(row, 1);
        v->addWidget(buttons);
        resize(640, 520);
    }

private:
    // the list and the pages from the core's entries (again after "Add another" / "Remove")
    void build(int row) {
        updating_ = true;
        list_->clear();
        while (pages_->count() > 0) {
            QWidget* w = pages_->widget(0);
            pages_->removeWidget(w);
            w->deleteLater();
        }
        refreshers_.clear();
        items_.clear();
        for (const auto& e : core_.styleEntries()) {
            auto* item = new QListWidgetItem(QString::fromStdString(e.label), list_);
            const std::string on = e.prefix.empty() ? std::string() : e.prefix + ".enabled";
            if (!on.empty()) { // a checkbox in the list switches the effect
                item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
                item->setCheckState(core_.styleValue(on) == "true" ? Qt::Checked : Qt::Unchecked);
                items_.push_back({item, on});
            }
            auto* page = new QWidget;
            auto* form = new QFormLayout(page);
            if (!e.section->more.empty()) { // more of this kind
                auto* add = new QPushButton(QStringLiteral("Add another"));
                const std::string kind = e.section->key;
                const int at = list_->count() - 1;
                connect(add, &QPushButton::clicked, this, [this, kind] {
                    if (core_.styleAddMore(kind))
                        QMetaObject::invokeMethod(this, [this, kind] { build(firstOf(kind) + core_.styleMoreCount(moreOf(kind))); }, Qt::QueuedConnection);
                });
                auto* buttonRow = new QHBoxLayout;
                buttonRow->addWidget(add);
                if (e.index >= 0) {
                    auto* remove = new QPushButton(QStringLiteral("Remove"));
                    const int index = e.index;
                    connect(remove, &QPushButton::clicked, this, [this, kind, index, at] {
                        if (core_.styleRemoveMore(kind, index))
                            QMetaObject::invokeMethod(this, [this, at] { build(at - 1); }, Qt::QueuedConnection);
                    });
                    buttonRow->addWidget(remove);
                }
                buttonRow->addStretch(1);
                form->addRow(buttonRow);
            }
            for (const lmb::LayerStyleField& f : e.section->fields)
                form->addRow(QString::fromStdString(f.label), editor(e.prefix.empty() ? f.key : e.prefix + "." + f.key, f));
            auto* scroll = new QScrollArea;
            scroll->setWidget(page);
            scroll->setWidgetResizable(true);
            pages_->addWidget(scroll);
        }
        updating_ = false;
        list_->setCurrentRow(std::clamp(row, 0, list_->count() - 1));
    }
    std::string moreOf(const std::string& kind) const {
        for (const auto& e : core_.styleEntries())
            if (e.section->key == kind)
                return e.section->more;
        return {};
    }
    int firstOf(const std::string& kind) const { // the row of a kind's first entry
        int row = 0;
        for (const auto& e : core_.styleEntries()) {
            if (e.section->key == kind)
                return row;
            ++row;
        }
        return 0;
    }

    static std::string quoted(const std::string& s) { return "\"" + s + "\""; }
    static std::string unquoted(const std::string& s) { return s.size() >= 2 && s.front() == '"' ? s.substr(1, s.size() - 2) : s; }
    static QColor color(const std::string& json) {
        unsigned r = 0, g = 0, b = 0, a = 255;
        std::sscanf(unquoted(json).c_str(), "#%2x%2x%2x%2x", &r, &g, &b, &a);
        return QColor(static_cast<int>(r), static_cast<int>(g), static_cast<int>(b), static_cast<int>(a));
    }
    static QIcon swatch(const QColor& c) {
        QPixmap p(24, 14);
        p.fill(c);
        return QIcon(p);
    }

    // one setting's widget; refresh() puts the core's values back into it
    QWidget* editor(const std::string& path, const lmb::LayerStyleField& f) {
        if (f.type == "bool") {
            auto* w = new QCheckBox;
            connect(w, &QCheckBox::toggled, this, [this, path](bool on) { set(path, on ? "true" : "false"); });
            refreshers_.push_back([this, w, path] { w->setChecked(core_.styleValue(path) == "true"); });
            refreshers_.back()();
            return w;
        }
        if (f.type == "number") {
            auto* w = new QDoubleSpinBox;
            w->setRange(f.min, f.max);
            w->setSingleStep(f.step);
            w->setDecimals(f.step < 0.1 ? 2 : f.step < 1 ? 1 : 0);
            connect(w, &QDoubleSpinBox::valueChanged, this, [this, path](double v) { set(path, QString::number(v, 'g', 10).toStdString()); });
            refreshers_.push_back([this, w, path] {
                const std::string v = core_.styleValue(path);
                w->setValue(v.empty() ? 0.0 : std::stod(v));
            });
            refreshers_.back()();
            return w;
        }
        if (f.type == "color") {
            auto* w = new QPushButton;
            connect(w, &QPushButton::clicked, this, [this, w, path] {
                const QColor c = QColorDialog::getColor(color(core_.styleValue(path)), this, QStringLiteral("Color"), QColorDialog::ShowAlphaChannel);
                if (c.isValid()) {
                    char buf[16];
                    std::snprintf(buf, sizeof buf, "#%02x%02x%02x%02x", c.red(), c.green(), c.blue(), c.alpha());
                    set(path, quoted(buf));
                    w->setIcon(swatch(c));
                }
            });
            refreshers_.push_back([this, w, path] { w->setIcon(swatch(color(core_.styleValue(path)))); });
            refreshers_.back()();
            return w;
        }
        auto* w = new QComboBox;
        std::vector<std::string> values; // the JSON text per entry
        if (f.type == "enum") {
            for (const std::string& o : f.options) {
                w->addItem(QString::fromStdString(o));
                values.push_back(quoted(o));
            }
        } else if (f.type == "contour") {
            for (const auto& [name, c] : lmb::contourPresets()) {
                w->addItem(QString::fromStdString(name));
                values.push_back(Core::contourJson(c));
            }
        } else if (f.type == "gradient") {
            for (const auto& [name, g] : lmb::gradientPresets()) {
                w->addItem(QString::fromStdString(name));
                values.push_back(Core::gradientJson(g));
            }
        } else if (f.type == "pattern") { // the built-in patterns by name, with a tile as icon
            w->addItem(QStringLiteral("None"));
            values.emplace_back("null");
            for (const auto& [name, p] : lmb::patternPresets()) {
                const QImage tile(p->data(), p->width(), p->height(), p->stride(), QImage::Format_ARGB32_Premultiplied);
                QPixmap icon(24, 24);
                QPainter painter(&icon);
                painter.fillRect(icon.rect(), QBrush(tile.copy()));
                painter.end();
                w->addItem(QIcon(icon), QString::fromStdString(name));
                values.push_back(quoted(name));
            }
        }
        const int own = w->count(); // pattern fields: "Own image" (shown for a picture of the host) and "Load image..."
        if (f.type == "pattern") {
            w->addItem(QStringLiteral("Own image"));
            w->addItem(QStringLiteral("Load image..."));
        }
        connect(w, &QComboBox::currentIndexChanged, this, [this, path, values, own](int i) {
            if (i >= 0 && static_cast<std::size_t>(i) < values.size()) {
                set(path, values[static_cast<std::size_t>(i)]);
            } else if (i == own + 1 && !updating_) {
                const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Pattern"), {},
                                                                  QStringLiteral("Images (*.png *.jpg *.jpeg *.bmp *.gif *.webp *.tif *.tiff *.psd);;All files (*)"));
                if (!file.isEmpty())
                    core_.styleLoadPattern(path, file.toStdString());
                refresh();
            } else if (i == own && !updating_) {
                refresh();
            }
        });
        refreshers_.push_back([this, w, path, values, own, isPattern = f.type == "pattern"] {
            const std::string v = core_.styleValue(path);
            int found = -1;
            for (std::size_t i = 0; i < values.size(); ++i)
                if (values[i] == v)
                    found = static_cast<int>(i);
            if (found < 0 && isPattern && !v.empty() && v != "null")
                found = own; // a number: the host's own picture
            w->setCurrentIndex(found); // (-1: a value no preset has)
        });
        refreshers_.back()();
        return w;
    }

    void set(const std::string& path, const std::string& json) {
        if (updating_)
            return;
        core_.setStyleValue(path, json);
        refresh();
    }

    void refresh() {
        updating_ = true;
        for (auto& r : refreshers_)
            r();
        for (auto& [item, path] : items_)
            item->setCheckState(core_.styleValue(path) == "true" ? Qt::Checked : Qt::Unchecked);
        updating_ = false;
    }

    Core& core_;
    QListWidget* list_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    std::vector<std::function<void()>> refreshers_;
    std::vector<std::pair<QListWidgetItem*, std::string>> items_;
    bool updating_ = false;
};

// shows it for the current layer; true: the style was kept
template <typename Core>
bool editLayerStyle(Core& core, QWidget* parent) {
    if (!core.styleBegin())
        return false;
    StyleDialog<Core> dialog(core, parent);
    if (dialog.exec() == QDialog::Accepted) {
        core.styleCommit();
        return true;
    }
    core.styleCancel();
    return false;
}

} // namespace demo
