// LoupeMediaBox demo: an image editor like GIMP/Photoshop, in C++ with Qt6.
//
// Tools on the left and the layers panel on the right live in the box's dock areas
// (pinned; Tab hides both). Layers and groups (add, open, delete, reorder, into/out of a
// group, visibility), styles (opacity, blend mode, scope), pixel masks (add, paint,
// invert, disable), transforms (position, scale, angle, mirroring), effects per layer,
// the document (size, turn), .lmb open/save, export of the picture or one layer, and
// brush / eraser / mask painting with undo. The library ships no tools: they are built
// here on its editing hooks (onEditPress/Move/Release, lockPixels, the brush cursor).
//
//   lmb_demo_imageeditor_qt6 [images...]
//   lmb_demo_imageeditor_qt6 --selftest out-dir     (headless: QT_QPA_PLATFORM=offscreen)

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QStatusBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <memory>

#include "../editor_core.h"
#include "../../qt_actions.h"
#include "../../qt_style_dialog.h"
#include "lmb/lmb.h"
#include "lmb/qt/loupe_media_box_widget.h"

namespace {

using demo::Tool;

class Editor : public QMainWindow {
public:
    Editor() {
        setWindowTitle(QStringLiteral("LoupeMediaBox Image Editor"));
        view_ = new lmb::qt::LoupeMediaBoxWidget;
        setCentralWidget(view_);
        core_ = std::make_unique<demo::EditorCore>(view_->box(), [this] { scheduleRefresh(); },
                                                   [this](const std::string& m) { statusBar()->showMessage(QString::fromStdString(m), 8000); });
        box().zoom.fitOnLoad = true;
        buildTools();
        buildLayersPanel();
        buildMenus();
        box().onDocumentSizeChange.connect([this](lmb::Size s) { statusBar()->showMessage(QStringLiteral("Document %1 x %2").arg(s.width).arg(s.height)); });
        resize(1300, 820);
        refreshLayers();
    }

    demo::EditorCore& core() { return *core_; }
    lmb::LoupeMediaBox& box() { return view_->box(); }
    lmb::Layer* current() { return core_->current(); }

    void scheduleRefresh() {
        if (!refreshPending_) {
            refreshPending_ = true;
            QMetaObject::invokeMethod(this, [this] { refreshLayers(); }, Qt::QueuedConnection);
        }
    }

    void refreshLayers() {
        refreshPending_ = false;
        for (auto& [t, button] : toolButtons_)
            button->setChecked(t == core_->tool());
        const QSignalBlocker block(tree_);
        tree_->clear();
        std::function<void(lmb::Layers&, QTreeWidgetItem*)> add = [&](lmb::Layers& s, QTreeWidgetItem* parent) {
            for (std::size_t i = s.count(); i-- > 0;) { // top first
                lmb::Layer& l = s[i];
                auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree_);
                item->setText(0, QString::fromStdString(l.name.get().empty() ? std::string(l.isGroup() ? "(group)" : "(layer)") : l.name.get()));
                item->setText(1, QString::fromUtf8(lmb::blendModeName(l.blendMode)) + QStringLiteral(" %1 %").arg(std::lround(l.opacity * 100)));
                item->setCheckState(0, l.visible ? Qt::Checked : Qt::Unchecked);
                item->setData(0, Qt::UserRole, QVariant::fromValue(static_cast<void*>(&l)));
                if (l.hasMask())
                    item->setText(2, QStringLiteral("mask"));
                if (&l == core_->current())
                    tree_->setCurrentItem(item);
                if (l.isGroup()) {
                    add(l.children(), item);
                    item->setExpanded(true);
                }
            }
        };
        add(box().layers, nullptr);
        showLayerProperties();
    }

