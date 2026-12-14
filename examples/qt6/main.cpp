// lmb_qt_example: Qt6 example of the LoupeMediaBox widget.
// Open images (stacked as layers), zoom with the wheel, pan by dragging,
// and try the zoom/pan settings, layer list and event log.

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDateTime>
#include <QDockWidget>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSlider>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>

#include "lmb/qt/loupe_media_box_widget.h"

using lmb::qt::LoupeMediaBoxWidget;

namespace {

struct ModifierChoice {
    const char* label;
    lmb::Modifiers value;
};
const ModifierChoice kModifierChoices[] = {
    {"none", lmb::Modifiers::None},
    {"Ctrl", lmb::Modifiers::Ctrl},
    {"Shift", lmb::Modifiers::Shift},
    {"Alt", lmb::Modifiers::Alt},
    {"AltGr", lmb::Modifiers::AltGr},
    {"Ctrl+Alt", lmb::Modifiers::Ctrl | lmb::Modifiers::Alt},
    {"Shift+Alt", lmb::Modifiers::Shift | lmb::Modifiers::Alt},
};

QComboBox* modifierCombo() {
    auto* c = new QComboBox;
    for (const auto& m : kModifierChoices)
        c->addItem(m.label, static_cast<int>(m.value));
    return c;
}

class MainWindow : public QMainWindow {
public:
    MainWindow() {
        setWindowTitle(QStringLiteral("LoupeMediaBox – Qt6 example (core %1)").arg(LMB_VERSION_STRING));
        box_ = new LoupeMediaBoxWidget;
        setCentralWidget(box_);
        createToolBar();
        createSettingsDock();
        createLayerDock();
        createEventDock();
        createStatusBar();
        connectEvents();
        resize(1280, 800);
    }

    void openFiles(const QStringList& files) {
        for (const QString& f : files)
            box_->addLayerFromFile(f);
    }

private:
    void createToolBar() {
        QToolBar* tb = addToolBar(QStringLiteral("Main"));
        tb->setMovable(false);
        auto add = [&](const QString& text, QKeySequence key, auto fn) {
            QAction* a = tb->addAction(text);
            a->setShortcut(key);
            connect(a, &QAction::triggered, this, fn);
            return a;
        };
        add(QStringLiteral("Open…"), QKeySequence::Open, [this] {
            openFiles(QFileDialog::getOpenFileNames(this, QStringLiteral("Open images"), QString(),
                                                    QStringLiteral("Images (*.png *.bmp);;All files (*)")));
        });
        add(QStringLiteral("Save composite…"), QKeySequence::Save, [this] {
            const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Save composite"), QStringLiteral("composite.png"),
                                                              QStringLiteral("PNG (*.png)"));
            std::string error;
            if (!path.isEmpty() && !box_->box().save(path.toUtf8().toStdString(), lmb::PngSaveOptions(), &error))
                QMessageBox::warning(this, QStringLiteral("Save"), QString::fromStdString(error));
        });
        tb->addSeparator();
        add(QStringLiteral("Fit"), QKeySequence(Qt::Key_F), [this] { box_->zoom.zoomFit(); });
        add(QStringLiteral("Fill"), QKeySequence(Qt::Key_G), [this] { box_->zoom.zoomFill(); });
        add(QStringLiteral("100 %"), QKeySequence(Qt::Key_1), [this] { box_->zoom.zoomOriginal(); });
        add(QStringLiteral("Zoom in"), QKeySequence(Qt::Key_Plus), [this] { box_->zoom.zoomIn(); });
        add(QStringLiteral("Zoom out"), QKeySequence(Qt::Key_Minus), [this] { box_->zoom.zoomOut(); });
        tb->addSeparator();
        QAction* panMode = add(QStringLiteral("Pan mode"), QKeySequence(Qt::Key_P), [this](bool on) {
            on ? box_->zoom.enterPanMode() : box_->zoom.exitPanMode();
        });
        panMode->setCheckable(true);
        QAction* zoomMode = add(QStringLiteral("Zoom mode"), QKeySequence(Qt::Key_Z), [this](bool on) {
            on ? box_->zoom.enterZoomMode() : box_->zoom.exitZoomMode();
        });
        zoomMode->setCheckable(true);
    }

