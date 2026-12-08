// LoupeMediaBox demo: a media player like VLC, in C++ with Qt6.
//
// Playlist (dock on the right, drag & drop, double click), more files at once as layers
// with a start delay each (dock "Layers"), the built-in control panel or an own one made of
// Qt widgets, time ranges, speed, volume, fullscreen, the enhanced still frame and the layer
// effects. Everything goes through the public API of
// lmb::LoupeMediaBox (widget.box()).
//
//   lmb_demo_mediaplayer_qt6 [files...]
//   lmb_demo_mediaplayer_qt6 --selftest file   (headless check: QT_QPA_PLATFORM=offscreen)

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QComboBox>
#include <QDialog>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QMenuBar>
#include <QMimeData>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>

#include "lmb/lmb.h"
#include "lmb/qt/loupe_media_box_widget.h"

namespace {

QString formatTime(double s) {
    if (!(s >= 0))
        s = 0;
    const int total = static_cast<int>(s);
    const int ms = static_cast<int>(std::lround((s - total) * 1000)) % 1000;
    return QStringLiteral("%1:%2:%3.%4")
        .arg(total / 3600)
        .arg(total / 60 % 60, 2, 10, QLatin1Char('0'))
        .arg(total % 60, 2, 10, QLatin1Char('0'))
        .arg(ms / 100);
}

const QString kMediaFilter = QStringLiteral(
    "Media (*.mp4 *.mkv *.webm *.avi *.mov *.mpg *.mpeg *.m4v *.wmv *.flv *.ts *.mp3 *.wav *.ogg *.flac *.m4a *.opus *.gif *.webp *.png "
    "*.apng *.jpg *.jpeg *.heic *.avif *.tif *.tiff *.bmp *.svg);;All files (*)");

// An own control panel made of Qt widgets: it drives the box through controlPanel.*,
// exactly like the built-in one (the box shows and hides it on mouse movement).
class OwnPanel : public QWidget {
public:
    explicit OwnPanel(lmb::LoupeMediaBox& box, QWidget* parent = nullptr) : QWidget(parent), box_(box) {
        setAutoFillBackground(true);
        QPalette p = palette();
        p.setColor(QPalette::Window, QColor(30, 32, 36));
        p.setColor(QPalette::WindowText, Qt::white);
        setPalette(p);
        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(8, 4, 8, 4);
        auto button = [&](QStyle::StandardPixmap icon, const QString& tip, std::function<void()> f) {
            auto* b = new QToolButton;
            b->setIcon(style()->standardIcon(icon));
            b->setToolTip(tip);
            b->setAutoRaise(true);
            connect(b, &QToolButton::clicked, this, f);
            row->addWidget(b);
            return b;
        };
        auto& cp = box_.controlPanel;
        play_ = button(QStyle::SP_MediaPlay, QStringLiteral("Play / pause (Space)"), [&cp] { cp.togglePlay(); });
        button(QStyle::SP_MediaStop, QStringLiteral("Stop"), [&cp] { cp.stop(); });
        button(QStyle::SP_MediaSeekBackward, QStringLiteral("Previous frame"), [&cp] { cp.prevFrame(); });
        button(QStyle::SP_MediaSeekForward, QStringLiteral("Next frame"), [&cp] { cp.nextFrame(); });
        time_ = new QSlider(Qt::Horizontal);
        time_->setRange(0, 10000);
        connect(time_, &QSlider::sliderMoved, this, [&cp](int v) { cp.currentTime = v / 10000.0 * cp.duration(); });
        row->addWidget(time_, 1);
        label_ = new QLabel;
        row->addWidget(label_);
        speed_ = new QComboBox;
        for (double s : {0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0})
            speed_->addItem(QStringLiteral("%1x").arg(s), s);
        speed_->setCurrentIndex(3);
        connect(speed_, &QComboBox::activated, this, [this, &cp](int i) { cp.speed = speed_->itemData(i).toDouble(); });
        row->addWidget(speed_);
        repeat_ = new QCheckBox(QStringLiteral("Repeat"));
        connect(repeat_, &QCheckBox::toggled, this, [&cp](bool on) { cp.repeat = on; });
        row->addWidget(repeat_);
        mute_ = button(QStyle::SP_MediaVolume, QStringLiteral("Mute"), [&cp] { cp.muted = !cp.muted.get(); });
        volume_ = new QSlider(Qt::Horizontal);
        volume_->setRange(0, 100);
        volume_->setMaximumWidth(100);
        connect(volume_, &QSlider::valueChanged, this, [&cp](int v) { cp.volume = v; });
        row->addWidget(volume_);
        button(QStyle::SP_TitleBarMaxButton, QStringLiteral("Fullscreen"), [this] { box_.fullscreen = !box_.fullscreen.get(); });
        refresh();
        // the panel follows the box's state (also changes made by hotkeys or the API)
        box_.onPlay.connect([this] { refresh(); });
        box_.onPause.connect([this] { refresh(); });
        box_.onTimeUpdate.connect([this](double) { refresh(); });
        box_.onMediaLoaded.connect([this](lmb::Layer&) { refresh(); });
    }

