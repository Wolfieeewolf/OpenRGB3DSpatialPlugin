// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GAMEWRAPPERCAPTUREWIDGETS_H
#define GAMEWRAPPERCAPTUREWIDGETS_H

#include "Game/GameLightingBridge.h"
#include "GameArtLookup.h"
#include "GameWrapperCapture.h"
#include "PluginTheme.h"

#include <QColor>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPaintEvent>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QPixmap>
#include <QResizeEvent>
#include <QSizePolicy>
#include <QStringList>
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
        auto* col = new QVBoxLayout(this);
        col->setContentsMargins(8, 8, 8, 8);
        col->setSpacing(6);
        art_ = new QLabel(this);
        art_->setAlignment(Qt::AlignCenter);
        art_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        art_->setMinimumWidth(0);
        art_->hide();
        col->addWidget(art_);

        auto* row = new QHBoxLayout();
        row->setSpacing(10);
        thumb_ = new QLabel(this);
        thumb_->setFixedSize(kThumb, kThumb);
        thumb_->setAlignment(Qt::AlignCenter);
        row->addWidget(thumb_, 0, Qt::AlignTop);
        auto* info = new QVBoxLayout();
        info->setSpacing(2);
        auto* top = new QHBoxLayout();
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
        {
            QPalette pal = detail_->palette();
            pal.setColor(QPalette::WindowText, PluginTheme::MutedText(pal));
            detail_->setPalette(pal);
        }
        info->addWidget(detail_);
        row->addLayout(info, 1);
        col->addLayout(row);
        setGame(QString(), QString(), false);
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

        system_->setText(system.isEmpty() ? QStringLiteral("No game") : system);
        live_->setText(live ? QStringLiteral("● Live") : QStringLiteral("● Waiting"));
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
            detail_->setText(system.isEmpty()
                                 ? QStringLiteral(
                                       "Start a game that uses amBX, Chroma, Lightsync, or LightFX; it shows here.")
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
        p.fillRect(rect(), QColor(22, 28, 36));
        const QString waiting = band_label_.isEmpty()
                                    ? QStringLiteral("amBX — waiting")
                                    : band_label_ + QStringLiteral(" — waiting");
        if(!active_)
        {
            p.setPen(QColor(90, 100, 110));
            p.drawText(rect(), Qt::AlignCenter, waiting);
            return;
        }

        static const int kSectorCell[8] = {1, 2, 5, 8, 7, 6, 3, 0}; /* N NE E SE S SW W NW */
        static const char* kSectorLabel[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
        const int label_h = 12;
        const qreal avail_h = (qreal)(height() - label_h - 4);
        const qreal rh = std::max<qreal>(16.0, avail_h);
        const qreal rw = std::min<qreal>((qreal)width() - 6.0, rh * 1.35);
        const QRectF outer(((qreal)width() - rw) * 0.5, 2.0, rw, rh);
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
            return lum > 280 ? QColor(20, 20, 20) : QColor(210, 220, 230);
        };

        for(int k = 0; k < 8; ++k)
        {
            /* Qt angles: 0 = 3 o'clock, counter-clockwise, 1/16 degree. */
            const qreal centre_deg = 90.0 - 45.0 * (qreal)k;
            p.setPen(QPen(QColor(40, 48, 56), 1.0));
            p.setBrush(cell_color(kSectorCell[k]));
            p.drawPie(outer, (int)std::lround((centre_deg - 22.5) * 16.0), 45 * 16);
        }

        const QRectF inner(mid.x() - rw * 0.17, mid.y() - rh * 0.17, rw * 0.34, rh * 0.34);
        p.setPen(QPen(QColor(40, 48, 56), 1.0));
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
        p.setPen(QColor(140, 155, 170));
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


#endif
