// LoupeMediaBox demo: "Mask Paint", pixel-exact painting of label masks, in C++ with Qt6.
//
// A label map over the image (class colors with an opacity), a pixel-exact brush with the
// library's brush cursor (snapped to the pixel grid when zoomed in), an eraser, a fill by
// color with a tolerance, undo/redo, the mask saved as a gray PNG (value = class index).
// The logic is in ../mask_core.h (shared with the Win32 version).
//
//   lmb_demo_maskpaint_qt6 [image [mask.png]]
//   lmb_demo_maskpaint_qt6 --selftest out-dir     (headless: QT_QPA_PLATFORM=offscreen)

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QFileDialog>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QMenuBar>
#include <QPixmap>
#include <QRadioButton>
#include <QSlider>
#include <QStatusBar>
#include <QVBoxLayout>

#include <memory>

#include "../mask_core.h"
#include "../../qt_actions.h"
#include "lmb/qt/loupe_media_box_widget.h"

namespace {

using demo::MaskTool;

class MaskPaint : public QMainWindow {
public:
    MaskPaint() {
        setWindowTitle(QStringLiteral("LoupeMediaBox Mask Paint"));
        view_ = new lmb::qt::LoupeMediaBoxWidget;
        setCentralWidget(view_);
        core_ = std::make_unique<demo::MaskCore>(view_->box(), [this] { refresh(); },
                                                 [this](const std::string& m) { statusBar()->showMessage(QString::fromStdString(m), 6000); });
        buildPanel();
        buildMenus();
        // the pixel and its class under the cursor
        view_->box().onEditHover.connect([this](const lmb::EditEvent& e) { showPixel(e.x, e.y); });
        view_->box().onEditMove.connect([this](const lmb::EditEvent& e) { showPixel(e.x, e.y); });
        resize(1200, 800);
        refresh();
    }

    demo::MaskCore& core() { return *core_; }

private:
    void buildPanel() {
        auto* panel = new QWidget;
        panel->setAutoFillBackground(true);
        auto* v = new QVBoxLayout(panel);
        v->setContentsMargins(6, 6, 6, 6);
        for (MaskTool t : demo::kMaskTools) {
            auto* r = new QRadioButton(QString::fromUtf8(demo::maskToolLabel(t)));
            connect(r, &QRadioButton::toggled, this, [this, t](bool on) {
                if (on && !updating_)
                    core_->setTool(t);
            });
            tools_.emplace_back(t, r);
            v->addWidget(r);
        }
        v->addWidget(new QLabel(QStringLiteral("Classes")));
        classes_ = new QListWidget;
        const auto& cls = demo::maskClasses();
        for (std::size_t i = 0; i < cls.size(); ++i) {
            QPixmap swatch(14, 14);
            swatch.fill(QColor(cls[i].color.r, cls[i].color.g, cls[i].color.b, cls[i].color.a ? 255 : 0));
            classes_->addItem(new QListWidgetItem(QIcon(swatch), QStringLiteral("%1  %2").arg(i).arg(QString::fromUtf8(cls[i].name))));
        }
        connect(classes_, &QListWidget::currentRowChanged, this, [this](int r) {
            if (r >= 0)
                core_->activeClass = r;
        });
        v->addWidget(classes_, 1);
        auto slider = [&](const QString& name, int lo, int hi, int value, auto apply) {
            auto* label = new QLabel(name + QStringLiteral(": %1").arg(value));
            auto* s = new QSlider(Qt::Horizontal);
            s->setRange(lo, hi);
            s->setValue(value);
            connect(s, &QSlider::valueChanged, this, [label, name, apply](int x) {
                label->setText(name + QStringLiteral(": %1").arg(x));
                apply(x);
            });
            v->addWidget(label);
            v->addWidget(s);
            return s;
        };
        size_ = slider(QStringLiteral("Brush radius (px)"), 0, 100, core_->radius(), [this](int x) { core_->setRadius(x); });
        slider(QStringLiteral("Fill tolerance"), 0, 255, core_->tolerance, [this](int x) { core_->tolerance = x; });
        slider(QStringLiteral("Mask opacity %"), 0, 100, 60, [this](int x) { core_->setOverlayOpacity(x / 100.0); });
        auto* show = new QCheckBox(QStringLiteral("Show the mask"));
        show->setChecked(true);
        connect(show, &QCheckBox::toggled, this, [this](bool on) { core_->setOverlayVisible(on); });
        v->addWidget(show);
        view_->setDockWidget(lmb::DockSide::Right, panel);
        view_->box().docks.right.mode = lmb::DockMode::Pinned;
        view_->box().docks.right.size = 220;
    }