    void refresh() {
        auto& cp = box_.controlPanel;
        play_->setIcon(style()->standardIcon(cp.isPlaying() ? QStyle::SP_MediaPause : QStyle::SP_MediaPlay));
        const double d = cp.duration();
        if (!time_->isSliderDown())
            time_->setValue(d > 0 ? static_cast<int>(cp.currentTime.get() / d * 10000) : 0);
        label_->setText(formatTime(cp.currentTime) + QStringLiteral(" / ") + formatTime(d));
        const QSignalBlocker b1(volume_), b2(repeat_);
        volume_->setValue(static_cast<int>(cp.volume.get()));
        repeat_->setChecked(cp.repeat);
        mute_->setIcon(style()->standardIcon(cp.muted.get() ? QStyle::SP_MediaVolumeMuted : QStyle::SP_MediaVolume));
        mute_->setVisible(cp.hasAudio());
        volume_->setVisible(cp.hasAudio());
    }

private:
    lmb::LoupeMediaBox& box_;
    QToolButton* play_;
    QToolButton* mute_;
    QSlider* time_;
    QSlider* volume_;
    QLabel* label_;
    QComboBox* speed_;
    QCheckBox* repeat_;
};

class Player : public QMainWindow {
public:
    Player() {
        setWindowTitle(QStringLiteral("LoupeMediaBox Media Player"));
        setAcceptDrops(true);
        view_ = new lmb::qt::LoupeMediaBoxWidget;
        setCentralWidget(view_);
        auto& box = view_->box();
        box.zoom.autoFit = true;
        box.controlPanel.hoverPreview = true;
        box.doubleClickAction = lmb::DoubleClickAction::Fullscreen;
        box.fullscreenHideCursor = true;
        box.onMediaEnd.connect([this] { QTimer::singleShot(0, this, [this] { playlistStep(+1, true); }); });
        box.onMediaLoaded.connect([this](lmb::Layer&) { updateStatus(); });
        box.onMediaError.connect([this](lmb::Layer&, const std::string& m) { statusBar()->showMessage(QString::fromStdString(m), 8000); });
        box.onTimeUpdate.connect([this](double) { updateStatus(); });
        ownPanel_ = new OwnPanel(box);
        ownPanel_->hide();
        buildPlaylist();
        buildLayers();
        buildMenus();
        resize(1100, 680);
    }

    lmb::LoupeMediaBox& box() { return view_->box(); }
    QListWidget* playlist() { return list_; }

    void addFiles(const QStringList& files, bool playFirst) {
        const int first = list_->count();
        for (const QString& f : files) {
            auto* item = new QListWidgetItem(QFileInfo(f).fileName());
            item->setData(Qt::UserRole, f);
            item->setToolTip(f);
            list_->addItem(item);
        }
        if (playFirst && list_->count() > first)
            playItem(first);
    }

