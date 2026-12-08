// lmb_viewer: a small Linux test application for the LoupeMediaBox widget.
//
//   lmb_viewer [image ...]        (default: example.jpg in the current folder)
//
// The first image is the base layer. On top, generated effect layers
// (vignette, color tint, letterbox, rule-of-thirds grid, scanlines) can be
// switched on/off and faded with their opacity slider. More images can be
// added with "Open…" or by dropping files onto the window.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include <QApplication>
#include <functional>

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QDragEnterEvent>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QMessageBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>

#include "lmb/qt/loupe_media_box_widget.h"

using lmb::qt::LoupeMediaBoxWidget;

namespace {

// ---- generated effect layers (all straight RGBA via setPixelColor) ---------

lmb::Image vignette(int w, int h) {
    lmb::Image img(w, h);
    const double cx = w / 2.0, cy = h / 2.0;
    const double maxR = std::sqrt(cx * cx + cy * cy);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const double r = std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy)) / maxR; // 0 center .. 1 corner
            const double t = std::clamp((r - 0.35) / 0.65, 0.0, 1.0);
            const double a = t * t * (3 - 2 * t);                                             // smoothstep
            img.setPixelColor(x, y, lmb::Color::fromRgba(0, 0, 0, static_cast<std::uint8_t>(a * 235)));
        }
    return img;
}

lmb::Image tint(int w, int h, lmb::Color c) {
    lmb::Image img(w, h);
    img.fill(c);
    return img;
}

lmb::Image letterbox(int w, int h) {
    lmb::Image img(w, h);
    const int target = static_cast<int>(w / 2.39);       // cinema 2.39:1
    const int bar = std::max(0, (h - target) / 2);
    for (int y = 0; y < h; ++y)
        if (y < bar || y >= h - bar)
            for (int x = 0; x < w; ++x)
                img.setPixelColor(x, y, lmb::Color::fromRgb(0, 0, 0));
    return img;
}

lmb::Image thirdsGrid(int w, int h) {
    lmb::Image img(w, h);
    const int thick = std::max(1, w / 1200);
    const lmb::Color line = lmb::Color::fromRgba(255, 255, 255, 170);
    for (int i = 1; i <= 2; ++i) {
        const int gx = w * i / 3, gy = h * i / 3;
        for (int y = 0; y < h; ++y)
            for (int t = -thick; t <= thick; ++t)
                img.setPixelColor(gx + t, y, line);
        for (int x = 0; x < w; ++x)
            for (int t = -thick; t <= thick; ++t)
                img.setPixelColor(x, gy + t, line);
    }
    return img;
}

lmb::Image scanlines(int w, int h) {
    lmb::Image img(w, h);
    for (int y = 0; y < h; y += 3)
        for (int x = 0; x < w; ++x)
            img.setPixelColor(x, y, lmb::Color::fromRgba(0, 0, 0, 110));
    return img;
}

// ---- one row in the layer panel ---------------------------------------------