    QAction* action(QMenu* m, const QString& text, const QKeySequence& key, std::function<void()> f) {
        auto* a = m->addAction(text);
        if (!key.isEmpty())
            a->setShortcut(key);
        connect(a, &QAction::triggered, this, f);
        return a;
    }

    void buildMenus() {
        auto& b = view_->box();
        QMenu* file = menuBar()->addMenu(QStringLiteral("&File"));
        action(file, QStringLiteral("&Open image…"), QKeySequence::Open, [this] {
            const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Open image"));
            if (!f.isEmpty() && core_->openImage(f.toStdString()))
                setWindowTitle(QFileInfo(f).fileName() + QStringLiteral(" - LoupeMediaBox Mask Paint"));
        });
        action(file, QStringLiteral("&Load mask…"), QKeySequence(QStringLiteral("Ctrl+L")), [this] {
            const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Load mask"), {}, QStringLiteral("Mask (*.png)"));
            if (!f.isEmpty())
                core_->loadMask(f.toStdString());
        });
        action(file, QStringLiteral("&Save mask…"), QKeySequence::Save, [this] {
            const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Save mask"), QStringLiteral("mask.png"), QStringLiteral("Mask (*.png)"));
            if (!f.isEmpty())
                core_->saveMask(f.toStdString());
        });
        action(file, QStringLiteral("Save the colored &overlay…"), {}, [this] {
            const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Save overlay"), QStringLiteral("overlay.png"), QStringLiteral("PNG (*.png)"));
            if (!f.isEmpty())
                core_->saveOverlay(f.toStdString());
        });
        file->addSeparator();
        action(file, QStringLiteral("&Quit"), QKeySequence::Quit, [this] { close(); });
        QMenu* edit = menuBar()->addMenu(QStringLiteral("&Edit"));
        action(edit, QStringLiteral("&Undo"), QKeySequence::Undo, [this] { core_->undo(); });
        action(edit, QStringLiteral("&Redo"), QKeySequence::Redo, [this] { core_->redo(); });
        action(edit, QStringLiteral("Smaller brush"), QKeySequence(Qt::Key_BracketLeft), [this] { size_->setValue(size_->value() - 1); });
        action(edit, QStringLiteral("Larger brush"), QKeySequence(Qt::Key_BracketRight), [this] { size_->setValue(size_->value() + 1); });
        QMenu* selectMenu = menuBar()->addMenu(QStringLiteral("&Select"));
        demo::addActionsToMenus(core_->actions(), {{"Edit", edit}, {"Select", selectMenu}}); // (copy, paste, the selection, ...)
        QMenu* view = menuBar()->addMenu(QStringLiteral("&View"));
        action(view, QStringLiteral("Fit"), QKeySequence(QStringLiteral("Ctrl+0")), [&b] { b.zoom.zoomFit(); });
        action(view, QStringLiteral("100 %"), QKeySequence(QStringLiteral("Ctrl+1")), [&b] { b.zoom.zoomOriginal(); });
        auto* grid = view->addAction(QStringLiteral("Pixel grid"));
        grid->setCheckable(true);
        grid->setChecked(true);
        connect(grid, &QAction::toggled, this, [&b](bool on) { b.editing.pixelGrid = on; });
    }

    void showPixel(int x, int y) {
        const int c = core_->labelAt(x, y);
        if (c >= 0)
            statusBar()->showMessage(QStringLiteral("x %1  y %2   class %3 (%4)").arg(x).arg(y).arg(c).arg(QString::fromUtf8(demo::maskClasses()[static_cast<std::size_t>(c)].name)));
    }

    void refresh() {
        updating_ = true;
        for (auto& [t, r] : tools_)
            r->setChecked(t == core_->tool());
        if (classes_ && classes_->currentRow() != core_->activeClass)
            classes_->setCurrentRow(core_->activeClass);
        updating_ = false;
    }

    lmb::qt::LoupeMediaBoxWidget* view_;
    std::unique_ptr<demo::MaskCore> core_;
    std::vector<std::pair<MaskTool, QRadioButton*>> tools_;
    QListWidget* classes_ = nullptr;
    QSlider* size_ = nullptr;
    bool updating_ = false;
};

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("LoupeMediaBox Mask Paint"));
    MaskPaint w;
    w.show();
    const QStringList args = QApplication::arguments().mid(1);
    if (args.size() == 2 && args[0] == QStringLiteral("--selftest")) {
        QDir().mkpath(args[1]);
        return w.core().selfTest(args[1].toStdString(), [] { QApplication::processEvents(); });
    }
    if (!args.isEmpty() && w.core().openImage(args[0].toStdString()) && args.size() > 1)
        w.core().loadMask(args[1].toStdString());
    return QApplication::exec();
}