    bool playItem(int row) {
        if (row < 0 || row >= list_->count())
            return false;
        current_ = row;
        list_->setCurrentRow(row);
        for (int i = 0; i < list_->count(); ++i) {
            QFont f = list_->item(i)->font();
            f.setBold(i == row);
            list_->item(i)->setFont(f);
        }
        auto& b = box();
        b.layers.clear();
        b.controlPanel.clearTimeRanges();
        lmb::Layer& l = b.layers.add();
        const QString path = list_->item(row)->data(Qt::UserRole).toString();
        l.name = QFileInfo(path).fileName().toStdString();
        const bool loaded = l.load(path.toStdString());
        refreshLayers();
        if (!loaded)
            return false; // (the box shows the error)
        l.adjustments.setSettings(effects_);
        b.zoom.zoomFit();
        b.controlPanel.play();
        setWindowTitle(QFileInfo(path).fileName() + QStringLiteral(" - LoupeMediaBox Media Player"));
        updateStatus();
        return true;
    }

    // next/previous playlist entry; at the end of a file only when repeat is off
    void playlistStep(int step, bool atEnd) {
        if (atEnd && box().controlPanel.repeat.get())
            return;
        if (list_->count() == 0)
            return;
        int next = current_ + step;
        if (next >= list_->count()) {
            if (atEnd && !loopList_)
                return;
            next = 0;
        }
        if (next < 0)
            next = list_->count() - 1;
        playItem(next);
    }

    void setOwnPanel(bool own) {
        view_->setCustomControlPanel(own ? ownPanel_ : nullptr);
        if (own)
            ownPanel_->refresh();
    }

    // More files at once: each a layer on top of the others (the timeline is as long as the
    // latest end: delay + duration of each layer).
    void addLayers(const QStringList& files) {
        auto& b = box();
        for (const QString& f : files) {
            lmb::Layer& l = b.layers.add();
            l.name = QFileInfo(f).fileName().toStdString();
            if (l.load(f.toStdString()))
                l.adjustments.setSettings(effects_);
        }
        refreshLayers();
        layerList_->setCurrentRow(0); // (the new top one)
        updateStatus();
    }
    QListWidget* layerList() { return layerList_; }
    QDoubleSpinBox* delayEdit() { return delay_; }
    QSpinBox* opacityEdit() { return opacity_; }

    void applyEffects(const lmb::AdjustmentSettings& s) {
        effects_ = s;
        auto& layers = box().layers;
        for (std::size_t i = 0; i < layers.count(); ++i)
            layers[i].adjustments.setSettings(s);
    }

protected:
    void dragEnterEvent(QDragEnterEvent* e) override {
        if (e->mimeData()->hasUrls())
            e->acceptProposedAction();
    }
    void dropEvent(QDropEvent* e) override {
        QStringList files;
        for (const QUrl& u : e->mimeData()->urls())
            if (u.isLocalFile())
                files << u.toLocalFile();
        addFiles(files, box().layers.count() == 0);
    }

private:
    void buildPlaylist() {
        auto* dock = new QDockWidget(QStringLiteral("Playlist"), this);
        dock->setObjectName(QStringLiteral("playlist"));
        auto* w = new QWidget;
        auto* v = new QVBoxLayout(w);
        v->setContentsMargins(4, 4, 4, 4);
        list_ = new QListWidget;
        list_->setDragDropMode(QAbstractItemView::InternalMove);
        connect(list_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* it) { playItem(list_->row(it)); });
        v->addWidget(list_);
        auto* row = new QHBoxLayout;
        auto add = [&](const QString& text, std::function<void()> f) {
            auto* b = new QPushButton(text);
            connect(b, &QPushButton::clicked, this, f);
            row->addWidget(b);
        };
        add(QStringLiteral("Add…"), [this] { addFiles(QFileDialog::getOpenFileNames(this, QStringLiteral("Add to playlist"), {}, kMediaFilter), false); });
        add(QStringLiteral("Remove"), [this] {
            const int r = list_->currentRow();
            if (r < 0)
                return;
            delete list_->takeItem(r);
            if (r == current_) {
                current_ = -1;
                box().layers.clear();
            } else if (r < current_) {
                --current_;
            }
        });
        add(QStringLiteral("Clear"), [this] {
            list_->clear();
            current_ = -1;
            box().layers.clear();
        });
        v->addLayout(row);
        auto* loop = new QCheckBox(QStringLiteral("Loop the playlist"));
        connect(loop, &QCheckBox::toggled, this, [this](bool on) { loopList_ = on; });
        v->addWidget(loop);
        dock->setWidget(w);
        addDockWidget(Qt::RightDockWidgetArea, dock);
        playlistDock_ = dock;
    }