    void showLayerProperties() {
        lmb::Layer* l = core_->current();
        props_->setEnabled(l != nullptr);
        if (!l)
            return;
        updating_ = true;
        name_->setText(QString::fromStdString(l->name));
        opacity_->setValue(static_cast<int>(std::lround(l->opacity * 100)));
        blend_->setCurrentIndex(static_cast<int>(l->blendMode.get()));
        scope_->setCurrentIndex(static_cast<int>(l->blendScope.get()));
        maskOn_->setChecked(l->maskEnabled);
        maskInvert_->setChecked(l->maskInverted);
        const lmb::TransformSettings t = l->transform.settings();
        tx_->setValue(t.x);
        ty_->setValue(t.y);
        tscale_->setValue(t.scaleX * 100);
        tangle_->setValue(t.angle);
        flipH_->setChecked(t.flipHorizontal);
        flipV_->setChecked(t.flipVertical);
        updating_ = false;
    }

private:
    void buildTools() {
        auto* panel = new QWidget;
        panel->setAutoFillBackground(true);
        auto* v = new QVBoxLayout(panel);
        v->setContentsMargins(6, 6, 6, 6);
        for (const Tool tool : demo::kTools) {
            auto* b = new QToolButton;
            b->setText(QString::fromUtf8(demo::toolLabel(tool)));
            b->setCheckable(true);
            b->setToolButtonStyle(Qt::ToolButtonTextOnly);
            b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            connect(b, &QToolButton::clicked, this, [this, tool] { core_->setTool(tool); });
            toolButtons_.emplace_back(tool, b);
            v->addWidget(b);
        }
        colorButton_ = new QPushButton(QStringLiteral("Color"));
        connect(colorButton_, &QPushButton::clicked, this, [this] {
            const lmb::Color old = core_->color;
            const QColor c = QColorDialog::getColor(QColor(old.r, old.g, old.b, old.a), this, QStringLiteral("Brush color"),
                                                    QColorDialog::ShowAlphaChannel);
            if (c.isValid())
                setColor(lmb::Color::fromRgba(static_cast<std::uint8_t>(c.red()), static_cast<std::uint8_t>(c.green()),
                                              static_cast<std::uint8_t>(c.blue()), static_cast<std::uint8_t>(c.alpha())));
        });
        v->addWidget(colorButton_);
        setColor(core_->color);
        v->addWidget(new QLabel(QStringLiteral("Size")));
        auto* size = new QSlider(Qt::Horizontal);
        size->setRange(0, 200);
        size->setValue(8);
        connect(size, &QSlider::valueChanged, this, [this](int r) { box().editing.brushRadius = r; });
        v->addWidget(size);
        v->addWidget(new QLabel(QStringLiteral("Strength")));
        auto* strength = new QSlider(Qt::Horizontal);
        strength->setRange(1, 100);
        strength->setValue(100);
        connect(strength, &QSlider::valueChanged, this, [this](int value) { core_->strength = value / 100.0; });
        v->addWidget(strength);
        v->addStretch(1);
        panel->setMinimumWidth(130);
        view_->setDockWidget(lmb::DockSide::Left, panel);
        box().docks.left.mode = lmb::DockMode::Pinned;
        box().docks.left.size = 140;
    }

    void setColor(lmb::Color c) {
        core_->color = c;
        colorButton_->setStyleSheet(QStringLiteral("background: rgba(%1,%2,%3,%4)").arg(c.r).arg(c.g).arg(c.b).arg(c.a));
    }