// A small turning wheel: shown while the enhanced still frames are being made.
class Spinner : public QWidget {
public:
    explicit Spinner(QWidget* parent = nullptr) : QWidget(parent) {
        setFixedSize(18, 18);
        timer_.setInterval(60);
        QObject::connect(&timer_, &QTimer::timeout, this, [this] {
            step_ = (step_ + 1) % 12;
            update();
        });
    }
    void setBusy(bool busy) {
        busy_ = busy;
        busy ? timer_.start() : timer_.stop();
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(width() / 2.0, height() / 2.0);
        const QColor base = palette().color(QPalette::WindowText);
        if (!busy_) { // done: a check mark
            p.setPen(QPen(QColor(70, 170, 90), 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(QPolygonF{{-5, 0}, {-1.5, 4}, {5.5, -4}});
            return;
        }
        for (int i = 0; i < 12; ++i) { // 12 spokes, the leading one darkest
            QColor c = base;
            c.setAlphaF(0.15 + 0.85 * ((i + 12 - step_) % 12) / 11.0);
            p.setPen(QPen(c, 2.0, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(0, -4), QPointF(0, -8));
            p.rotate(30);
        }
    }

private:
    QTimer timer_;
    int step_ = 0;
    bool busy_ = false;
};

class LayerRow : public QWidget {
public:
    LayerRow(LoupeMediaBoxWidget* box, lmb::Layer& layer, const QString& title, bool visible, double opacity, int depth)
        : box_(box), layer_(&layer) {
        auto* h = new QHBoxLayout(this);
        h->setContentsMargins(4 + depth * 18, 2, 4, 2);
        check_ = new QCheckBox(layer.isGroup() ? QStringLiteral("▾ ") + title : title);
        if (layer.isGroup()) {
            QFont f = check_->font();
            f.setBold(true);
            check_->setFont(f);
        }
        check_->setChecked(visible);
        check_->setMinimumWidth(140);
        slider_ = new QSlider(Qt::Horizontal);
        slider_->setRange(0, 100);
        slider_->setValue(static_cast<int>(opacity * 100 + 0.5));
        value_ = new QLabel;
        value_->setMinimumWidth(36);
        mode_ = new QComboBox;
        for (int i = 0; i < lmb::kBlendModeCount; ++i)
            mode_->addItem(QString::fromLatin1(lmb::blendModeName(static_cast<lmb::BlendMode>(i))));
        mode_->setCurrentIndex(static_cast<int>(layer.blendMode.get()));
        mode_->setToolTip(QStringLiteral("Blend mode"));
        auto* rows = new QVBoxLayout;
        auto* top = new QHBoxLayout;
        top->addWidget(check_, 1);
        top->addWidget(mode_);
        auto* bottom = new QHBoxLayout;
        bottom->addWidget(slider_, 1);
        bottom->addWidget(value_);
        if (layer.hasMask() || layer.hasVectorMask()) {
            auto* maskBox = new QCheckBox(QStringLiteral("Mask"));
            maskBox->setChecked(layer.maskEnabled);
            maskBox->setToolTip(QStringLiteral("Mask on/off"));
            connect(maskBox, &QCheckBox::toggled, this, [this](bool on) { layer_->maskEnabled = on; });
            bottom->addWidget(maskBox);
        }
        rows->addLayout(top);
        rows->addLayout(bottom);
        h->addLayout(rows);
        connect(mode_, &QComboBox::currentIndexChanged, this,
                [this](int i) { layer_->blendMode = static_cast<lmb::BlendMode>(i); });
        layer.visible = visible;
        layer.opacity = opacity;
        updateLabel();
        connect(check_, &QCheckBox::toggled, this, [this](bool on) { layer_->visible = on; });
        connect(slider_, &QSlider::valueChanged, this, [this](int v) {
            layer_->opacity = v / 100.0;
            updateLabel();
        });
    }

private:
    void updateLabel() { value_->setText(QStringLiteral("%1 %").arg(slider_->value())); }

    LoupeMediaBoxWidget* box_;
    lmb::Layer* layer_;
    QCheckBox* check_;
    QSlider* slider_;
    QLabel* value_;
    QComboBox* mode_;
};

// ---- main window ----------------------------------------------------------------

class Viewer : public QMainWindow {
public:
    Viewer() {
        const std::string ff = lmb::ffmpegVersion();
        setWindowTitle(QStringLiteral("LoupeMediaBox Viewer – FFmpeg: %1")
                           .arg(ff.empty() ? QStringLiteral("not found") : QString::fromStdString(ff)));
        setAcceptDrops(true);
        box_ = new LoupeMediaBoxWidget;
        // the box's hotkeys (used while it has the focus) match the viewer's keys: F fit, G fill, F11 fullscreen
        box_->hotkeys.zoomFit = lmb::Key::F;
        box_->hotkeys.zoomFill = lmb::Key::G;
        box_->hotkeys.toggleFullscreen = lmb::Key::F11;
        box_->zoom.wheelModifiers = lmb::Modifiers::None;
        box_->setAcceptDrops(false); // the window handles drops

        auto* central = new QWidget;
        auto* layout = new QHBoxLayout(central);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(box_, 1);

        auto* panel = new QWidget;
        panelLayout_ = new QVBoxLayout(panel);
        panelLayout_->addWidget(new QLabel(QStringLiteral("<b>Layers</b> (top first)")));
        rows_ = new QVBoxLayout;
        panelLayout_->addLayout(rows_);
        panelLayout_->addStretch(1);
        help_ = new QLabel(QStringLiteral(
            "<b>Mouse</b><br>Wheel: zoom to the cursor<br>Drag: pan<br><br>"
            "<b>Keys</b><br>F fit &nbsp; G fill &nbsp; 1 100 %<br>+ / − zoom &nbsp; P pan mode<br>"
            "K markers &nbsp; Shift+K marker mode &nbsp; N minimap<br>"
            "Space play &nbsp; ←/→ ±10 s &nbsp; ↑/↓ volume &nbsp; , . frame<br>Ctrl+arrows pan &nbsp; F11 fullscreen<br>Ctrl+click: marker, Ctrl+right click: remove"));
        help_->setWordWrap(true);
        panelLayout_->addWidget(help_);
        auto* scroll = new QScrollArea;
        scroll->setWidget(panel);
        scroll->setWidgetResizable(true);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setFixedWidth(370);
        layout->addWidget(scroll);
        setCentralWidget(central);

        createToolBar();
        zoomLabel_ = new QLabel(QStringLiteral("100 %"));
        pixelLabel_ = new QLabel;
        statusBar()->addPermanentWidget(pixelLabel_);
        statusBar()->addPermanentWidget(zoomLabel_);

        connect(box_, &LoupeMediaBoxWidget::onZoomChange, this,
                [this](double f) { zoomLabel_->setText(QStringLiteral("%1 %").arg(f * 100.0, 0, 'f', 1)); });
        connect(box_, &LoupeMediaBoxWidget::onMouseMove, this, [this](QPointF, QPointF img, bool inside) { showPixel(img, inside); });
        connect(box_, &LoupeMediaBoxWidget::onMediaError, this,
                [this](int, const QString& msg) { statusBar()->showMessage(QStringLiteral("Error: ") + msg, 8000); });
        resize(1600, 950);
    }

    bool allEffects = false; // test option: start with every effect layer visible

    void play() { box_->controlPanel.play(); }

    // --docks: a tool window at the left edge (slides in when the cursor touches it)
    // and an own control panel made of plain Qt widgets instead of the built-in one
    void installDemoDocks() {
        auto* tools = new QWidget;
        tools->setStyleSheet(QStringLiteral("QWidget { background: #262a30; color: #ddd; } QPushButton { padding: 6px; }"));
        auto* tl = new QVBoxLayout(tools);
        tl->addWidget(new QLabel(QStringLiteral("<b>Tools</b>")));
        auto tool = [&](const QString& text, auto fn) {
            auto* b = new QPushButton(text);
            connect(b, &QPushButton::clicked, this, fn);
            tl->addWidget(b);
        };
        tool(QStringLiteral("Fit"), [this] { box_->zoom.zoomFit(); });
        tool(QStringLiteral("100 %"), [this] { box_->zoom.zoomOriginal(); });
        tool(QStringLiteral("Minimap"), [this] { box_->box().toggleMinimap(); });
        tool(QStringLiteral("Markers"), [this] { box_->markers.enabled = !box_->markers.enabled; });
        tool(QStringLiteral("Pin this bar"), [this] {
            lmb::Dock& d = box_->docks.left;
            d.mode = d.mode == lmb::DockMode::Pinned ? lmb::DockMode::AutoReveal : lmb::DockMode::Pinned;
        });
        tl->addStretch();
        tools->setFixedWidth(170);
        box_->setDockWidget(lmb::DockSide::Left, tools);

        auto* panel = new QWidget;
        panel->setStyleSheet(QStringLiteral("QWidget { background: #1d2a38; color: #eee; } QPushButton { padding: 4px 10px; }"));
        auto* pl = new QHBoxLayout(panel);
        auto* playButton = new QPushButton(QStringLiteral("Play"));
        auto* slider = new QSlider(Qt::Horizontal);
        slider->setRange(0, 1000);
        auto* label = new QLabel(QStringLiteral("0.0 s"));
        pl->addWidget(playButton);
        pl->addWidget(slider, 1);
        pl->addWidget(label);
        panel->setFixedHeight(48);
        lmb::ControlPanel& cp = box_->controlPanel;
        connect(playButton, &QPushButton::clicked, this, [&cp] { cp.togglePlay(); });
        connect(slider, &QSlider::sliderMoved, this, [&cp](int v) { cp.currentTime = v / 1000.0 * cp.duration(); });
        auto refresh = [&cp, playButton, slider, label] {
            playButton->setText(cp.isPlaying() ? QStringLiteral("Pause") : QStringLiteral("Play"));
            const double d = cp.duration();
            if (!slider->isSliderDown())
                slider->setValue(d > 0 ? static_cast<int>(cp.currentTime / d * 1000) : 0);
            label->setText(QStringLiteral("%1 s").arg(cp.currentTime.get(), 0, 'f', 1));
        };
        connect(box_, &LoupeMediaBoxWidget::onTimeUpdate, this, refresh);
        connect(box_, &LoupeMediaBoxWidget::onPlay, this, refresh);
        connect(box_, &LoupeMediaBoxWidget::onPause, this, refresh);
        box_->setCustomControlPanel(panel);
    }

    void openImages(const QStringList& files) {
        for (const QString& f : files)
            addImage(f);
    }

private:
    void createToolBar() {
        QToolBar* tb = addToolBar(QStringLiteral("View"));
        tb->setMovable(false);
        auto add = [&](const QString& text, const QKeySequence& key, auto fn) {
            QAction* a = tb->addAction(text);
            a->setShortcut(key);
            connect(a, &QAction::triggered, this, fn);
            return a;
        };
        add(QStringLiteral("Open…"), QKeySequence::Open, [this] {
            openImages(QFileDialog::getOpenFileNames(this, QStringLiteral("Add images as layers"), QString(),
                                                     QStringLiteral("LoupeMediaBox document (*.lmb);;Images (*.jpg *.jpeg *.png *.apng *.bmp *.gif *.webp *.tif *.tiff *.tga "
                                                                    "*.ico *.cur *.psd *.psb *.svg *.svgz *.eps *.ps *.qoi *.ppm *.pgm "
                                                                    "*.pbm *.pnm *.pam);;Video/Audio (*.mp4 *.mkv *.webm *.avi *.mov *.mpg *.mpeg *.wmv *.flv "
                                                                    "*.m4v *.ts *.lrv *.mp3 *.wav *.ogg *.flac *.m4a *.opus);;All files (*)")));
        });
        add(QStringLiteral("Save…"), QKeySequence::Save, [this] { saveDocument(); })
            ->setToolTip(QStringLiteral("Save the work as a .lmb document (Ctrl+S)"));
        tb->addSeparator();
        add(QStringLiteral("Fit"), QKeySequence(Qt::Key_F), [this] { box_->zoom.zoomFit(); });
        add(QStringLiteral("Fill"), QKeySequence(Qt::Key_G), [this] { box_->zoom.zoomFill(); });
        add(QStringLiteral("100 %"), QKeySequence(Qt::Key_1), [this] { box_->zoom.zoomOriginal(); });
        add(QStringLiteral("Zoom +"), QKeySequence(Qt::Key_Plus), [this] { box_->zoom.zoomIn(); });
        add(QStringLiteral("Zoom −"), QKeySequence(Qt::Key_Minus), [this] { box_->zoom.zoomOut(); });
        QAction* pan = add(QStringLiteral("Pan mode"), QKeySequence(Qt::Key_P),
                           [this](bool on) { on ? box_->zoom.enterPanMode() : box_->zoom.exitPanMode(); });
        pan->setCheckable(true);
        tb->addSeparator();
        QAction* pixels = add(QStringLiteral("Pixels"), QKeySequence(Qt::Key_S), [this](bool on) {
            box_->zoom.interpolation = on ? lmb::Interpolation::Nearest : lmb::Interpolation::Auto;
        });
        pixels->setCheckable(true);
        pixels->setToolTip(QStringLiteral("Hard, pixel-exact pixels when zoomed in (S); off: smooth, sharp-edged upscaling"));
        tb->addSeparator();
        // markers: Ctrl+click places, Ctrl+right click removes the nearest; marker mode without Ctrl
        QAction* markers = add(QStringLiteral("Markers"), QKeySequence(Qt::Key_K), [this](bool on) { box_->markers.enabled = on; });
        markers->setCheckable(true);
        markers->setToolTip(QStringLiteral("Show markers (K); Ctrl+click places one, Ctrl+right click removes the nearest"));
        QAction* markerMode = add(QStringLiteral("Marker mode"), QKeySequence(Qt::SHIFT | Qt::Key_K), [this, markers](bool on) {
            if (on) {
                box_->markers.enabled = true;
                markers->setChecked(true);
                box_->markers.enterMarkerMode();
            } else {
                box_->markers.exitMarkerMode();
            }
        });
        markerMode->setCheckable(true);
        markerMode->setToolTip(QStringLiteral("Plain clicks place / remove markers (Shift+K)"));
        auto* markerStyle = new QComboBox;
        markerStyle->addItems({QStringLiteral("Crosshair"), QStringLiteral("Cross"), QStringLiteral("Circle"), QStringLiteral("Dots in colors")});
        connect(markerStyle, &QComboBox::currentIndexChanged, this, [this](int i) {
            box_->markers.style = static_cast<lmb::MarkerStyle>(i);
            box_->markers.colorMode = i == 3 ? lmb::MarkerColorMode::Sequence : lmb::MarkerColorMode::Single;
        });
        tb->addWidget(markerStyle);
        add(QStringLiteral("Clear markers"), QKeySequence(), [this] { box_->markers.removeAll(); });
        tb->addSeparator();
        QAction* minimap = add(QStringLiteral("Minimap"), QKeySequence(Qt::Key_N), [this](bool on) { box_->minimap.visible = on; });
        minimap->setCheckable(true);
        minimap->setToolTip(QStringLiteral("Overview in the corner (N); click or drag in it to move the view"));
        QAction* slider = add(QStringLiteral("Zoom slider"), QKeySequence(), [this](bool on) { box_->minimap.zoomSlider = on; });
        slider->setCheckable(true);
        connect(box_, &LoupeMediaBoxWidget::onMinimapVisibilityChange, minimap, &QAction::setChecked);
        createPlaybackBar();
    }

    // Non-modal dialog: layer.adjustments for every image layer.
    // layer.transform of one layer: position, scale, angle, mirroring
    void showTransform() {
        if (transformDialog_) {
            transformDialog_->show();
            transformDialog_->raise();
            return;
        }
        auto* dlg = new QDialog(this);
        transformDialog_ = dlg;
        dlg->setWindowTitle(QStringLiteral("Transform layer"));
        auto* form = new QFormLayout(dlg);
        auto* which = new QComboBox;
        form->addRow(QStringLiteral("Layer"), which);
        auto number = [&](const QString& name, double lo, double hi, double step, int decimals, const QString& suffix) {
            auto* s = new QDoubleSpinBox;
            s->setRange(lo, hi);
            s->setSingleStep(step);
            s->setDecimals(decimals);
            s->setSuffix(suffix);
            s->setKeyboardTracking(false);
            form->addRow(name, s);
            return s;
        };
        QDoubleSpinBox* x = number(QStringLiteral("X"), -100000, 100000, 1, 1, QStringLiteral(" px"));
        QDoubleSpinBox* y = number(QStringLiteral("Y"), -100000, 100000, 1, 1, QStringLiteral(" px"));
        QDoubleSpinBox* sx = number(QStringLiteral("Width"), 0.1, 10000, 5, 1, QStringLiteral(" %"));
        QDoubleSpinBox* sy = number(QStringLiteral("Height"), 0.1, 10000, 5, 1, QStringLiteral(" %"));
        QDoubleSpinBox* angle = number(QStringLiteral("Angle"), -180, 180, 1, 1, QStringLiteral("°"));
        angle->setWrapping(true);
        auto* flipH = new QCheckBox(QStringLiteral("Mirror left-right"));
        auto* flipV = new QCheckBox(QStringLiteral("Mirror top-bottom"));
        form->addRow(QString(), flipH);
        form->addRow(QString(), flipV);
        auto* reset = new QPushButton(QStringLiteral("Reset"));
        form->addRow(QString(), reset);
        auto layers = std::make_shared<std::vector<lmb::Layer*>>();
        auto current = [this, which, layers]() -> lmb::Layer* {
            const int i = which->currentIndex();
            if (i < 0 || static_cast<std::size_t>(i) >= layers->size())
                return nullptr;
            for (std::size_t k = 0; k < box_->layers.count(); ++k) // (still there?)
                if (&box_->layers[k] == (*layers)[static_cast<std::size_t>(i)])
                    return (*layers)[static_cast<std::size_t>(i)];
            return nullptr;
        };
        auto loading = std::make_shared<bool>(false);
        auto show = [=] { // the layer's values into the fields
            lmb::Layer* l = current();
            const lmb::TransformSettings t = l ? l->transform.settings() : lmb::TransformSettings{};
            *loading = true;
            x->setValue(t.x);
            y->setValue(t.y);
            sx->setValue(t.scaleX * 100.0);
            sy->setValue(t.scaleY * 100.0);
            angle->setValue(t.angle);
            flipH->setChecked(t.flipHorizontal);
            flipV->setChecked(t.flipVertical);
            *loading = false;
        };
        auto refill = [=, this] { // the top-level image layers
            *loading = true;
            which->clear();
            layers->clear();
            for (std::size_t k = 0; k < box_->layers.count(); ++k) {
                lmb::Layer& l = box_->layers[k];
                if (l.isGroup())
                    continue;
                layers->push_back(&l);
                which->addItem(QString::fromStdString(l.name.get().empty() ? "Layer " + std::to_string(k + 1) : l.name.get()));
            }
            *loading = false;
            show();
        };
        auto apply = [=] {
            lmb::Layer* l = current();
            if (!l || *loading)
                return;
            l->transform.setSettings({x->value(), y->value(), sx->value() / 100.0, sy->value() / 100.0, angle->value(), flipH->isChecked(),
                                      flipV->isChecked()});
        };
        connect(which, &QComboBox::currentIndexChanged, dlg, [show, loading] {
            if (!*loading)
                show();
        });
        for (QDoubleSpinBox* s : {x, y, sx, sy, angle})
            connect(s, &QDoubleSpinBox::valueChanged, dlg, apply);
        connect(flipH, &QCheckBox::toggled, dlg, apply);
        connect(flipV, &QCheckBox::toggled, dlg, apply);
        connect(reset, &QPushButton::clicked, dlg, [=] {
            if (lmb::Layer* l = current())
                l->transform.reset();
            show();
        });
        connect(box_, &LoupeMediaBoxWidget::onLayerAdd, dlg, refill);
        connect(box_, &LoupeMediaBoxWidget::onLayerRemove, dlg, [dlg, refill] {
            QTimer::singleShot(0, dlg, refill); // (fired right before the removal)
        });
        connect(box_, &LoupeMediaBoxWidget::onLayerTransformChange, dlg, [show, loading] {
            if (!*loading)
                show();
        });
        refill();
        dlg->show();
    }

    void showAdjustments() {
        if (adjustDialog_) {
            adjustDialog_->show();
            adjustDialog_->raise();
            return;
        }
        auto* dlg = new QDialog(this);
        adjustDialog_ = dlg;
        dlg->setWindowTitle(QStringLiteral("Adjustments (all layers)"));
        auto* form = new QFormLayout(dlg);
        auto settings = std::make_shared<lmb::AdjustmentSettings>();
        auto enabled = std::make_shared<bool>(true);
        auto apply = [this, settings, enabled] {
            std::function<void(lmb::Layers&)> walk = [&](lmb::Layers& ls) {
                for (std::size_t i = 0; i < ls.count(); ++i) {
                    if (ls[i].isGroup()) {
                        walk(ls[i].children());
                        continue;
                    }
                    ls[i].adjustments.setSettings(*settings);
                    ls[i].adjustments.enabled = *enabled;
                }
            };
            walk(box_->layers);
        };
        std::vector<std::function<void()>> resets;
        auto slider = [&](const QString& name, int lo, int hi, int def, double scale, double lmb::AdjustmentSettings::*member) {
            auto* row = new QWidget;
            auto* hl = new QHBoxLayout(row);
            hl->setContentsMargins(0, 0, 0, 0);
            auto* s = new QSlider(Qt::Horizontal);
            s->setRange(lo, hi);
            s->setValue(def);
            s->setMinimumWidth(260);
            auto* label = new QLabel;
            label->setMinimumWidth(48);
            auto show = [label, scale](int v) { label->setText(QString::number(v * scale, 'f', scale < 1 ? 2 : 0)); };
            show(def);
            connect(s, &QSlider::valueChanged, dlg, [=](int v) {
                show(v);
                (*settings).*member = v * scale;
                apply();
            });
            hl->addWidget(s);
            hl->addWidget(label);
            form->addRow(name, row);
            resets.push_back([s, def] { s->setValue(def); });
        };
        slider(QStringLiteral("Brightness"), -100, 100, 0, 0.01, &lmb::AdjustmentSettings::brightness);
        slider(QStringLiteral("Contrast"), 0, 400, 100, 0.01, &lmb::AdjustmentSettings::contrast);
        slider(QStringLiteral("Gamma"), 10, 400, 100, 0.01, &lmb::AdjustmentSettings::gamma);
        slider(QStringLiteral("Shadows (lift)"), 0, 100, 0, 0.01, &lmb::AdjustmentSettings::shadows);
        slider(QStringLiteral("Highlights (hold back)"), 0, 100, 0, 0.01, &lmb::AdjustmentSettings::highlights);
        slider(QStringLiteral("Saturation"), 0, 400, 100, 0.01, &lmb::AdjustmentSettings::saturation);
        slider(QStringLiteral("Hue (°)"), -180, 180, 0, 1.0, &lmb::AdjustmentSettings::hue);
        slider(QStringLiteral("Sharpen"), 0, 300, 0, 0.01, &lmb::AdjustmentSettings::sharpen);
        slider(QStringLiteral("Sharpen radius"), 30, 500, 100, 0.01, &lmb::AdjustmentSettings::sharpenRadius);
        slider(QStringLiteral("Film grain (variance)"), 0, 400, 0, 1.0, &lmb::AdjustmentSettings::grainVariance);
        slider(QStringLiteral("Deblock"), 0, 100, 0, 0.01, &lmb::AdjustmentSettings::deblock);
        slider(QStringLiteral("Dering"), 0, 100, 0, 0.01, &lmb::AdjustmentSettings::dering);
        slider(QStringLiteral("Deband"), 0, 100, 0, 0.01, &lmb::AdjustmentSettings::deband);
        slider(QStringLiteral("Denoise luma spatial"), 0, 200, 0, 0.1, &lmb::AdjustmentSettings::denoiseLumaSpatial);
        slider(QStringLiteral("Denoise luma temporal"), 0, 200, 0, 0.1, &lmb::AdjustmentSettings::denoiseLumaTemporal);
        slider(QStringLiteral("Denoise chroma spatial"), 0, 200, 0, 0.1, &lmb::AdjustmentSettings::denoiseChromaSpatial);
        slider(QStringLiteral("Denoise chroma temporal"), 0, 200, 0, 0.1, &lmb::AdjustmentSettings::denoiseChromaTemporal);
        slider(QStringLiteral("Anti-flicker (frames)"), 0, 50, 0, 1.0, &lmb::AdjustmentSettings::antiFlicker);
        slider(QStringLiteral("Deblur (paused still)"), 0, 100, 0, 0.01, &lmb::AdjustmentSettings::deblur);
        slider(QStringLiteral("Deblur radius"), 30, 500, 150, 0.01, &lmb::AdjustmentSettings::deblurRadius);
        slider(QStringLiteral("Motion deblur (paused still)"), 0, 100, 0, 0.01, &lmb::AdjustmentSettings::motionDeblur);
        slider(QStringLiteral("Shutter (motion deblur)"), 5, 100, 50, 0.01, &lmb::AdjustmentSettings::motionDeblurShutter);
        auto* repair = new QCheckBox(QStringLiteral("Repair broken blocks (paused still)"));
        connect(repair, &QCheckBox::toggled, dlg, [=](bool on) {
            settings->repairBlocks = on;
            apply();
        });
        form->addRow(QStringLiteral("Transmission errors"), repair);
        auto* thr = new QCheckBox(QStringLiteral("Black/white"));
        connect(thr, &QCheckBox::toggled, dlg, [=](bool on) {
            settings->threshold = on;
            apply();
        });
        form->addRow(QStringLiteral("Threshold"), thr);
        slider(QStringLiteral("Threshold level"), 0, 100, 50, 0.01, &lmb::AdjustmentSettings::thresholdLevel);
        // the enhanced still frames (pause): turning while they are being made
        auto* stillRow = new QWidget;
        auto* sl = new QHBoxLayout(stillRow);
        sl->setContentsMargins(0, 0, 0, 0);
        auto* spinner = new Spinner;
        auto* stillLabel = new QLabel;
        sl->addWidget(spinner);
        sl->addWidget(stillLabel);
        sl->addStretch();
        auto showStill = [spinner, stillLabel](bool busy) {
            spinner->setBusy(busy);
            stillLabel->setText(busy ? QStringLiteral("Enhancing the paused frame…") : QStringLiteral("Enhanced still ready (or nothing to do)"));
        };
        showStill(box_->controlPanel.isStillEnhancing());
        connect(box_, &LoupeMediaBoxWidget::onStillEnhancingChange, dlg, showStill);
        form->addRow(QStringLiteral("Still frame"), stillRow);
        auto* on = new QCheckBox(QStringLiteral("Enabled"));
        on->setChecked(true);
        connect(on, &QCheckBox::toggled, dlg, [=](bool v) {
            *enabled = v;
            apply();
        });
        auto turn = [this](int by) { box_->document.turn(by); }; // the whole picture (document, layers, markers)
        auto* turns = new QWidget;
        auto* tl = new QHBoxLayout(turns);
        tl->setContentsMargins(0, 0, 0, 0);
        auto* left = new QPushButton(QStringLiteral("⟲ 90°"));
        auto* right = new QPushButton(QStringLiteral("⟳ 90°"));
        connect(left, &QPushButton::clicked, dlg, [turn] { turn(-1); });
        connect(right, &QPushButton::clicked, dlg, [turn] { turn(1); });
        tl->addWidget(left);
        tl->addWidget(right);
        tl->addStretch();
        form->addRow(QStringLiteral("Rotate"), turns);
        auto* reset = new QPushButton(QStringLiteral("Reset"));
        connect(reset, &QPushButton::clicked, dlg, [resets, thr, repair] {
            for (const auto& r : resets)
                r();
            thr->setChecked(false);
            repair->setChecked(false);
        });
        auto* buttons = new QWidget;
        auto* bl = new QHBoxLayout(buttons);
        bl->setContentsMargins(0, 0, 0, 0);
        bl->addWidget(on);
        bl->addStretch();
        bl->addWidget(reset);
        form->addRow(buttons);
        // new layers get the current settings too
        connect(box_, &LoupeMediaBoxWidget::onLayerAdd, dlg, [apply](int) { QTimer::singleShot(0, apply); });
        dlg->show();
    }

    // Simple Qt controls for the timeline (the library's own drawn control panel comes later).
    void createPlaybackBar() {
        QToolBar* tb = new QToolBar(QStringLiteral("Playback"));
        addToolBar(Qt::BottomToolBarArea, tb);
        tb->setMovable(false);
        lmb::ControlPanel& cp = box_->controlPanel;
        auto add = [&](const QString& text, const QKeySequence& key, auto fn) {
            QAction* a = tb->addAction(text);
            a->setShortcut(key);
            connect(a, &QAction::triggered, this, fn);
            return a;
        };
        add(QStringLiteral("⏮"), QKeySequence(Qt::Key_Comma), [&cp] { cp.prevFrame(); })->setToolTip(QStringLiteral("Previous frame (,)"));
        playAction_ = add(QStringLiteral("▶"), QKeySequence(Qt::Key_Space), [&cp] { cp.togglePlay(); });
        playAction_->setToolTip(QStringLiteral("Play / pause (Space)"));
        add(QStringLiteral("⏭"), QKeySequence(Qt::Key_Period), [&cp] { cp.nextFrame(); })->setToolTip(QStringLiteral("Next frame (.)"));
        add(QStringLiteral("⏹"), QKeySequence(), [&cp] { cp.stop(); });
        timeSlider_ = new QSlider(Qt::Horizontal);
        timeSlider_->setRange(0, 10000);
        tb->addWidget(timeSlider_);
        connect(timeSlider_, &QSlider::sliderMoved, this, [this, &cp](int v) { cp.currentTime = v / 10000.0 * cp.duration(); });
        timeLabel_ = new QLabel(QStringLiteral(" 0.00 / 0.00 s "));
        tb->addWidget(timeLabel_);
        QAction* repeat = add(QStringLiteral("Repeat"), QKeySequence(Qt::Key_R), [&cp](bool on) { cp.repeat = on; });
        repeat->setCheckable(true);
        auto* speed = new QComboBox;
        for (const char* s : {"0.25", "0.5", "1", "1.5", "2", "4"})
            speed->addItem(QStringLiteral("%1×").arg(QString::fromLatin1(s)), QString::fromLatin1(s).toDouble());
        speed->setCurrentIndex(2);
        connect(speed, &QComboBox::currentIndexChanged, this, [&cp, speed](int i) { cp.speed = speed->itemData(i).toDouble(); });
        tb->addWidget(speed);
        tb->addSeparator();
        QAction* mute = add(QStringLiteral("🔊"), QKeySequence(Qt::Key_M), [&cp](bool on) { cp.muted = on; });
        mute->setCheckable(true);
        mute->setToolTip(QStringLiteral("Mute (M)"));
        connect(box_, &LoupeMediaBoxWidget::onMuteChange, this, [mute](bool m) { mute->setText(m ? QStringLiteral("🔇") : QStringLiteral("🔊")); });
        auto* volume = new QSlider(Qt::Horizontal);
        volume->setRange(0, 100);
        volume->setValue(100);
        volume->setFixedWidth(110);
        volume->setToolTip(QStringLiteral("Volume"));
        connect(volume, &QSlider::valueChanged, this, [&cp](int v) { cp.volume = v; });
        tb->addWidget(volume);
        tb->addSeparator();
        // hardware decoding: off by default (GPU memory); switching also moves the loaded videos
        gpuAction_ = add(QStringLiteral("GPU"), QKeySequence(Qt::Key_H),
                         [this](bool on) { box_->box().hardwareDecoding = on ? lmb::HardwareDecoding::Auto : lmb::HardwareDecoding::Off; });
        gpuAction_->setCheckable(true);
        gpuAction_->setToolTip(QStringLiteral("Hardware video decoding (H); off by default, it takes GPU memory"));
        gpuLabel_ = new QLabel;
        tb->addWidget(gpuLabel_);
        add(QStringLiteral("Transform…"), QKeySequence(Qt::Key_T), [this] { showTransform(); })
            ->setToolTip(QStringLiteral("Move, scale, rotate and mirror a layer (T)"));
        add(QStringLiteral("Adjust…"), QKeySequence(Qt::Key_A), [this] { showAdjustments(); })
            ->setToolTip(QStringLiteral("Brightness, contrast, gamma, saturation, hue, sharpen, grain, threshold, rotation of all layers (A)"));
        QAction* still = add(QStringLiteral("Better still"), QKeySequence(), [this](bool on) { box_->controlPanel.stillEnhancement = on; });
        still->setCheckable(true);
        still->setChecked(true);
        still->setToolTip(QStringLiteral("While paused (also frame by frame): merge the neighbor frames into the shown one (less noise)"));
        auto* gpuTimer = new QTimer(this); // the decoder switches on its own thread
        connect(gpuTimer, &QTimer::timeout, this, [this] { updateGpuLabel(); });
        gpuTimer->start(500);
        auto update = [this, &cp] {
            const double d = cp.duration(), t = cp.currentTime;
            timeLabel_->setText(QStringLiteral(" %1 / %2 s ").arg(t, 0, 'f', 2).arg(d, 0, 'f', 2));
            if (!timeSlider_->isSliderDown())
                timeSlider_->setValue(d > 0 ? static_cast<int>(t / d * 10000.0) : 0);
            timeSlider_->setEnabled(d > 0);
        };
        connect(box_, &LoupeMediaBoxWidget::onTimeUpdate, this, update);
        connect(box_, &LoupeMediaBoxWidget::onDurationChange, this, update);
        connect(box_, &LoupeMediaBoxWidget::onPlay, this, [this] { playAction_->setText(QStringLiteral("⏸")); });
        auto paused = [this] { playAction_->setText(QStringLiteral("▶")); };
        connect(box_, &LoupeMediaBoxWidget::onPause, this, paused);
        connect(box_, &LoupeMediaBoxWidget::onMediaEnd, this, paused);
        update();
    }

    // a .lmb file: replaces the whole work
    void openDocument(const QString& path) {
        std::string error;
        std::vector<std::string> warnings;
        if (!box_->document.load(path.toUtf8().toStdString(), &error, &warnings)) {
            QMessageBox::warning(this, QStringLiteral("Open document"), QString::fromStdString(error));
            return;
        }
        haveBase_ = !box_->layers.empty();
        documentPath_ = path;
        QString text = QStringLiteral("%1: revision %2, %3 layers").arg(QFileInfo(path).fileName()).arg(box_->document.revision())
                           .arg(box_->layers.count());
        if (!warnings.empty()) {
            QStringList lines;
            for (const std::string& w : warnings)
                lines << QString::fromStdString(w);
            QMessageBox::information(this, QStringLiteral("Open document"),
                                     QStringLiteral("Some sources are missing; their saved pictures are shown:\n\n") + lines.join(QLatin1Char('\n')));
        }
        statusBar()->showMessage(text, 8000);
    }

    void saveDocument() {
        QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Save document"), documentPath_,
                                                    QStringLiteral("LoupeMediaBox document (*.lmb)"));
        if (path.isEmpty())
            return;
        if (!path.endsWith(QStringLiteral(".lmb"), Qt::CaseInsensitive))
            path += QStringLiteral(".lmb");
        std::string error;
        QElapsedTimer timer;
        timer.start();
        if (!box_->document.save(path.toUtf8().toStdString(), {}, &error)) {
            QMessageBox::warning(this, QStringLiteral("Save document"), QString::fromStdString(error));
            return;
        }
        documentPath_ = path;
        statusBar()->showMessage(QStringLiteral("Saved %1 (revision %2) in %3 ms")
                                     .arg(QFileInfo(path).fileName()).arg(box_->document.revision()).arg(timer.elapsed()), 8000);
    }

    void addImage(const QString& path) {
        if (path.endsWith(QStringLiteral(".lmb"), Qt::CaseInsensitive)) {
            openDocument(path);
            return;
        }
        QElapsedTimer timer;
        timer.start();
        lmb::Layer& layer = box_->layers.add();
        layer.name = QFileInfo(path).fileName().toStdString();
        if (!layer.load(path.toUtf8().toStdString())) {
            box_->layers.remove(box_->layers.count() - 1);
            return;
        }
        const qint64 ms = timer.elapsed();
        const lmb::Size s = layer.size();
        statusBar()->showMessage(QStringLiteral("%1: %2×%3, decoded in %4 ms")
                                     .arg(QFileInfo(path).fileName()).arg(s.width).arg(s.height).arg(ms), 8000);
        const bool first = !haveBase_;
        if (first) {
            haveBase_ = true;
            addEffects(s.width, s.height);
        } else {
            // put further images below the effects, above the previous images
            box_->layers.move(box_->layers.count() - 1, imageCount_);
        }
        ++imageCount_;
        rebuildRows();
    }

    void addEffects(int w, int h) {
        lmb::Layer& group = box_->layers.addGroup("Effects");
        struct Effect {
            const char* name;
            lmb::Image image;
            bool visible;
            double opacity;
        };
        Effect effects[] = {
            {"Warm tint", tint(w, h, lmb::Color::fromRgb(255, 140, 40)), false, 0.45},
            {"Cold tint", tint(w, h, lmb::Color::fromRgb(40, 110, 255)), false, 0.35},
            {"Scanlines", scanlines(w, h), false, 0.6},
            {"Vignette", vignette(w, h), true, 0.8},
            {"Letterbox 2.39:1", letterbox(w, h), false, 1.0},
            {"Rule of thirds", thirdsGrid(w, h), false, 0.8},
        };
        // Spotlight: a dark layer with an elliptic hole (inverted vector mask)
        lmb::Layer& spot = group.children().add();
        spot.name = "Spotlight (vector mask)";
        spot.setImage(tint(w, h, lmb::Color::fromRgb(0, 0, 0)));
        spot.setVectorMask(lmb::VectorPath().addEllipse({w * 0.28, h * 0.12, w * 0.44, h * 0.8}));
        spot.maskInverted = true;
        spot.opacity = 0.75;
        spot.visible = allEffects;

        for (Effect& e : effects) {
            lmb::Layer& l = group.children().add();
            l.name = e.name;
            l.setImage(std::move(e.image));
            l.visible = e.visible || allEffects;
            if (QString::fromLatin1(e.name).endsWith(QStringLiteral("tint")))
                l.blendMode = lmb::BlendMode::SoftLight; // tints look natural with Soft Light
            l.opacity = e.opacity;
        }
    }

    void rebuildRows() {
        while (QLayoutItem* item = rows_->takeAt(0)) {
            delete item->widget();
            delete item;
        }
        addRows(box_->layers, 0);
    }

    void addRows(lmb::Layers& layers, int depth) { // top first, groups followed by their children
        for (std::size_t i = layers.count(); i-- > 0;) {
            lmb::Layer& l = layers[i];
            rows_->addWidget(new LayerRow(box_, l, QString::fromStdString(l.name.get()), l.visible, l.opacity, depth));
            if (l.isGroup())
                addRows(l.children(), depth + 1);
        }
    }

    void showPixel(QPointF img, bool inside) {
        if (!inside || box_->layers.empty()) {
            pixelLabel_->clear();
            return;
        }
        const lmb::Color c = box_->layers[0].isGroup()
                                 ? lmb::Color{}
                                 : box_->layers[0].image().pixelColor(static_cast<int>(img.x()), static_cast<int>(img.y()));
        pixelLabel_->setText(QStringLiteral("x %1  y %2   RGB %3 %4 %5  ")
                                 .arg(static_cast<int>(img.x())).arg(static_cast<int>(img.y()))
                                 .arg(c.r).arg(c.g).arg(c.b));
    }

    void dragEnterEvent(QDragEnterEvent* e) override {
        if (e->mimeData()->hasUrls())
            e->acceptProposedAction();
    }
    void dropEvent(QDropEvent* e) override {
        QStringList files;
        for (const QUrl& u : e->mimeData()->urls())
            if (u.isLocalFile())
                files << u.toLocalFile();
        openImages(files);
    }

    LoupeMediaBoxWidget* box_ = nullptr;
    void updateGpuLabel() {
        int videos = 0, gpu = 0;
        std::function<void(lmb::Layers&)> count = [&](lmb::Layers& ls) {
            for (std::size_t i = 0; i < ls.count(); ++i) {
                lmb::Layer& l = ls[i];
                if (l.isGroup())
                    count(l.children());
                else if (l.isMedia() && !l.image().isNull()) {
                    ++videos;
                    gpu += l.isHardwareDecoded();
                }
            }
        };
        count(box_->box().layers);
        gpuAction_->setChecked(box_->box().hardwareDecoding != lmb::HardwareDecoding::Off);
        gpuLabel_->setText(videos ? QStringLiteral(" %1/%2 on GPU ").arg(gpu).arg(videos) : QString());
    }

public:
    void setHardwareDecoding(bool on) {
        box_->box().hardwareDecoding = on ? lmb::HardwareDecoding::Auto : lmb::HardwareDecoding::Off;
        updateGpuLabel();
    }

private:
    QAction* gpuAction_ = nullptr;
    QLabel* gpuLabel_ = nullptr;
    QVBoxLayout* panelLayout_ = nullptr;
    QVBoxLayout* rows_ = nullptr;
    QLabel* help_ = nullptr;
    QLabel* zoomLabel_ = nullptr;
    QLabel* pixelLabel_ = nullptr;
    QDialog* adjustDialog_ = nullptr;
    QDialog* transformDialog_ = nullptr;
    QAction* playAction_ = nullptr;
    QSlider* timeSlider_ = nullptr;
    QLabel* timeLabel_ = nullptr;
    bool haveBase_ = false;
    QString documentPath_; // the last .lmb opened or saved
    std::size_t imageCount_ = 0;
};

// --compare: the files side by side in synced boxes (zoom, pan, markers), e.g. to compare results.
class CompareWindow : public QMainWindow {
public:
    explicit CompareWindow(const QStringList& files) {
        setWindowTitle(QStringLiteral("LoupeMediaBox Viewer – compare (synced)"));
        auto* central = new QWidget;
        auto* row = new QHBoxLayout(central);
        row->setContentsMargins(4, 4, 4, 4);
        row->setSpacing(4);
        for (const QString& f : files) {
            auto* w = new LoupeMediaBoxWidget;
            w->markers.enabled = true;
            if (!boxes_.empty())
                w->syncWith(*boxes_.front());
            w->addLayerFromFile(f);
            w->setToolTip(QFileInfo(f).fileName());
            row->addWidget(w);
            boxes_.push_back(w);
        }
        setCentralWidget(central);
        QToolBar* tb = addToolBar(QStringLiteral("Sync"));
        tb->setMovable(false);
        auto toggle = [&](const QString& text, auto apply) {
            QAction* a = tb->addAction(text);
            a->setCheckable(true);
            a->setChecked(true);
            connect(a, &QAction::toggled, this, [this, apply](bool on) {
                for (LoupeMediaBoxWidget* w : boxes_)
                    apply(*w, on);
            });
        };
        toggle(QStringLiteral("Sync zoom"), [](LoupeMediaBoxWidget& w, bool on) { w.sync.zoom = on; });
        toggle(QStringLiteral("Sync pan"), [](LoupeMediaBoxWidget& w, bool on) { w.sync.pan = on; });
        toggle(QStringLiteral("Sync markers"), [](LoupeMediaBoxWidget& w, bool on) { w.sync.markers = on; });
        QAction* absolute = tb->addAction(QStringLiteral("Absolute"));
        absolute->setCheckable(true);
        absolute->setToolTip(QStringLiteral("Pass image pixels instead of positions relative to the image size"));
        connect(absolute, &QAction::toggled, this, [this](bool on) {
            for (LoupeMediaBoxWidget* w : boxes_)
                w->sync.mode = on ? lmb::SyncMode::Absolute : lmb::SyncMode::Relative;
        });
        tb->addSeparator();
        tb->addAction(QStringLiteral("Fit"), this, [this] { boxes_.front()->zoom.zoomFit(); });
        tb->addAction(QStringLiteral("Clear markers"), this, [this] { boxes_.front()->markers.removeAll(); });
        statusBar()->showMessage(QStringLiteral("Wheel: zoom · drag: pan · Ctrl+click: marker · Ctrl+right click: remove the nearest"));
        resize(1500, 650);
    }

private:
    std::vector<LoupeMediaBoxWidget*> boxes_;
};

} // namespace

// usage: lmb_viewer [--screenshot out.png] [--all-effects] [--play] [--hwdec] [image or media ...]
//        lmb_viewer --compare a.png b.png [...]   (side by side, synced)
//        lmb_viewer --docks [...]                  (a tool bar at the left edge, an own control panel)
int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QStringList args = QApplication::arguments();
    args.removeFirst();
    QString screenshot;
    if (const int i = static_cast<int>(args.indexOf(QStringLiteral("--screenshot"))); i >= 0 && i + 1 < args.size()) {
        screenshot = args.at(i + 1);
        args.remove(i, 2);
    }
    const bool allEffects = args.removeAll(QStringLiteral("--all-effects")) > 0;
    const bool play = args.removeAll(QStringLiteral("--play")) > 0; // start playback after loading
    const bool hwdec = args.removeAll(QStringLiteral("--hwdec")) > 0; // decode videos on the GPU
    const bool demoDocks = args.removeAll(QStringLiteral("--docks")) > 0;
    if (args.removeAll(QStringLiteral("--compare")) > 0) {
        if (args.size() < 2) {
            std::fprintf(stderr, "--compare needs at least two files\n");
            return 2;
        }
        CompareWindow c(args);
        c.show();
        if (!screenshot.isEmpty())
            QTimer::singleShot(400, &c, [&c, screenshot] { QCoreApplication::exit(c.grab().save(screenshot) ? 0 : 1); });
        return QApplication::exec();
    }
    if (args.isEmpty() && QFileInfo::exists(QStringLiteral("example.jpg")))
        args << QStringLiteral("example.jpg");

    Viewer w;
    w.allEffects = allEffects;
    w.show();
    if (hwdec)
        w.setHardwareDecoding(true);
    if (demoDocks)
        w.installDemoDocks();
    w.openImages(args);
    if (play)
        w.play();
    if (!screenshot.isEmpty())
        QTimer::singleShot(400, &w, [&w, screenshot] { QCoreApplication::exit(w.grab().save(screenshot) ? 0 : 1); });
    return QApplication::exec();
}