    // the layer list shows the top layer first
    lmb::Layer* selectedLayer() {
        const int row = layerList_->currentRow();
        auto& layers = box().layers;
        if (row < 0 || row >= static_cast<int>(layers.count()))
            return nullptr;
        return &layers[layers.count() - 1 - static_cast<std::size_t>(row)];
    }

    void refreshLayers() {
        const int row = layerList_->currentRow();
        const QSignalBlocker block(layerList_);
        layerList_->clear();
        auto& layers = box().layers;
        for (std::size_t i = layers.count(); i-- > 0;) {
            const lmb::Layer& l = layers[i];
            QString text = QString::fromStdString(l.name.get());
            if (l.delay.get() > 0)
                text += QStringLiteral("  (+%1 s)").arg(l.delay.get(), 0, 'f', 1);
            if (!l.visible.get())
                text += QStringLiteral("  [hidden]");
            layerList_->addItem(text);
        }
        layerList_->setCurrentRow(std::min(row, layerList_->count() - 1));
        showLayer();
    }

    void showLayer() { // the selected layer's settings into the editors
        const lmb::Layer* l = selectedLayer();
        for (QWidget* w : std::initializer_list<QWidget*>{delay_, opacity_, visible_, removeLayer_})
            w->setEnabled(l != nullptr);
        if (!l)
            return;
        const QSignalBlocker b1(delay_), b2(opacity_), b3(visible_);
        delay_->setValue(l->delay.get());
        opacity_->setValue(static_cast<int>(std::lround(l->opacity.get() * 100)));
        visible_->setChecked(l->visible.get());
    }

    void buildLayers() {
        auto* dock = new QDockWidget(QStringLiteral("Layers"), this);
        dock->setObjectName(QStringLiteral("layers"));
        auto* w = new QWidget;
        auto* v = new QVBoxLayout(w);
        v->setContentsMargins(4, 4, 4, 4);
        layerList_ = new QListWidget;
        connect(layerList_, &QListWidget::currentRowChanged, this, [this] { showLayer(); });
        v->addWidget(layerList_);
        auto* form = new QFormLayout;
        delay_ = new QDoubleSpinBox;
        delay_->setRange(0.0, 36000.0);
        delay_->setSingleStep(0.1);
        delay_->setDecimals(2);
        delay_->setSuffix(QStringLiteral(" s"));
        connect(delay_, &QDoubleSpinBox::valueChanged, this, [this](double d) {
            if (lmb::Layer* l = selectedLayer()) {
                l->delay = d;
                refreshLayers();
                updateStatus();
            }
        });
        form->addRow(QStringLiteral("Starts after"), delay_);
        opacity_ = new QSpinBox;
        opacity_->setRange(0, 100);
        opacity_->setSuffix(QStringLiteral(" %"));
        connect(opacity_, &QSpinBox::valueChanged, this, [this](int o) {
            if (lmb::Layer* l = selectedLayer())
                l->opacity = o / 100.0;
        });
        form->addRow(QStringLiteral("Opacity"), opacity_);
        visible_ = new QCheckBox(QStringLiteral("Visible"));
        connect(visible_, &QCheckBox::toggled, this, [this](bool on) {
            if (lmb::Layer* l = selectedLayer()) {
                l->visible = on;
                refreshLayers();
            }
        });
        form->addRow(QString(), visible_);
        v->addLayout(form);
        auto* row = new QHBoxLayout;
        auto* add = new QPushButton(QStringLiteral("Add as layer…"));
        connect(add, &QPushButton::clicked, this, [this] { addLayers(QFileDialog::getOpenFileNames(this, QStringLiteral("Add as layer"), {}, kMediaFilter)); });
        row->addWidget(add);
        removeLayer_ = new QPushButton(QStringLiteral("Remove"));
        connect(removeLayer_, &QPushButton::clicked, this, [this] { removeSelectedLayer(); });
        row->addWidget(removeLayer_);
        v->addLayout(row);
        dock->setWidget(w);
        addDockWidget(Qt::RightDockWidgetArea, dock);
        layersDock_ = dock;
        showLayer();
    }

public:
    void removeSelectedLayer() {
        auto& layers = box().layers;
        const int row = layerList_->currentRow();
        if (row < 0 || row >= static_cast<int>(layers.count()))
            return;
        layers.remove(layers.count() - 1 - static_cast<std::size_t>(row));
        refreshLayers();
        updateStatus();
    }

private:
    QAction* action(QMenu* menu, const QString& text, const QKeySequence& key, std::function<void()> f) {
        auto* a = menu->addAction(text);
        if (!key.isEmpty())
            a->setShortcut(key);
        connect(a, &QAction::triggered, this, f);
        return a;
    }
    QAction* toggle(QMenu* menu, const QString& text, bool on, std::function<void(bool)> f) {
        auto* a = menu->addAction(text);
        a->setCheckable(true);
        a->setChecked(on);
        connect(a, &QAction::toggled, this, f);
        return a;
    }

