// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GAMEWRAPPERCAPTUREWIDGETS_H
#define GAMEWRAPPERCAPTUREWIDGETS_H

#include "Game/GameLightingBridge.h"
#include "GameArtLookup.h"
#include "GameWrapperCapture.h"
#include "PluginTheme.h"

#include <QCheckBox>
#include <QColor>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPen>
#include <QPixmap>
#include <QResizeEvent>
#include <QSizePolicy>
#include <QStringList>
#include <QStyle>
#include <QStyleOptionButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

/** Channel average colour — painted (no setStyleSheet; follows host palette border). */
class ChannelColorSwatch : public QWidget
{
public:
    explicit ChannelColorSwatch(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setFixedSize(14, 14);
        setToolTip(QStringLiteral("Average colour for this game channel"));
    }

    void setColor(const QColor& c)
    {
        if(c == color_)
        {
            return;
        }
        color_ = c;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.fillRect(rect(), color_.isValid() ? color_ : QColor(18, 18, 18));
        p.setPen(QPen(PluginTheme::Line(palette(), 90, 110), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(rect().adjusted(0, 0, -1, -1));
    }

private:
    QColor color_ = QColor(18, 18, 18);
};

/** Live channel matrix preview. */
class ChromaGridPreview : public QWidget
{
public:
    explicit ChromaGridPreview(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setToolTip(QStringLiteral("Live LED grid for this game channel (mouse / keyboard / menu)."));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setMinimumHeight(28);
        setMaximumHeight(48);
        setFixedHeight(36);
    }

    void clear()
    {
        if(!active_ && rows_ == 0 && cols_ == 0 && rgb_.empty())
        {
            return;
        }
        active_ = false;
        rows_ = 0;
        cols_ = 0;
        rgb_.clear();
        update();
    }

    void setFromSample(const GameLightingBridge::DeviceSample& sample)
    {
        if(!sample.active)
        {
            clear();
            return;
        }
        const int rows = sample.has_grid ? (int)sample.grid_rows : 1;
        const int cols = sample.has_grid ? (int)sample.grid_cols : 1;
        const int cells = std::max(0, rows * cols);
        bool changed = (rows != rows_) || (cols != cols_) || (sample.active != active_);
        if((int)rgb_.size() != cells * 3)
        {
            rgb_.assign((size_t)std::max(0, cells * 3), 0);
            changed = true;
        }
        if(cells > 0)
        {
            if(sample.has_grid)
            {
                const size_t nbytes = (size_t)cells * 3u;
                if(std::memcmp(rgb_.data(), sample.grid_rgb.data(), nbytes) != 0)
                {
                    std::memcpy(rgb_.data(), sample.grid_rgb.data(), nbytes);
                    changed = true;
                }
            }
            else
            {
                const std::uint8_t flat[3] = {(std::uint8_t)std::lround(std::clamp(sample.r, 0.0f, 1.0f) * 255.0f),
                                             (std::uint8_t)std::lround(std::clamp(sample.g, 0.0f, 1.0f) * 255.0f),
                                             (std::uint8_t)std::lround(std::clamp(sample.b, 0.0f, 1.0f) * 255.0f)};
                if(rgb_[0] != flat[0] || rgb_[1] != flat[1] || rgb_[2] != flat[2])
                {
                    rgb_[0] = flat[0];
                    rgb_[1] = flat[1];
                    rgb_[2] = flat[2];
                    changed = true;
                }
            }
        }
        rows_ = rows;
        cols_ = cols;
        active_ = sample.active;
        (void)changed;
        /* Always repaint so a stuck wash cannot outlive the bridge sample. */
        update();
    }

    QSize sizeHint() const override
    {
        return QSize(160, 36);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.fillRect(rect(), QColor(18, 18, 18));
        if(!active_ || rows_ <= 0 || cols_ <= 0 || rgb_.empty())
        {
            p.setPen(QColor(70, 70, 70));
            p.drawText(rect(), Qt::AlignCenter, QStringLiteral("—"));
            return;
        }

        const int gap = 1;
        const float cell_w = std::max(1.0f, (float)(width() - gap * (cols_ + 1)) / (float)cols_);
        const float cell_h = std::max(1.0f, (float)(height() - gap * (rows_ + 1)) / (float)rows_);
        const float cell = std::min(cell_w, cell_h);
        const float grid_w = cell * (float)cols_ + (float)gap * (float)(cols_ + 1);
        const float grid_h = cell * (float)rows_ + (float)gap * (float)(rows_ + 1);
        const float ox = std::max(0.0f, ((float)width() - grid_w) * 0.5f);
        const float oy = std::max(0.0f, ((float)height() - grid_h) * 0.5f);

        for(int row = 0; row < rows_; ++row)
        {
            for(int col = 0; col < cols_; ++col)
            {
                const int idx = (row * cols_ + col) * 3;
                if(idx + 2 >= (int)rgb_.size())
                {
                    continue;
                }
                const QColor c(rgb_[(size_t)idx], rgb_[(size_t)idx + 1], rgb_[(size_t)idx + 2]);
                const QRectF r(ox + (float)gap + (float)col * (cell + (float)gap),
                               oy + (float)gap + (float)row * (cell + (float)gap),
                               cell,
                               cell);
                p.fillRect(r, c);
            }
        }
    }

private:
    int rows_ = 0;
    int cols_ = 0;
    bool active_ = false;
    std::vector<std::uint8_t> rgb_;
};

/** Game art + vendor + live state for the effect panel header. */
class GameWrapperBanner : public QFrame
{
public:
    explicit GameWrapperBanner(QWidget* parent = nullptr) : QFrame(parent)
    {
        setFrameShape(QFrame::StyledPanel);
        QVBoxLayout* col = new QVBoxLayout(this);
        col->setContentsMargins(8, 8, 8, 8);
        col->setSpacing(6);
        art_ = new QLabel(this);
        art_->setAlignment(Qt::AlignCenter);
        art_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        art_->setMinimumWidth(0);
        art_->hide();
        col->addWidget(art_);

        QHBoxLayout* row = new QHBoxLayout();
        row->setSpacing(10);
        thumb_ = new QLabel(this);
        thumb_->setFixedSize(kThumb, kThumb);
        thumb_->setAlignment(Qt::AlignCenter);
        thumb_->hide(); /* shown once a game with art or an icon is found */
        row->addWidget(thumb_, 0, Qt::AlignTop);
        QVBoxLayout* info = new QVBoxLayout();
        info->setSpacing(2);
        QHBoxLayout* top = new QHBoxLayout();
        top->setSpacing(8);
        system_ = new QLabel(this);
        system_->setAutoFillBackground(true);
        system_->setContentsMargins(7, 1, 7, 1);
        {
            QPalette sp = system_->palette();
            sp.setColor(QPalette::Window, PluginTheme::Accent(sp));
            sp.setColor(QPalette::WindowText, sp.color(QPalette::HighlightedText));
            system_->setPalette(sp);
        }
        top->addWidget(system_);
        live_ = new QLabel(this);
        live_->setTextFormat(Qt::PlainText);
        top->addWidget(live_);
        top->addStretch(1);
        info->addLayout(top);
        title_ = new QLabel(this);
        QFont tf = title_->font();
        tf.setBold(true);
        tf.setPointSizeF(tf.pointSizeF() * 1.25);
        title_->setFont(tf);
        title_->setWordWrap(true);
        info->addWidget(title_);
        detail_ = new QLabel(this);
        detail_->setWordWrap(true);
        PluginTheme::MuteLabel(detail_);
        info->addWidget(detail_);
        row->addLayout(info, 1);
        col->addLayout(row);
        warn_ = new QLabel(this);
        warn_->setWordWrap(true);
        {
            QPalette wp = warn_->palette();
            wp.setColor(QPalette::WindowText, PluginTheme::StatusColor(wp, PluginTheme::Status::Warning));
            warn_->setPalette(wp);
        }
        warn_->hide();
        col->addWidget(warn_);
        setGame(QString(), QString(), false);
    }

    /** Something stops the game reaching the lights (empty: all fine). Shown under the game, amber. */
    void setWarning(const QString& text)
    {
        if(warn_->text() == text && warn_->isVisible() == !text.isEmpty())
            return;
        warn_->setText(text);
        warn_->setVisible(!text.isEmpty());
    }

    void setGame(const QString& system, const QString& exe, bool live)
    {
        const QString key = system + QLatin1Char('|') + exe + (live ? QStringLiteral("|1") : QStringLiteral("|0"));
        GameArtLookup::GameInfo info;
        if(!exe.isEmpty())
            info = GameArtLookup::Lookup(exe);
        const QString art_key = info.art_path + info.exe_path;
        if(key == key_ && art_key == art_key_)
            return;
        key_ = key;

        /* The system chip only names a real system; with no game the title says it all. */
        system_->setText(system);
        system_->setVisible(!system.isEmpty());
        live_->setText(live ? QStringLiteral("● Live") : system.isEmpty() ? QString() : QStringLiteral("● Quiet"));
        live_->setVisible(!live_->text().isEmpty());
        {
            QPalette lp = live_->palette();
            lp.setColor(QPalette::WindowText,
                        PluginTheme::StatusColor(lp, live ? PluginTheme::Status::Active
                                                          : PluginTheme::Status::Off));
            live_->setPalette(lp);
        }
        if(exe.isEmpty())
        {
            title_->setText(system.isEmpty() ? QStringLiteral("Waiting for a game")
                                             : QStringLiteral("%1 game").arg(system));
            detail_->setText(system.isEmpty() ? QStringLiteral("Start one of your games and it shows here.")
                                              : QString());
        }
        else
        {
            title_->setText(info.name.isEmpty() ? exe : info.name);
            QStringList bits;
            if(!info.store.isEmpty())
                bits << info.store;
            bits << exe;
            detail_->setText(bits.join(QStringLiteral(" · ")));
        }

        if(art_key != art_key_)
        {
            art_key_ = art_key;
            art_src_ = info.art_path.isEmpty() ? QPixmap() : QPixmap(info.art_path);
            art_wide_ = info.art_wide && !art_src_.isNull();
            art_w_ = -1;
            if(art_wide_)
            {
                thumb_->hide();
            }
            else
            {
                QPixmap t = !art_src_.isNull() ? art_src_ : info.icon.pixmap(kThumb, kThumb);
                thumb_->setPixmap(t.isNull() ? QPixmap()
                                             : t.scaled(kThumb, kThumb, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                thumb_->setVisible(!t.isNull());
            }
            rescale();
        }
    }

protected:
    void resizeEvent(QResizeEvent* e) override
    {
        QFrame::resizeEvent(e);
        rescale();
    }

private:
    static constexpr int kThumb = 48;
    static constexpr int kArtMaxH = 120;

    void rescale()
    {
        if(!art_wide_)
        {
            art_->hide();
            return;
        }
        const int w = std::max(1, art_->width() > 1 ? art_->width() : contentsRect().width() - 16);
        if(w == art_w_ && art_->isVisible())
            return;
        art_w_ = w;
        QPixmap scaled = art_src_.scaledToWidth(w, Qt::SmoothTransformation);
        if(scaled.height() > kArtMaxH)
            scaled = scaled.copy(0, (scaled.height() - kArtMaxH) / 2, w, kArtMaxH);
        art_->setFixedHeight(scaled.height());
        art_->setPixmap(scaled);
        art_->show();
    }

    QLabel* art_ = nullptr;
    QLabel* thumb_ = nullptr;
    QLabel* system_ = nullptr;
    QLabel* live_ = nullptr;
    QLabel* warn_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* detail_ = nullptr;
    QPixmap art_src_;
    bool art_wide_ = false;
    int art_w_ = -1;
    QString key_;
    QString art_key_;
};

/** Live amBX room radar: eight wedges round the seat (N at top).
 *  height_band 0/1/2 = Top/Mid/Bottom of the 9×3 cube; -1 max-blends all heights. */
class AmbxCompassPreview : public QWidget
{
public:
    explicit AmbxCompassPreview(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setToolTip(QStringLiteral(
            "amBX room radar, seen from above. The middle (C) is this layer's Spatial Anchor: pick a "
            "User or Chair reference point there so C is you. N is the front wall ahead. Each room "
            "LED takes the colour of the wedge it sits in, seen from the anchor."));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setMinimumHeight(96);
        setFixedHeight(110);
    }

    /** Footer under the radar ("Top" / "Mid" / "Bottom", or a longer hint). */
    void setBandLabel(const QString& label)
    {
        if(band_label_ == label)
            return;
        band_label_ = label;
        update();
    }

    /**
     * @param height_band 0=Top, 1=Mid, 2=Bottom of the amBX 9×3 cube;
     *                    -1 max-blends all three heights into one compass.
     */
    void setFromCube(const GameLightingBridge::DeviceSample& sample, int height_band = -1)
    {
        bool changed = (sample.active != active_) || (height_band != height_band_);
        height_band_ = height_band;
        active_ = sample.active && GameWrapperCapture::IsAmbxCubeGrid(sample);
        if(!active_)
        {
            for(int i = 0; i < 9; ++i)
            {
                if(rgb_[i][0] | rgb_[i][1] | rgb_[i][2])
                {
                    changed = true;
                }
                rgb_[i][0] = rgb_[i][1] = rgb_[i][2] = 0;
            }
            if(changed)
            {
                update();
            }
            return;
        }

        for(int compass = 0; compass < 9; ++compass)
        {
            const int crow = compass / 3;
            const int ccol = compass % 3;
            std::uint8_t br = 0, bg = 0, bb = 0;
            if(height_band >= 0 && height_band < 3)
            {
                const int row = height_band * 3 + crow;
                const std::size_t off = ((std::size_t)row * 3u + (std::size_t)ccol) * 3u;
                br = sample.grid_rgb[off + 0];
                bg = sample.grid_rgb[off + 1];
                bb = sample.grid_rgb[off + 2];
            }
            else
            {
                for(int layer = 0; layer < 3; ++layer)
                {
                    const int row = layer * 3 + crow;
                    const std::size_t off = ((std::size_t)row * 3u + (std::size_t)ccol) * 3u;
                    br = std::max(br, sample.grid_rgb[off + 0]);
                    bg = std::max(bg, sample.grid_rgb[off + 1]);
                    bb = std::max(bb, sample.grid_rgb[off + 2]);
                }
            }
            if(rgb_[compass][0] != br || rgb_[compass][1] != bg || rgb_[compass][2] != bb)
            {
                rgb_[compass][0] = br;
                rgb_[compass][1] = bg;
                rgb_[compass][2] = bb;
                changed = true;
            }
        }
        if(changed)
        {
            update();
        }
    }

    QSize sizeHint() const override
    {
        return QSize(100, 110);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        const QPalette& pal = palette();
        p.fillRect(rect(), PluginTheme::TileFill(pal));
        const QColor edge = PluginTheme::Line(pal, 60, 70);
        const QString waiting = band_label_.isEmpty()
                                    ? QStringLiteral("amBX — waiting")
                                    : band_label_ + QStringLiteral(" — waiting");
        if(!active_)
        {
            p.setPen(PluginTheme::MutedText(pal));
            p.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap, waiting);
            return;
        }

        static const int kSectorCell[8] = {1, 2, 5, 8, 7, 6, 3, 0}; /* N NE E SE S SW W NW */
        static const char* kSectorLabel[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
        const int label_h = 12;
        const qreal avail_h = (qreal)(height() - label_h - 4);
        /* Always a circle: the widest the tile allows, never stretched. */
        const qreal side = std::max<qreal>(16.0, std::min<qreal>((qreal)width() - 6.0, avail_h));
        const qreal rw = side;
        const qreal rh = side;
        const QRectF outer(((qreal)width() - side) * 0.5, 2.0 + (avail_h - side) * 0.5, side, side);
        const QPointF mid = outer.center();

        p.setRenderHint(QPainter::Antialiasing, true);
        QFont f = font();
        f.setPointSize(std::max(6, f.pointSize() - 3));
        p.setFont(f);

        auto cell_color = [&](int cell) {
            return QColor(rgb_[cell][0], rgb_[cell][1], rgb_[cell][2]);
        };
        auto text_pen = [&](int cell) {
            const int lum = (int)rgb_[cell][0] + (int)rgb_[cell][1] + (int)rgb_[cell][2];
            return lum > 280 ? QColor(20, 20, 20) : QColor(225, 225, 225);
        };

        for(int k = 0; k < 8; ++k)
        {
            /* Qt angles: 0 = 3 o'clock, counter-clockwise, 1/16 degree. */
            const qreal centre_deg = 90.0 - 45.0 * (qreal)k;
            p.setPen(QPen(edge, 1.0));
            p.setBrush(cell_color(kSectorCell[k]));
            p.drawPie(outer, (int)std::lround((centre_deg - 22.5) * 16.0), 45 * 16);
        }

        const QRectF inner(mid.x() - rw * 0.17, mid.y() - rh * 0.17, rw * 0.34, rh * 0.34);
        p.setPen(QPen(edge, 1.0));
        p.setBrush(cell_color(4));
        p.drawEllipse(inner);
        p.setPen(text_pen(4));
        p.drawText(inner, Qt::AlignCenter, QStringLiteral("C"));

        for(int k = 0; k < 8; ++k)
        {
            const qreal rad = (90.0 - 45.0 * (qreal)k) * 3.14159265358979 / 180.0;
            const QPointF at(mid.x() + std::cos(rad) * rw * 0.36, mid.y() - std::sin(rad) * rh * 0.36);
            const QRectF box(at.x() - 10.0, at.y() - 6.0, 20.0, 12.0);
            p.setPen(text_pen(kSectorCell[k]));
            p.drawText(box, Qt::AlignCenter, QString::fromUtf8(kSectorLabel[k]));
        }

        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(PluginTheme::MutedText(pal));
        const QString foot = band_label_.isEmpty()
                                 ? QStringLiteral("N = front wall")
                                 : band_label_;
        p.drawText(QRect(0, height() - label_h, width(), label_h),
                   Qt::AlignHCenter | Qt::AlignVCenter,
                   foot);
    }

private:
    bool active_ = false;
    int height_band_ = -1;
    QString band_label_;
    std::uint8_t rgb_[9][3] = {};
};

/** amBX AmbxAux waveform id → short label (0 = none). */
/** Plain name of an amBX rumble waveform (ambx_waveform.h ids); empty when the game named none. */
inline const char* AmbxWaveformLabel(std::uint8_t wave)
{
    switch(wave)
    {
        case 1: return "hit";
        case 2: return "thud";
        case 3: return "explosion";
        case 4: return "gunshot";
        case 5: return "road rumble";
        case 6: return "soft rumble";
        case 7: return "hard rumble";
        case 8: return "quake";
        case 9: return "engine";
        case 10: return "crash";
        case 11: return "boing";
        case 12: return "rattle";
        case 13: return "thunder";
        default: return "";
    }
}

/**
 * Shared look for the amBX output meters: a slim tile in the Live card, an animated disc on the left,
 * the output's name and its value on the right (theme colours, like the rest of the plugin).
 */
inline void PaintAmbxMeterText(QPainter& p, const QPalette& pal, const QRectF& area, const QString& name,
                               const QString& value, bool on)
{
    QFont f = p.font();
    p.setPen(PluginTheme::MutedText(pal));
    p.drawText(area.adjusted(0, 0, 0, -area.height() * 0.5), Qt::AlignLeft | Qt::AlignBottom, name);
    QFont vf = f;
    vf.setBold(true);
    p.setFont(vf);
    p.setPen(on ? pal.color(QPalette::Text) : PluginTheme::MutedText(pal));
    p.drawText(area.adjusted(0, area.height() * 0.5, 0, 0), Qt::AlignLeft | Qt::AlignTop, value);
    p.setFont(f);
}

/** Room-max fan level: spinning blades and %. */
class AmbxFanMeter : public QWidget
{
public:
    explicit AmbxFanMeter(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setToolTip(QStringLiteral("amBX fan (loudest fan in the room). The blades spin faster as it rises."));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFixedHeight(44);
        timer_.setInterval(33);
        connect(&timer_, &QTimer::timeout, this, [this]() {
            if(level_ <= 0.001f)
                return;
            angle_ += 6.0 * (double)level_ + 1.0;
            if(angle_ >= 360.0)
                angle_ -= 360.0;
            update();
        });
    }

    void clear()
    {
        setLevel(0.f);
    }

    void setLevel(float fan01)
    {
        fan01 = std::clamp(fan01, 0.f, 1.f);
        const bool was = level_ > 0.001f;
        const bool now = fan01 > 0.001f;
        if(std::fabs(level_ - fan01) < 0.005f && was == now)
            return;
        level_ = fan01;
        if(now && !timer_.isActive())
            timer_.start();
        else if(!now && timer_.isActive())
            timer_.stop();
        update();
    }

    QSize sizeHint() const override
    {
        return QSize(120, 44);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        const QPalette& pal = palette();
        p.fillRect(rect(), PluginTheme::TileFill(pal));
        p.setRenderHint(QPainter::Antialiasing, true);

        const qreal side = (qreal)height() - 8.0;
        const QRectF disc(6.0, 4.0, side, side);
        const QPointF mid = disc.center();
        const qreal r = side * 0.5;
        const bool on = level_ > 0.001f;

        p.setPen(QPen(PluginTheme::Line(pal, 60, 70), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(disc.adjusted(0.5, 0.5, -0.5, -0.5));

        p.setPen(Qt::NoPen);
        p.setBrush(on ? PluginTheme::Accent(pal) : PluginTheme::Line(pal, 70, 80));
        p.save();
        p.translate(mid);
        p.rotate(angle_);
        for(int i = 0; i < 3; ++i)
        {
            p.rotate(120.0);
            QPainterPath path;
            path.moveTo(0, 0);
            path.quadTo(r * 0.35, -r * 0.22, r * 0.9, -r * 0.1);
            path.quadTo(r * 0.55, r * 0.14, 0, 0);
            p.drawPath(path);
        }
        p.restore();
        p.setBrush(PluginTheme::TileFill(pal));
        p.setPen(QPen(PluginTheme::Line(pal, 60, 70), 1.0));
        p.drawEllipse(mid, r * 0.18, r * 0.18);

        p.setRenderHint(QPainter::Antialiasing, false);
        const QString value = on ? QStringLiteral("%1%").arg(qRound(level_ * 100.f)) : QStringLiteral("Off");
        PaintAmbxMeterText(p, pal, QRectF(disc.right() + 8.0, 0, width() - disc.right() - 12.0, height()),
                           QStringLiteral("Fan"), value, on);
    }

private:
    float level_ = 0.f;
    double angle_ = 0.0;
    QTimer timer_;
};

/** Room-max rumble: pulsing rings, % and waveform. */
class AmbxRumbleMeter : public QWidget
{
public:
    explicit AmbxRumbleMeter(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setToolTip(QStringLiteral("amBX rumble (strongest in the room) and its waveform."));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFixedHeight(44);
        timer_.setInterval(33);
        connect(&timer_, &QTimer::timeout, this, [this]() {
            if(level_ <= 0.001f)
                return;
            phase_ += 0.18 + (double)level_ * 0.35;
            if(phase_ >= 6.283185307179586)
                phase_ -= 6.283185307179586;
            update();
        });
    }

    void clear()
    {
        setLevel(0.f, 0);
    }

    void setLevel(float rumble01, std::uint8_t wave_id)
    {
        rumble01 = std::clamp(rumble01, 0.f, 1.f);
        const bool was = level_ > 0.001f;
        const bool now = rumble01 > 0.001f;
        if(std::fabs(level_ - rumble01) < 0.005f && wave_ == wave_id && was == now)
            return;
        level_ = rumble01;
        wave_ = wave_id;
        if(now && !timer_.isActive())
            timer_.start();
        else if(!now && timer_.isActive())
            timer_.stop();
        update();
    }

    QSize sizeHint() const override
    {
        return QSize(120, 44);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        const QPalette& pal = palette();
        p.fillRect(rect(), PluginTheme::TileFill(pal));
        p.setRenderHint(QPainter::Antialiasing, true);

        const qreal side = (qreal)height() - 8.0;
        const QRectF disc(6.0, 4.0, side, side);
        const QPointF mid = disc.center();
        const qreal rmax = side * 0.5;
        const bool on = level_ > 0.001f;
        const QColor accent = PluginTheme::Accent(pal);

        p.setPen(QPen(PluginTheme::Line(pal, 60, 70), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(disc.adjusted(0.5, 0.5, -0.5, -0.5));

        if(on)
        {
            const qreal pulse = 0.5 + 0.5 * std::sin(phase_);
            for(int i = 1; i <= 3; ++i)
            {
                const qreal t = (qreal)i / 3.0;
                const qreal rad = rmax * (0.2 + 0.75 * t * (0.5 + 0.5 * level_ * (0.6 + 0.4 * pulse)));
                p.setPen(QPen(PluginTheme::WithAlpha(accent, 60 + (int)(170 * level_ * (1.0 - t * 0.5))), 1.5));
                p.drawEllipse(mid, rad, rad);
            }
        }
        p.setPen(Qt::NoPen);
        p.setBrush(on ? accent : PluginTheme::Line(pal, 70, 80));
        p.drawEllipse(mid, rmax * 0.18, rmax * 0.18);

        p.setRenderHint(QPainter::Antialiasing, false);
        QString value = QStringLiteral("Off");
        if(on)
        {
            value = QStringLiteral("%1%").arg(qRound(level_ * 100.f));
            const char* name = AmbxWaveformLabel(wave_);
            if(name[0])
                value += QStringLiteral(" \u00b7 ") + QString::fromUtf8(name);
        }
        PaintAmbxMeterText(p, pal, QRectF(disc.right() + 8.0, 0, width() - disc.right() - 12.0, height()),
                           QStringLiteral("Rumble"), value, on);
    }

private:
    float level_ = 0.f;
    std::uint8_t wave_ = 0;
    double phase_ = 0.0;
    QTimer timer_;
};

/** A checkbox whose text shortens with "…" when there is no room for all of it. */
class ElidedCheckBox : public QCheckBox
{
public:
    explicit ElidedCheckBox(const QString& text, QWidget* parent = nullptr)
        : QCheckBox(parent)
        , full_(text)
    {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setText(full_);
    }

    QSize minimumSizeHint() const override
    {
        return QSize(60, QCheckBox::minimumSizeHint().height());
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QCheckBox::resizeEvent(event);
        QStyleOptionButton opt;
        initStyleOption(&opt);
        const int room = style()->subElementRect(QStyle::SE_CheckBoxContents, &opt, this).width();
        setText(fontMetrics().elidedText(full_, Qt::ElideRight, room));
    }

private:
    QString full_;
};

/** Left and right output of a two-sided device (kit fans, wrist rumbler): two bars and a caption. */
class AmbxSideMeter : public QWidget
{
public:
    explicit AmbxSideMeter(const QString& name, QWidget* parent = nullptr)
        : QWidget(parent)
        , name_(name)
    {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void clear()
    {
        setLevels(0.f, 0.f, QString());
    }

    /** @param note short plain text after the name ("explosion"), or empty */
    void setLevels(float left01, float right01, const QString& note)
    {
        left01 = std::clamp(left01, 0.f, 1.f);
        right01 = std::clamp(right01, 0.f, 1.f);
        if(std::fabs(left_ - left01) < 0.005f && std::fabs(right_ - right01) < 0.005f && note_ == note)
            return;
        left_ = left01;
        right_ = right01;
        note_ = note;
        update();
    }

    QSize sizeHint() const override
    {
        /* Three lines of text: the name, left, right. */
        return QSize(160, 3 * fontMetrics().height() + 14);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        const QPalette& pal = palette();
        p.fillRect(rect(), PluginTheme::TileFill(pal));
        const QColor accent = PluginTheme::Accent(pal);
        const QColor track = PluginTheme::Line(pal, 40, 50);
        const bool on = left_ > 0.004f || right_ > 0.004f;
        const QFontMetrics fm(font());

        const QRectF head(8.0, 4.0, width() - 16.0, fm.height());
        p.setPen(pal.color(QPalette::Text));
        p.drawText(head, Qt::AlignLeft | Qt::AlignVCenter, name_);
        p.setPen(PluginTheme::MutedText(pal));
        p.drawText(head, Qt::AlignRight | Qt::AlignVCenter,
                   on ? (note_.isEmpty() ? QStringLiteral("On") : note_) : QStringLiteral("Off"));

        const int label_w = fm.horizontalAdvance(QStringLiteral("Right")) + 8;
        const qreal bar_x = 8.0 + label_w;
        const qreal bar_w = std::max(10.0, width() - bar_x - 8.0 - fm.horizontalAdvance(QStringLiteral("100%")) - 6);
        const float levels[2] = {left_, right_};
        const char* sides[2] = {"Left", "Right"};
        for(int i = 0; i < 2; ++i)
        {
            const qreal y = head.bottom() + 4.0 + i * (fm.height() + 2.0);
            const QRectF lab(8.0, y, label_w, fm.height());
            p.setPen(PluginTheme::MutedText(pal));
            p.drawText(lab, Qt::AlignLeft | Qt::AlignVCenter, QString::fromLatin1(sides[i]));
            const QRectF bar(bar_x, y + fm.height() * 0.5 - 3.0, bar_w, 6.0);
            p.setPen(Qt::NoPen);
            p.setBrush(track);
            p.drawRoundedRect(bar, 3.0, 3.0);
            if(levels[i] > 0.004f)
            {
                p.setBrush(accent);
                p.drawRoundedRect(QRectF(bar.left(), bar.top(), bar.width() * levels[i], bar.height()), 3.0, 3.0);
            }
            p.setPen(levels[i] > 0.004f ? pal.color(QPalette::Text) : PluginTheme::MutedText(pal));
            p.drawText(QRectF(bar.right() + 6.0, y, width() - bar.right() - 14.0, fm.height()),
                       Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("%1%").arg(qRound(levels[i] * 100.f)));
        }
    }

private:
    QString name_;
    QString note_;
    float left_ = 0.f;
    float right_ = 0.f;
};


#endif