    void buildLayersPanel() {
        auto* panel = new QWidget;
        panel->setAutoFillBackground(true);
        auto* v = new QVBoxLayout(panel);
        v->setContentsMargins(6, 6, 6, 6);
        tree_ = new QTreeWidget;
        tree_->setColumnCount(3);
        tree_->setHeaderLabels({QStringLiteral("Layer"), QStringLiteral("Style"), QString()});
        tree_->header()->setStretchLastSection(false);
        tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        connect(tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* it) {
            if (it)
                core_->select(static_cast<lmb::Layer*>(it->data(0, Qt::UserRole).value<void*>()));
        });
        connect(tree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* it, int col) {
            if (col != 0)
                return;
            if (auto* l = static_cast<lmb::Layer*>(it->data(0, Qt::UserRole).value<void*>()))
                l->visible = it->checkState(0) == Qt::Checked;
        });
        v->addWidget(tree_, 1);
        auto* row = new QHBoxLayout;
        auto button = [&](const QString& text, const QString& tip, std::function<void()> f) {
            auto* b = new QToolButton;
            b->setText(text);
            b->setToolTip(tip);
            connect(b, &QToolButton::clicked, this, f);
            row->addWidget(b);
        };
        button(QStringLiteral("+"), QStringLiteral("New layer"), [this] { core_->addEmptyLayer(); });
        button(QStringLiteral("G"), QStringLiteral("New group"), [this] { core_->addGroup(); });
        button(QStringLiteral("Open"), QStringLiteral("Open an image as a layer"), [this] {
            const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Open as layer"));
            if (!f.isEmpty())
                core_->importLayer(f.toStdString(), QFileInfo(f).completeBaseName().toStdString());
        });
        button(QStringLiteral("↑"), QStringLiteral("Up"), [this] { core_->moveCurrent(+1); });
        button(QStringLiteral("↓"), QStringLiteral("Down"), [this] { core_->moveCurrent(-1); });
        button(QStringLiteral("→G"), QStringLiteral("Into the group below"), [this] { core_->intoGroupBelow(); });
        button(QStringLiteral("G←"), QStringLiteral("Out of the group"), [this] { core_->outOfGroup(); });
        button(QStringLiteral("✕"), QStringLiteral("Delete"), [this] { core_->removeCurrent(); });
        v->addLayout(row);

        props_ = new QGroupBox(QStringLiteral("Layer"));
        auto* form = new QFormLayout(props_);
        name_ = new QLineEdit;
        connect(name_, &QLineEdit::editingFinished, this, [this] {
            if (current() && !updating_) {
                current()->name = name_->text().toStdString();
                refreshLayers();
            }
        });
        form->addRow(QStringLiteral("Name"), name_);
        opacity_ = new QSlider(Qt::Horizontal);
        opacity_->setRange(0, 100);
        connect(opacity_, &QSlider::valueChanged, this, [this](int value) {
            if (current() && !updating_)
                current()->opacity = value / 100.0;
        });
        form->addRow(QStringLiteral("Opacity"), opacity_);
        blend_ = new QComboBox;
        for (int i = 0; i < lmb::kBlendModeCount; ++i)
            blend_->addItem(QString::fromUtf8(lmb::blendModeName(static_cast<lmb::BlendMode>(i))));
        connect(blend_, &QComboBox::currentIndexChanged, this, [this](int i) {
            if (current() && !updating_)
                current()->blendMode = static_cast<lmb::BlendMode>(i);
        });
        form->addRow(QStringLiteral("Blend"), blend_);
        scope_ = new QComboBox;
        scope_->addItems({QStringLiteral("Global"), QStringLiteral("Within group"), QStringLiteral("Layer below only")});
        connect(scope_, &QComboBox::currentIndexChanged, this, [this](int i) {
            if (current() && !updating_)
                current()->blendScope = static_cast<lmb::BlendScope>(i);
        });
        form->addRow(QStringLiteral("Scope"), scope_);
        auto* maskRow = new QHBoxLayout;
        auto* addMaskButton = new QPushButton(QStringLiteral("Add mask"));
        connect(addMaskButton, &QPushButton::clicked, this, [this] { core_->addMask(current()); });
        maskRow->addWidget(addMaskButton);
        auto* clearMask = new QPushButton(QStringLiteral("Remove"));
        connect(clearMask, &QPushButton::clicked, this, [this] {
            if (current())
                current()->clearMask();
        });
        maskRow->addWidget(clearMask);
        maskOn_ = new QCheckBox(QStringLiteral("on"));
        connect(maskOn_, &QCheckBox::toggled, this, [this](bool on) {
            if (current() && !updating_)
                current()->maskEnabled = on;
        });
        maskRow->addWidget(maskOn_);
        maskInvert_ = new QCheckBox(QStringLiteral("inverted"));
        connect(maskInvert_, &QCheckBox::toggled, this, [this](bool on) {
            if (current() && !updating_)
                current()->maskInverted = on;
        });
        maskRow->addWidget(maskInvert_);
        form->addRow(QStringLiteral("Mask"), maskRow);
        auto spin = [&](double lo, double hi, double step) {
            auto* s = new QDoubleSpinBox;
            s->setRange(lo, hi);
            s->setSingleStep(step);
            s->setDecimals(1);
            connect(s, &QDoubleSpinBox::valueChanged, this, [this] { applyTransform(); });
            return s;
        };
        tx_ = spin(-100000, 100000, 1);
        ty_ = spin(-100000, 100000, 1);
        tscale_ = spin(1, 10000, 5);
        tangle_ = spin(-180, 180, 5);
        auto* pos = new QHBoxLayout;
        pos->addWidget(tx_);
        pos->addWidget(ty_);
        form->addRow(QStringLiteral("Position"), pos);
        form->addRow(QStringLiteral("Scale %"), tscale_);
        form->addRow(QStringLiteral("Angle °"), tangle_);
        auto* flips = new QHBoxLayout;
        flipH_ = new QCheckBox(QStringLiteral("mirror ↔"));
        flipV_ = new QCheckBox(QStringLiteral("mirror ↕"));
        for (QCheckBox* c : {flipH_, flipV_}) {
            connect(c, &QCheckBox::toggled, this, [this] { applyTransform(); });
            flips->addWidget(c);
        }
        form->addRow(QString(), flips);
        auto* extra = new QHBoxLayout;
        auto* reset = new QPushButton(QStringLiteral("Reset transform"));
        connect(reset, &QPushButton::clicked, this, [this] {
            if (current())
                current()->transform.reset();
            showLayerProperties();
        });
        extra->addWidget(reset);
        auto* effects = new QPushButton(QStringLiteral("Effects…"));
        connect(effects, &QPushButton::clicked, this, [this] { showEffects(); });
        extra->addWidget(effects);
        auto* layerStyle = new QPushButton(QStringLiteral("Layer Style…"));
        layerStyle->setToolTip(QStringLiteral("Drop shadow, glows, bevel & emboss, stroke, overlays (drawn by the library)"));
        connect(layerStyle, &QPushButton::clicked, this, [this] { demo::editLayerStyle(*core_, this); });
        extra->addWidget(layerStyle);
        form->addRow(extra);
        v->addWidget(props_);
        panel->setMinimumWidth(330);
        view_->setDockWidget(lmb::DockSide::Right, panel);
        box().docks.right.mode = lmb::DockMode::Pinned;
        box().docks.right.size = 340;
    }

    void applyTransform() {
        if (!current() || updating_ || current()->isGroup())
            return;
        lmb::TransformSettings t;
        t.x = tx_->value();
        t.y = ty_->value();
        t.scaleX = t.scaleY = tscale_->value() / 100.0;
        t.angle = tangle_->value();
        t.flipHorizontal = flipH_->isChecked();
        t.flipVertical = flipV_->isChecked();
        current()->transform.setSettings(t);
    }

    void showEffects() {
        lmb::Layer* l = current();
        if (!l)
            return;
        auto* dlg = new QDialog(this);
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        dlg->setWindowTitle(QStringLiteral("Effects: ") + QString::fromStdString(l->name));
        auto* form = new QFormLayout(dlg);
        auto slider = [&](const QString& name, int lo, int hi, double scale, Property<double>& prop) {
            auto* s = new QSlider(Qt::Horizontal);
            s->setRange(lo, hi);
            s->setValue(static_cast<int>(std::lround(prop.get() / scale)));
            connect(s, &QSlider::valueChanged, dlg, [&prop, scale](int value) { prop = value * scale; });
            form->addRow(name, s);
        };
        auto& a = l->adjustments;
        slider(QStringLiteral("Brightness"), -100, 100, 0.01, a.brightness);
        slider(QStringLiteral("Contrast"), 0, 300, 0.01, a.contrast);
        slider(QStringLiteral("Gamma"), 20, 300, 0.01, a.gamma);
        slider(QStringLiteral("Saturation"), 0, 300, 0.01, a.saturation);
        slider(QStringLiteral("Hue"), -180, 180, 1.0, a.hue);
        slider(QStringLiteral("Shadows"), 0, 100, 0.01, a.shadows);
        slider(QStringLiteral("Highlights"), 0, 100, 0.01, a.highlights);
        slider(QStringLiteral("Sharpen"), 0, 300, 0.01, a.sharpen);
        slider(QStringLiteral("Denoise"), 0, 100, 0.1, a.denoiseLumaSpatial);
        auto* reset = new QPushButton(QStringLiteral("Reset"));
        connect(reset, &QPushButton::clicked, dlg, [l, dlg] {
            l->adjustments.reset();
            dlg->close();
        });
        form->addRow(reset);
        dlg->show();
    }

    template <typename T>
    using Property = lmb::Property<T>;

    QAction* action(QMenu* m, const QString& text, const QKeySequence& key, std::function<void()> f) {
        auto* a = m->addAction(text);
        if (!key.isEmpty())
            a->setShortcut(key);
        connect(a, &QAction::triggered, this, f);
        return a;
    }

    void buildMenus() {
        auto& b = box();
        QMenu* file = menuBar()->addMenu(QStringLiteral("&File"));
        action(file, QStringLiteral("&New…"), QKeySequence::New, [this] {
            bool ok = false;
            const QString s = QInputDialog::getText(this, QStringLiteral("New document"), QStringLiteral("Width x height"), QLineEdit::Normal,
                                                    QStringLiteral("1920x1080"), &ok);
            const QStringList wh = s.split(QLatin1Char('x'));
            if (ok && wh.size() == 2)
                core_->newDocument(std::clamp(wh[0].toInt(), 1, 30000), std::clamp(wh[1].toInt(), 1, 30000));
        });
        action(file, QStringLiteral("&Open image…"), QKeySequence::Open, [this] {
            const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Open image (PSD/TIFF with layers)"));
            if (!f.isEmpty() && core_->openImage(f.toStdString()))
                setWindowTitle(QFileInfo(f).fileName() + QStringLiteral(" - LoupeMediaBox Image Editor"));
        });
        action(file, QStringLiteral("Open .&lmb…"), QKeySequence(QStringLiteral("Ctrl+Shift+O")), [this] {
            const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Open document"), {}, QStringLiteral("LoupeMediaBox (*.lmb)"));
            if (!f.isEmpty())
                core_->openLmb(f.toStdString());
        });
        action(file, QStringLiteral("&Save .lmb…"), QKeySequence::Save, [this] {
            const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Save document"), QStringLiteral("picture.lmb"),
                                                           QStringLiteral("LoupeMediaBox (*.lmb)"));
            if (!f.isEmpty())
                core_->saveLmb(f.toStdString());
        });
        file->addSeparator();
        action(file, QStringLiteral("Import as layer…"), QKeySequence(QStringLiteral("Ctrl+I")), [this] {
            const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Import as layer"));
            if (!f.isEmpty())
                core_->importLayer(f.toStdString(), QFileInfo(f).completeBaseName().toStdString());
        });
        action(file, QStringLiteral("&Export picture…"), QKeySequence(QStringLiteral("Ctrl+E")), [this] {
            const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Export"), QStringLiteral("picture.png"),
                                                           QStringLiteral("Images (*.png *.jpg *.webp *.tif *.bmp *.gif *.qoi *.tga)"));
            std::string error;
            if (!f.isEmpty() && !box().save(f.toStdString(), &error))
                statusBar()->showMessage(QString::fromStdString(error), 8000);
        });
        action(file, QStringLiteral("Export &layer…"), {}, [this] {
            if (!current())
                return;
            const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Export layer"), QString::fromStdString(current()->name) + ".png");
            std::string error;
            if (!f.isEmpty() && !current()->save(f.toStdString(), &error))
                statusBar()->showMessage(QString::fromStdString(error), 8000);
        });
        file->addSeparator();
        action(file, QStringLiteral("&Quit"), QKeySequence::Quit, [this] { close(); });

        QMenu* edit = menuBar()->addMenu(QStringLiteral("&Edit"));
        action(edit, QStringLiteral("&Undo"), QKeySequence::Undo, [this] { core_->undo(); });
        QMenu* selectMenu = menuBar()->addMenu(QStringLiteral("&Select"));
        demo::addActionsToMenus(core_->actions(), {{"Edit", edit}, {"Select", selectMenu}, {"Text", menuBar()->addMenu(QStringLiteral("&Text"))}}); // (copy, paste, the selection, ...)

        QMenu* doc = menuBar()->addMenu(QStringLiteral("&Document"));
        action(doc, QStringLiteral("Size…"), {}, [this] {
            const lmb::Size s = box().document.size();
            bool ok = false;
            const QString t = QInputDialog::getText(this, QStringLiteral("Document size"), QStringLiteral("Width x height"), QLineEdit::Normal,
                                                    QStringLiteral("%1x%2").arg(s.width).arg(s.height), &ok);
            const QStringList wh = t.split(QLatin1Char('x'));
            if (ok && wh.size() == 2)
                box().document.setSize({std::clamp(wh[0].toInt(), 1, 30000), std::clamp(wh[1].toInt(), 1, 30000)});
        });
        action(doc, QStringLiteral("Turn 90° clockwise"), {}, [this] { box().document.turn(1); });
        action(doc, QStringLiteral("Turn 90° counter-clockwise"), {}, [this] { box().document.turn(-1); });
        action(doc, QStringLiteral("Automatic size"), {}, [this] { box().document.reset(); });

        QMenu* view = menuBar()->addMenu(QStringLiteral("&View"));
        demo::addActionsToMenus(core_->actions(), {{"View", view}}); // (fullscreen with the panels at the edges)
        action(view, QStringLiteral("Fit"), QKeySequence(QStringLiteral("Ctrl+0")), [&b] { b.zoom.zoomFit(); });
        action(view, QStringLiteral("100 %"), QKeySequence(QStringLiteral("Ctrl+1")), [&b] { b.zoom.zoomOriginal(); });
        auto* grid = view->addAction(QStringLiteral("Pixel grid (from 800 %)"));
        grid->setCheckable(true);
        grid->setChecked(true);
        connect(grid, &QAction::toggled, this, [&b](bool on) { b.editing.pixelGrid = on; });
        auto* minimap = view->addAction(QStringLiteral("Minimap"));
        minimap->setCheckable(true);
        connect(minimap, &QAction::toggled, this, [&b](bool on) { b.minimap.visible = on; });
        auto* pixel = view->addAction(QStringLiteral("Pixel-exact zoom (nearest)"));
        pixel->setCheckable(true);
        connect(pixel, &QAction::toggled, this, [&b](bool on) { b.zoom.interpolation = on ? lmb::Interpolation::Nearest : lmb::Interpolation::Auto; });
        action(view, QStringLiteral("Hide / show the panels (Tab)"), {}, [&b] { b.docks.toggleAll(); });
    }

    lmb::qt::LoupeMediaBoxWidget* view_;
    QTreeWidget* tree_ = nullptr;
    QGroupBox* props_ = nullptr;
    QLineEdit* name_ = nullptr;
    QSlider* opacity_ = nullptr;
    QComboBox *blend_ = nullptr, *scope_ = nullptr;
    QCheckBox *maskOn_ = nullptr, *maskInvert_ = nullptr, *flipH_ = nullptr, *flipV_ = nullptr;
    QDoubleSpinBox *tx_ = nullptr, *ty_ = nullptr, *tscale_ = nullptr, *tangle_ = nullptr;
    QPushButton* colorButton_ = nullptr;
    std::vector<std::pair<Tool, QToolButton*>> toolButtons_;
    std::unique_ptr<demo::EditorCore> core_;
    bool updating_ = false, refreshPending_ = false;
};

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("LoupeMediaBox Image Editor"));
    Editor editor;
    const QStringList args = QApplication::arguments().mid(1);
    editor.show();
    if (args.size() == 2 && args[0] == QStringLiteral("--selftest")) {
        QDir().mkpath(args[1]);
        int result = editor.core().selfTest(args[1].toStdString(), [] { QApplication::processEvents(); });
        // the Layer Style dialog (not shown): its list's checkbox switches an effect live, Cancel undoes it
        demo::EditorCore& core = editor.core();
        core.addEmptyLayer();
        if (core.styleBegin()) {
            demo::StyleDialog<demo::EditorCore> dialog(core, &editor);
            auto* list = dialog.findChild<QListWidget*>();
            QListWidgetItem* stroke = nullptr;
            for (int i = 0; list && i < list->count(); ++i)
                if (list->item(i)->text() == QStringLiteral("Stroke"))
                    stroke = list->item(i);
            if (stroke)
                stroke->setCheckState(Qt::Checked);
            const bool live = core.current() && core.current()->style().stroke.enabled;
            // "Add another" on the stroke's page: a second stroke and its own entry
            QPushButton* add = nullptr;
            for (QPushButton* b : dialog.findChildren<QPushButton*>())
                if (b->text() == QStringLiteral("Add another") && !add)
                    add = b;
            const int rows = list ? list->count() : 0;
            if (add)
                add->click();
            QApplication::processEvents();
            const bool added = list && list->count() == rows + 1 && core.styleEntries().size() == lmb::layerStyleSchema().size() + 1;
            if (!added) {
                std::printf("FAILED: Add another in the Layer Style dialog\n");
                result = 1;
            }
            core.styleCancel();
            const bool restored = core.current() && !core.current()->style().stroke.enabled;
            if (!stroke || !live || !restored) {
                std::printf("FAILED: the Layer Style dialog (%d %d %d)\n", stroke != nullptr, live, restored);
                result = 1;
            }
        }
        return result;
    }
    auto& core = editor.core();
    if (args.isEmpty())
        core.newDocument(1600, 1000);
    else if (core.openImage(args[0].toStdString()))
        for (int i = 1; i < args.size(); ++i)
            core.importLayer(args[i].toStdString(), QFileInfo(args[i]).completeBaseName().toStdString());
    return QApplication::exec();
}