    void buildMenus() {
        auto& b = box();
        auto& cp = b.controlPanel;
        QMenu* file = menuBar()->addMenu(QStringLiteral("&Media"));
        action(file, QStringLiteral("&Open…"), QKeySequence::Open, [this] {
            const QStringList f = QFileDialog::getOpenFileNames(this, QStringLiteral("Open"), {}, kMediaFilter);
            if (!f.isEmpty()) {
                list_->clear();
                addFiles(f, true);
            }
        });
        action(file, QStringLiteral("&Add to playlist…"), QKeySequence(QStringLiteral("Ctrl+Shift+O")),
               [this] { addFiles(QFileDialog::getOpenFileNames(this, QStringLiteral("Add to playlist"), {}, kMediaFilter), false); });
        action(file, QStringLiteral("Add as &layer…"), QKeySequence(QStringLiteral("Ctrl+L")),
               [this] { addLayers(QFileDialog::getOpenFileNames(this, QStringLiteral("Add as layer"), {}, kMediaFilter)); });
        action(file, QStringLiteral("Save &frame as…"), QKeySequence(QStringLiteral("Ctrl+S")), [this] {
            const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Save frame"), QStringLiteral("frame.png"),
                                                           QStringLiteral("Images (*.png *.jpg *.webp *.tif *.bmp)"));
            if (!f.isEmpty() && !box().save(f.toStdString()))
                statusBar()->showMessage(QStringLiteral("Saving failed"), 5000);
        });
        file->addSeparator();
        action(file, QStringLiteral("&Quit"), QKeySequence::Quit, [this] { close(); });

        QMenu* play = menuBar()->addMenu(QStringLiteral("&Playback"));
        action(play, QStringLiteral("Play / pause"), {}, [&cp] { cp.togglePlay(); });
        action(play, QStringLiteral("Stop"), {}, [&cp] { cp.stop(); });
        action(play, QStringLiteral("Next frame"), {}, [&cp] { cp.nextFrame(); });
        action(play, QStringLiteral("Previous frame"), {}, [&cp] { cp.prevFrame(); });
        play->addSeparator();
        action(play, QStringLiteral("Next in playlist"), QKeySequence(QStringLiteral("Ctrl+PgDown")), [this] { playlistStep(+1, false); });
        action(play, QStringLiteral("Previous in playlist"), QKeySequence(QStringLiteral("Ctrl+PgUp")), [this] { playlistStep(-1, false); });
        play->addSeparator();
        QMenu* speed = play->addMenu(QStringLiteral("&Speed"));
        auto* speeds = new QActionGroup(this);
        for (double s : {0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0, 5.0}) {
            QAction* a = toggle(speed, QStringLiteral("%1x").arg(s), s == 1.0, [&cp, s](bool on) {
                if (on)
                    cp.speed = s;
            });
            speeds->addAction(a);
        }
        toggle(play, QStringLiteral("&Repeat"), false, [&cp](bool on) { cp.repeat = on; });
        toggle(play, QStringLiteral("Start playing when loaded"), true, [&cp](bool on) { cp.autoPlay = on; });