    void createSettingsDock() {
        auto* w = new QWidget;
        auto* form = new QFormLayout(w);

        auto* wheelMods = modifierCombo();
        connect(wheelMods, &QComboBox::currentIndexChanged, this, [this, wheelMods] {
            box_->zoom.wheelModifiers = static_cast<lmb::Modifiers>(wheelMods->currentData().toInt());
        });
        form->addRow(QStringLiteral("Wheel zoom keys"), wheelMods);

        auto* panMods = modifierCombo();
        connect(panMods, &QComboBox::currentIndexChanged, this, [this, panMods] {
            box_->zoom.panModifiers = static_cast<lmb::Modifiers>(panMods->currentData().toInt());
        });
        form->addRow(QStringLiteral("Pan keys"), panMods);

        auto* panButton = new QComboBox;
        panButton->addItem(QStringLiteral("Left"), static_cast<int>(lmb::MouseButton::Left));
        panButton->addItem(QStringLiteral("Middle"), static_cast<int>(lmb::MouseButton::Middle));
        panButton->addItem(QStringLiteral("Right"), static_cast<int>(lmb::MouseButton::Right));
        connect(panButton, &QComboBox::currentIndexChanged, this, [this, panButton] {
            box_->zoom.panButton = static_cast<lmb::MouseButton>(panButton->currentData().toInt());
        });
        form->addRow(QStringLiteral("Pan button"), panButton);

        auto* axis = new QComboBox;
        axis->addItems({QStringLiteral("Both"), QStringLiteral("Horizontal only"), QStringLiteral("Vertical only")});
        connect(axis, &QComboBox::currentIndexChanged, this,
                [this](int i) { box_->zoom.panAxis = static_cast<lmb::PanAxis>(i); });
        form->addRow(QStringLiteral("Pan axis"), axis);

        auto* zoomLocked = new QCheckBox(QStringLiteral("Lock zoom"));
        connect(zoomLocked, &QCheckBox::toggled, this, [this](bool on) { box_->zoom.zoomLocked = on; });
        auto* panLocked = new QCheckBox(QStringLiteral("Lock pan"));
        connect(panLocked, &QCheckBox::toggled, this, [this](bool on) { box_->zoom.panLocked = on; });
        form->addRow(zoomLocked);
        form->addRow(panLocked);

        auto* interp = new QComboBox;
        interp->addItems({QStringLiteral("Auto"), QStringLiteral("Nearest"), QStringLiteral("Bilinear")});
        connect(interp, &QComboBox::currentIndexChanged, this,
                [this](int i) { box_->zoom.interpolation = static_cast<lmb::Interpolation>(i); });
        form->addRow(QStringLiteral("Interpolation"), interp);

        auto* transparency = new QComboBox;
        transparency->addItems({QStringLiteral("Checkerboard"), QStringLiteral("Solid color")});
        connect(transparency, &QComboBox::currentIndexChanged, this,
                [this](int i) { box_->transparencyBackground = static_cast<lmb::TransparencyBackground>(i); });
        form->addRow(QStringLiteral("Transparency"), transparency);

        auto* bg = new QPushButton(QStringLiteral("Background color…"));
        connect(bg, &QPushButton::clicked, this, [this] {
            const lmb::Color c = box_->backgroundColor;
            const QColor picked = QColorDialog::getColor(QColor(c.r, c.g, c.b), this);
            if (picked.isValid())
                box_->backgroundColor = lmb::Color::fromRgb(static_cast<std::uint8_t>(picked.red()),
                                                            static_cast<std::uint8_t>(picked.green()),
                                                            static_cast<std::uint8_t>(picked.blue()));
        });
        form->addRow(bg);

        auto* dock = new QDockWidget(QStringLiteral("View settings"));
        dock->setWidget(w);
        addDockWidget(Qt::RightDockWidgetArea, dock);
    }