        QMenu* ranges = menuBar()->addMenu(QStringLiteral("&Time ranges"));
        action(ranges, QStringLiteral("Mark start (I)"), {}, [&cp] { cp.markTimeRangeStart(); });
        action(ranges, QStringLiteral("Mark end (O)"), {}, [&cp] { cp.markTimeRangeEnd(); });
        action(ranges, QStringLiteral("Select next (PgDown)"), {}, [&cp] { cp.selectNextTimeRange(); });
        action(ranges, QStringLiteral("Select previous (PgUp)"), {}, [&cp] { cp.selectPrevTimeRange(); });
        action(ranges, QStringLiteral("Delete selected (Del)"), {}, [&cp] { cp.removeSelectedTimeRange(); });
        action(ranges, QStringLiteral("Clear all"), {}, [&cp] { cp.clearTimeRanges(); });
        ranges->addSeparator();
        toggle(ranges, QStringLiteral("Play the selected range only"), false, [&cp](bool on) { cp.playSelectedTimeRangeOnly = on; });
        toggle(ranges, QStringLiteral("Time ranges enabled"), true, [&cp](bool on) { cp.timeRangesEnabled = on; });

        QMenu* audio = menuBar()->addMenu(QStringLiteral("&Audio"));
        toggle(audio, QStringLiteral("&Mute"), false, [&cp](bool on) { cp.muted = on; });
        action(audio, QStringLiteral("Volume up"), QKeySequence(QStringLiteral("Ctrl+Up")), [&cp] { cp.volume = std::min(100.0, cp.volume + 10); });
        action(audio, QStringLiteral("Volume down"), QKeySequence(QStringLiteral("Ctrl+Down")), [&cp] { cp.volume = std::max(0.0, cp.volume - 10); });

        QMenu* video = menuBar()->addMenu(QStringLiteral("&Video"));
        toggle(video, QStringLiteral("Enhanced &still frame (paused)"), true, [&cp](bool on) { cp.stillEnhancement = on; });
        action(video, QStringLiteral("&Effects…"), QKeySequence(QStringLiteral("Ctrl+E")), [this] { showEffects(); });
        action(video, QStringLiteral("Rotate 90°"), QKeySequence(QStringLiteral("Ctrl+R")), [this] {
            auto& layers = box().layers;
            for (std::size_t i = 0; i < layers.count(); ++i)
                layers[i].rotation = static_cast<lmb::Rotation>((static_cast<int>(layers[i].rotation.get()) + 1) % 4);
        });
        QMenu* hw = video->addMenu(QStringLiteral("&Hardware decoding"));
        auto* hws = new QActionGroup(this);
        hws->addAction(toggle(hw, QStringLiteral("Off (CPU)"), true, [&b](bool on) {
            if (on)
                b.hardwareDecoding = lmb::HardwareDecoding::Off;
        }));
        hws->addAction(toggle(hw, QStringLiteral("Automatic (GPU if available)"), false, [&b](bool on) {
            if (on)
                b.hardwareDecoding = lmb::HardwareDecoding::Auto;
        }));

        QMenu* view = menuBar()->addMenu(QStringLiteral("V&iew"));
        action(view, QStringLiteral("&Fullscreen"), QKeySequence(Qt::Key_F11), [&b] { b.fullscreen = !b.fullscreen.get(); });
        action(view, QStringLiteral("Fit"), QKeySequence(QStringLiteral("Ctrl+0")), [&b] { b.zoom.zoomFit(); });
        action(view, QStringLiteral("Original size"), QKeySequence(QStringLiteral("Ctrl+1")), [&b] { b.zoom.zoomOriginal(); });
        view->addSeparator();
        auto* panels = new QActionGroup(this);
        panels->addAction(toggle(view, QStringLiteral("Built-in control panel"), true, [this](bool on) {
            if (on)
                setOwnPanel(false);
        }));
        panels->addAction(toggle(view, QStringLiteral("Own control panel (Qt widgets)"), false, [this](bool on) {
            if (on)
                setOwnPanel(true);
        }));
        toggle(view, QStringLiteral("Timeline preview on hover"), true, [&cp](bool on) { cp.hoverPreview = on; });
        toggle(view, QStringLiteral("Minimap"), false, [&b](bool on) { b.minimap.visible = on; });
        view->addAction(playlistDock_->toggleViewAction());
        view->addAction(layersDock_->toggleViewAction());
    }

    void showEffects() {
        auto* dlg = new QDialog(this);
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        dlg->setWindowTitle(QStringLiteral("Effects"));
        auto* form = new QFormLayout(dlg);
        auto settings = std::make_shared<lmb::AdjustmentSettings>(effects_);
        std::vector<std::function<void()>> resets;
        auto slider = [&](const QString& name, int lo, int hi, double scale, double lmb::AdjustmentSettings::*member) {
            auto* s = new QSlider(Qt::Horizontal);
            s->setRange(lo, hi);
            s->setValue(static_cast<int>(std::lround((*settings).*member / scale)));
            auto* value = new QLabel(QString::number((*settings).*member, 'g', 3));
            value->setMinimumWidth(40);
            connect(s, &QSlider::valueChanged, dlg, [=, this](int v) {
                (*settings).*member = v * scale;
                value->setText(QString::number(v * scale, 'g', 3));
                applyEffects(*settings);
            });
            const double def = lmb::AdjustmentSettings{}.*member;
            resets.push_back([s, def, scale] { s->setValue(static_cast<int>(std::lround(def / scale))); });
            auto* row = new QHBoxLayout;
            row->addWidget(s, 1);
            row->addWidget(value);
            form->addRow(name, row);
        };
        slider(QStringLiteral("Brightness"), -100, 100, 0.01, &lmb::AdjustmentSettings::brightness);
        slider(QStringLiteral("Contrast"), 0, 300, 0.01, &lmb::AdjustmentSettings::contrast);
        slider(QStringLiteral("Gamma"), 20, 300, 0.01, &lmb::AdjustmentSettings::gamma);
        slider(QStringLiteral("Saturation"), 0, 300, 0.01, &lmb::AdjustmentSettings::saturation);
        slider(QStringLiteral("Hue (°)"), -180, 180, 1.0, &lmb::AdjustmentSettings::hue);
        slider(QStringLiteral("Shadows"), 0, 100, 0.01, &lmb::AdjustmentSettings::shadows);
        slider(QStringLiteral("Highlights"), 0, 100, 0.01, &lmb::AdjustmentSettings::highlights);
        slider(QStringLiteral("Sharpen"), 0, 300, 0.01, &lmb::AdjustmentSettings::sharpen);
        slider(QStringLiteral("Denoise (spatial)"), 0, 100, 0.1, &lmb::AdjustmentSettings::denoiseLumaSpatial);
        slider(QStringLiteral("Denoise (over time)"), 0, 100, 0.1, &lmb::AdjustmentSettings::denoiseLumaTemporal);
        slider(QStringLiteral("Anti-flicker (frames)"), 0, 50, 1.0, &lmb::AdjustmentSettings::antiFlicker);
        slider(QStringLiteral("Deblock"), 0, 100, 0.01, &lmb::AdjustmentSettings::deblock);
        slider(QStringLiteral("Deband"), 0, 100, 0.01, &lmb::AdjustmentSettings::deband);
        slider(QStringLiteral("Deblur (paused)"), 0, 100, 0.01, &lmb::AdjustmentSettings::deblur);
        auto* reset = new QPushButton(QStringLiteral("Reset"));
        connect(reset, &QPushButton::clicked, dlg, [resets] {
            for (const auto& r : resets)
                r();
        });
        form->addRow(reset);
        dlg->show();
    }

    void updateStatus() {
        auto& b = box();
        if (b.layers.count() == 0) {
            statusBar()->clearMessage();
            return;
        }
        const lmb::Layer& l = b.layers[0];
        const lmb::Size s = l.size();
        QString text = QStringLiteral("%1 x %2   %3 / %4   %5x")
                           .arg(s.width)
                           .arg(s.height)
                           .arg(formatTime(b.controlPanel.currentTime))
                           .arg(formatTime(b.controlPanel.duration()))
                           .arg(b.controlPanel.speed.get());
        if (l.isHardwareDecoded())
            text += QStringLiteral("   GPU");
        if (l.isStillEnhanced())
            text += QStringLiteral("   enhanced still");
        if (b.layers.count() > 1)
            text += QStringLiteral("   %1 layers").arg(b.layers.count());
        statusBar()->showMessage(text);
    }

    lmb::qt::LoupeMediaBoxWidget* view_;
    OwnPanel* ownPanel_;
    QListWidget* list_ = nullptr;
    QDockWidget* playlistDock_ = nullptr;
    QListWidget* layerList_ = nullptr;
    QDoubleSpinBox* delay_ = nullptr;
    QSpinBox* opacity_ = nullptr;
    QCheckBox* visible_ = nullptr;
    QPushButton* removeLayer_ = nullptr;
    QDockWidget* layersDock_ = nullptr;
    int current_ = -1;
    bool loopList_ = false;
    lmb::AdjustmentSettings effects_;
};