    void createLayerDock() {
        auto* w = new QWidget;
        auto* v = new QVBoxLayout(w);
        layerList_ = new QListWidget;
        layerList_->setMinimumHeight(140);
        v->addWidget(layerList_);

        auto* opacityRow = new QHBoxLayout;
        opacityRow->addWidget(new QLabel(QStringLiteral("Opacity")));
        opacity_ = new QSlider(Qt::Horizontal);
        opacity_->setRange(0, 100);
        opacityRow->addWidget(opacity_);
        v->addLayout(opacityRow);

        auto* buttons = new QHBoxLayout;
        auto* up = new QPushButton(QStringLiteral("Up"));
        auto* down = new QPushButton(QStringLiteral("Down"));
        auto* remove = new QPushButton(QStringLiteral("Remove"));
        buttons->addWidget(up);
        buttons->addWidget(down);
        buttons->addWidget(remove);
        v->addLayout(buttons);

        // The list shows the top layer first; the core has index 0 at the bottom.
        connect(layerList_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
            const int idx = item->data(Qt::UserRole).toInt();
            if (idx >= 0 && idx < static_cast<int>(box_->layers.count()))
                box_->layers[static_cast<std::size_t>(idx)].visible = item->checkState() == Qt::Checked;
        });
        connect(layerList_, &QListWidget::currentRowChanged, this, [this] {
            const int idx = selectedLayer();
            opacity_->setEnabled(idx >= 0);
            if (idx >= 0) {
                const QSignalBlocker block(opacity_);
                opacity_->setValue(static_cast<int>(box_->layers[static_cast<std::size_t>(idx)].opacity.get() * 100.0 + 0.5));
            }
        });
        connect(opacity_, &QSlider::valueChanged, this, [this](int value) {
            const int idx = selectedLayer();
            if (idx >= 0)
                box_->layers[static_cast<std::size_t>(idx)].opacity = value / 100.0;
        });
        connect(up, &QPushButton::clicked, this, [this] { moveSelected(+1); });
        connect(down, &QPushButton::clicked, this, [this] { moveSelected(-1); });
        connect(remove, &QPushButton::clicked, this, [this] {
            const int idx = selectedLayer();
            if (idx >= 0)
                box_->layers.remove(static_cast<std::size_t>(idx));
        });