// Headless check for CTest: plays the file, uses the panels, ranges, speed and effects.
int selfTest(Player& p, const QString& file) {
    int failures = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) {
            std::printf("FAILED: %s\n", what);
            ++failures;
        }
    };
    auto wait = [](int ms) {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms)
            QApplication::processEvents(QEventLoop::AllEvents, 5);
    };
    auto& b = p.box();
    p.addFiles({file, file}, true);
    check(b.layers.count() == 1 && b.layers[0].isMedia(), "the file loads as media");
    wait(300);
    check(b.controlPanel.duration() > 0, "duration known");
    b.controlPanel.pause();
    b.controlPanel.currentTime = 0.4;
    wait(100);
    b.controlPanel.markTimeRangeStart();
    b.controlPanel.currentTime = 0.8;
    wait(100);
    b.controlPanel.markTimeRangeEnd();
    check(b.controlPanel.selectedTimeRange.get() == 0, "a time range was made and selected");
    b.controlPanel.speed = 2.0;
    p.setOwnPanel(true);
    wait(100);
    p.setOwnPanel(false);
    lmb::AdjustmentSettings s;
    s.brightness = 0.1;
    s.shadows = 0.3;
    p.applyEffects(s);
    check(b.layers[0].adjustments.brightness.get() == 0.1, "effects reach the layer");
    b.controlPanel.clearTimeRanges(); // (else the end of the range ends the file: the playlist moves on by itself)
    b.controlPanel.currentTime = 0.0;
    b.controlPanel.play();
    wait(300);
    const int before = p.playlist()->currentRow();
    p.playlistStep(+1, false);
    check(b.layers.count() == 1 && p.playlist()->currentRow() == (before + 1) % 2, "the next playlist entry plays");
    check(b.layers[0].adjustments.shadows.get() == 0.3, "effects stay for the next entry");
    // a second file as a layer that starts 0.5 s later: the timeline gets longer by that
    b.controlPanel.pause();
    const double alone = b.controlPanel.duration();
    p.addLayers({file});
    check(b.layers.count() == 2 && p.layerList()->count() == 2 && p.layerList()->currentRow() == 0, "added as the top layer");
    p.delayEdit()->setValue(0.5);
    check(std::abs(b.layers[1].delay.get() - 0.5) < 1e-9, "the delay reaches the layer");
    check(std::abs(b.controlPanel.duration() - (alone + 0.5)) < 0.05, "the timeline ends at the latest layer end");
    p.opacityEdit()->setValue(50);
    check(std::abs(b.layers[1].opacity.get() - 0.5) < 1e-9, "the opacity reaches the layer");
    b.controlPanel.currentTime = 0.2;
    wait(100);
    p.removeSelectedLayer();
    check(b.layers.count() == 1 && std::abs(b.controlPanel.duration() - alone) < 0.05, "removed again");
    b.fullscreen = true;
    wait(100);
    b.fullscreen = false;
    wait(100);
    std::printf(failures ? "media player self test: %d failure(s)\n" : "media player self test: OK\n", failures);
    return failures ? 1 : 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("LoupeMediaBox Media Player"));
    Player player;
    QStringList args = QApplication::arguments().mid(1);
    if (args.size() == 2 && args[0] == QStringLiteral("--selftest")) {
        player.show();
        return selfTest(player, args[1]);
    }
    player.show();
    player.addFiles(args, true);
    return QApplication::exec();
}