        auto* dock = new QDockWidget(QStringLiteral("Layers"));
        dock->setWidget(w);
        addDockWidget(Qt::RightDockWidgetArea, dock);
    }

    void createEventDock() {
        log_ = new QPlainTextEdit;
        log_->setReadOnly(true);
        log_->setMaximumBlockCount(500);
        auto* dock = new QDockWidget(QStringLiteral("Events"));
        dock->setWidget(log_);
        addDockWidget(Qt::BottomDockWidgetArea, dock);
    }

    void createStatusBar() {
        zoomLabel_ = new QLabel(QStringLiteral("100 %"));
        posLabel_ = new QLabel;
        statusBar()->addPermanentWidget(posLabel_);
        statusBar()->addPermanentWidget(zoomLabel_);
    }

    void connectEvents() {
        connect(box_, &LoupeMediaBoxWidget::onZoomChange, this, [this](double f) {
            zoomLabel_->setText(QStringLiteral("%1 %").arg(f * 100.0, 0, 'f', 1));
            logEvent(QStringLiteral("onZoomChange(%1)").arg(f, 0, 'f', 4));
        });
        connect(box_, &LoupeMediaBoxWidget::onPan, this, [this](double x, double y) {
            logEvent(QStringLiteral("onPan(%1, %2)").arg(x, 0, 'f', 1).arg(y, 0, 'f', 1), true);
        });
        connect(box_, &LoupeMediaBoxWidget::onMouseMove, this, [this](QPointF, QPointF img, bool inside) {
            posLabel_->setText(inside ? QStringLiteral("x %1  y %2").arg(int(img.x())).arg(int(img.y())) : QString());
        });
        connect(box_, &LoupeMediaBoxWidget::onLayerAdd, this, [this](int i) {
            logEvent(QStringLiteral("onLayerAdd(%1)").arg(i));
            refreshLayers();
        });
        connect(box_, &LoupeMediaBoxWidget::onLayerRemove, this, [this](int i) {
            logEvent(QStringLiteral("onLayerRemove(%1)").arg(i));
            QMetaObject::invokeMethod(this, [this] { refreshLayers(); }, Qt::QueuedConnection); // after removal
        });
        connect(box_, &LoupeMediaBoxWidget::onLayerReorder, this, [this](int i) {
            logEvent(QStringLiteral("onLayerReorder(%1)").arg(i));
            refreshLayers(i);
        });
        connect(box_, &LoupeMediaBoxWidget::onLayerVisibilityChange, this, [this](int i, bool v) {
            logEvent(QStringLiteral("onLayerVisibilityChange(%1, %2)").arg(i).arg(v));
        });
        connect(box_, &LoupeMediaBoxWidget::onMediaLoaded, this, [this](int i) {
            logEvent(QStringLiteral("onMediaLoaded(%1)").arg(i));
            refreshLayers(i);
        });
        connect(box_, &LoupeMediaBoxWidget::onMediaError, this, [this](int i, const QString& msg) {
            logEvent(QStringLiteral("onMediaError(%1, \"%2\")").arg(i).arg(msg));
            statusBar()->showMessage(msg, 5000);
            refreshLayers();
        });
    }

    // Pan events come in bursts; only the last one of a burst is logged.
    void logEvent(const QString& text, bool coalesce = false) {
        const QString line = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz  ")) + text;
        if (coalesce && lastWasCoalesced_) {
            QTextCursor c = log_->textCursor();
            c.movePosition(QTextCursor::End);
            c.select(QTextCursor::BlockUnderCursor);
            c.removeSelectedText();
        }
        log_->appendPlainText(line);
        lastWasCoalesced_ = coalesce;
    }

    void refreshLayers(int selectCoreIndex = -1) {
        const QSignalBlocker block(layerList_);
        layerList_->clear();
        const int n = static_cast<int>(box_->layers.count());
        for (int i = n - 1; i >= 0; --i) {
            const lmb::Layer& l = box_->layers[static_cast<std::size_t>(i)];
            QString text = QString::fromStdString(l.name.get()).section(QLatin1Char('/'), -1);
            if (text.isEmpty())
                text = QStringLiteral("Layer %1").arg(i);
            if (l.hasError())
                text += QStringLiteral("  (%1)").arg(QString::fromStdString(l.errorMessage()));
            else if (!l.image().isNull())
                text += QStringLiteral("  %1×%2").arg(l.size().width).arg(l.size().height);
            auto* item = new QListWidgetItem(text, layerList_);
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(l.visible ? Qt::Checked : Qt::Unchecked);
            item->setData(Qt::UserRole, i);
            if (i == selectCoreIndex)
                layerList_->setCurrentItem(item);
        }
        opacity_->setEnabled(selectedLayer() >= 0);
    }

    int selectedLayer() const {
        const QListWidgetItem* item = layerList_->currentItem();
        return item ? item->data(Qt::UserRole).toInt() : -1;
    }

    void moveSelected(int delta) {
        const int idx = selectedLayer();
        const int to = idx + delta;
        if (idx >= 0 && to >= 0 && to < static_cast<int>(box_->layers.count()))
            box_->layers.move(static_cast<std::size_t>(idx), static_cast<std::size_t>(to));
    }

    LoupeMediaBoxWidget* box_ = nullptr;
    QListWidget* layerList_ = nullptr;
    QSlider* opacity_ = nullptr;
    QPlainTextEdit* log_ = nullptr;
    QLabel* zoomLabel_ = nullptr;
    QLabel* posLabel_ = nullptr;
    bool lastWasCoalesced_ = false;
};

} // namespace

// usage: lmb_qt_example [--screenshot out.png] [image ...]
// --screenshot saves the window after startup and quits (for automated checks,
// e.g. with QT_QPA_PLATFORM=offscreen).
int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QStringList args = QApplication::arguments();
    args.removeFirst();
    QString screenshot;
    if (const int i = static_cast<int>(args.indexOf(QStringLiteral("--screenshot"))); i >= 0 && i + 1 < args.size()) {
        screenshot = args.at(i + 1);
        args.remove(i, 2);
    }

    MainWindow w;
    w.show();
    w.openFiles(args);
    if (!screenshot.isEmpty()) {
        QTimer::singleShot(300, &w, [&w, screenshot] {
            const bool ok = w.grab().save(screenshot);
            QCoreApplication::exit(ok ? 0 : 1);
        });
    }
    return QApplication::exec();
}
