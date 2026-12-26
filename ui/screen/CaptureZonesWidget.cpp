// SPDX-License-Identifier: GPL-2.0-or-later

#include "CaptureZonesWidget.h"
#include "EffectDoubleSliderRow.h"
#include "EffectSliderPromote.h"
#include "ScreenMirrorCalibrationPattern.h"
#include "ScreenMirror_Internal.h"
#include "ui_CaptureZonesWidget.h"

#include <QContextMenuEvent>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

/** The picture with its zones drawn on top, to click, drag and resize. */
class CaptureAreaPreviewWidget : public QWidget
{
public:
    CaptureAreaPreviewWidget(ScreenMirror::MonitorSettings& settings, const std::string& plane_name,
                             std::function<void()> changed, QWidget* parent)
        : QWidget(parent)
        , settings_(settings)
        , zones_(settings.capture_zones)
        , plane_name_(plane_name)
        , changed_(std::move(changed))
    {
        setMinimumHeight(200);
        setMaximumHeight(300);
        setToolTip(tr("Click a zone to select it. Drag corners to resize, drag the zone to move.\n"
                      "Add: + button, Insert / +, or right-click \u2192 Add zone.\n"
                      "Remove: \u2212 button, Delete / Backspace, or right-click \u2192 Remove zone "
                      "(at least one zone must remain)."));
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);

        QTimer* const timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [this]() {
            const std::shared_ptr<CapturedFrame> frame = isVisible() ? LiveFrame() : nullptr;
            const std::uint64_t frame_id = frame ? frame->frame_id : 0;
            if(frame_id != shown_frame_id_)
            {
                shown_frame_id_ = frame_id;
                update();
            }
        });
        timer->start(kScreenPreviewTimerMs);
    }

    bool CanAddZone() const { return zones_.size() < kMaxCaptureZonesPerMonitor; }
    bool CanRemoveZone() const { return zones_.size() > 1; }

    void AddZone()
    {
        if(!CanAddZone())
        {
            return;
        }
        CaptureZone zone(0.4f, 0.6f, 0.4f, 0.6f);
        zone.name = "Zone " + std::to_string(zones_.size() + 1);
        zones_.push_back(zone);
        selected_ = (int)zones_.size() - 1;
        changed_();
        update();
    }

    /** The selected one, else the last. */
    void RemoveZone()
    {
        if(!CanRemoveZone())
        {
            return;
        }
        const int last = (int)zones_.size() - 1;
        zones_.erase(zones_.begin() + (HasSelection() ? selected_ : last));
        selected_ = std::min(selected_, last - 1);
        grip_ = Grip::None;
        dragging_ = false;
        changed_();
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const QRect picture = PictureRect();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(QColor(100, 100, 100), 2));
        painter.setBrush(QColor(30, 30, 30));
        painter.drawRect(picture);

        if(settings_.show_calibration_pattern)
        {
            painter.drawImage(picture, CalibrationImage());
        }
        else if(const std::shared_ptr<CapturedFrame> frame = LiveFrame())
        {
            painter.drawImage(picture, QImage(frame->data.data(), frame->width, frame->height, frame->width * 4,
                                              QImage::Format_RGBA8888));
            painter.setPen(QPen(QColor(255, 255, 0), 2, Qt::DashLine));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(PartOf(picture, settings_.black_bar_left_percent / 100.0f,
                                    1.0f - settings_.black_bar_right_percent / 100.0f,
                                    settings_.black_bar_bottom_percent / 100.0f,
                                    1.0f - settings_.black_bar_top_percent / 100.0f));
        }

        for(int i = 0; i < (int)zones_.size(); ++i)
        {
            if(!zones_[(size_t)i].enabled)
            {
                continue;
            }
            const bool selected = i == selected_;
            const QRect zone = ZoneRect(i);
            painter.setPen(QPen(selected ? QColor(0, 255, 200) : QColor(0, 200, 255), selected ? 3 : 2));
            painter.setBrush(selected ? QColor(0, 255, 200, 150) : QColor(0, 200, 255, 120));
            painter.drawRect(zone);
            if(!selected)
            {
                continue;
            }
            for(const Grip corner : kCorners)
            {
                const bool lit = grip_ == corner;
                painter.setPen(QPen(lit ? QColor(255, 255, 255) : QColor(0, 150, 200), 2));
                painter.setBrush(lit ? QColor(150, 255, 255) : QColor(100, 200, 255));
                painter.drawEllipse(CornerRect(zone, corner));
            }
        }
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if(event->button() != Qt::LeftButton)
        {
            return;
        }
        const QPoint pos = event->position().toPoint();
        grip_ = Grip::None;
        if(HasSelection())
        {
            grip_ = CornerAt(ZoneRect(selected_), pos);
        }
        if(grip_ == Grip::None)
        {
            selected_ = ZoneAt(pos);
            grip_ = selected_ >= 0 ? Grip::Move : Grip::None;
        }
        dragging_ = grip_ != Grip::None;
        if(dragging_)
        {
            drag_from_ = InPicture(pos);
            drag_zone_ = zones_[(size_t)selected_];
        }
        update();
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        const QPoint pos = event->position().toPoint();
        if(!dragging_)
        {
            const Grip over = HasSelection() ? CornerAt(ZoneRect(selected_), pos) : Grip::None;
            if(over != grip_)
            {
                grip_ = over;
                update();
            }
            return;
        }
        if(!HasSelection())
        {
            dragging_ = false;
            return;
        }

        constexpr float kMinSize = 0.01f;
        const QPointF at = InPicture(pos);
        const float du = (float)(at.x() - drag_from_.x());
        const float dv = (float)(at.y() - drag_from_.y());
        CaptureZone zone = drag_zone_;
        if(grip_ == Grip::Move)
        {
            const float move_u = std::clamp(du, -zone.u_min, 1.0f - zone.u_max);
            const float move_v = std::clamp(dv, -zone.v_min, 1.0f - zone.v_max);
            zone.u_min += move_u;
            zone.u_max += move_u;
            zone.v_min += move_v;
            zone.v_max += move_v;
        }
        else
        {
            if(grip_ == Grip::TopLeft || grip_ == Grip::BottomLeft)
            {
                zone.u_min = std::clamp(zone.u_min + du, 0.0f, std::max(0.0f, zone.u_max - kMinSize));
            }
            else
            {
                zone.u_max = std::clamp(zone.u_max + du, std::min(1.0f, zone.u_min + kMinSize), 1.0f);
            }
            if(grip_ == Grip::BottomLeft || grip_ == Grip::BottomRight)
            {
                zone.v_min = std::clamp(zone.v_min + dv, 0.0f, std::max(0.0f, zone.v_max - kMinSize));
            }
            else
            {
                zone.v_max = std::clamp(zone.v_max + dv, std::min(1.0f, zone.v_min + kMinSize), 1.0f);
            }
        }
        zones_[(size_t)selected_] = zone;
        changed_();
        update();
    }

    void mouseReleaseEvent(QMouseEvent*) override
    {
        dragging_ = false;
        grip_ = Grip::None;
        update();
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        switch(event->key())
        {
        case Qt::Key_Delete:
        case Qt::Key_Backspace:
            RemoveZone();
            return;
        case Qt::Key_Insert:
        case Qt::Key_Plus:
        case Qt::Key_Equal:
            AddZone();
            return;
        default:
            QWidget::keyPressEvent(event);
        }
    }

    /** Right-click, or the menu key. */
    void contextMenuEvent(QContextMenuEvent* event) override
    {
        const bool by_mouse = event->reason() == QContextMenuEvent::Mouse;
        if(by_mouse && ZoneAt(event->pos()) >= 0)
        {
            selected_ = ZoneAt(event->pos());
            update();
        }
        QMenu menu(this);
        QAction* const add = menu.addAction(tr("Add zone"));
        add->setEnabled(CanAddZone());
        QAction* const remove = menu.addAction(tr("Remove zone"));
        remove->setEnabled(CanRemoveZone() && HasSelection());
        QAction* const chosen = menu.exec(by_mouse ? event->globalPos() : mapToGlobal(PictureRect().center()));
        if(chosen == add)
        {
            AddZone();
        }
        else if(chosen == remove)
        {
            RemoveZone();
        }
    }

private:
    enum class Grip { None, TopLeft, TopRight, BottomRight, BottomLeft, Move };
    static constexpr Grip kCorners[] = {Grip::TopLeft, Grip::TopRight, Grip::BottomRight, Grip::BottomLeft};

    bool HasSelection() const { return selected_ >= 0 && selected_ < (int)zones_.size(); }

    /** What the display shows, when that is wanted. */
    std::shared_ptr<CapturedFrame> LiveFrame() const
    {
        const DisplayPlane3D* const plane = settings_.show_screen_preview && !settings_.show_calibration_pattern
            ? FindDisplayPlaneByName(plane_name_) : nullptr;
        return plane && !plane->GetCaptureSourceId().empty()
            ? ScreenCaptureManager::Instance().GetLatestFrame(plane->GetCaptureSourceId()) : nullptr;
    }

    static const QImage& CalibrationImage()
    {
        static std::vector<uint8_t> pixels;
        static QImage image;
        if(image.isNull())
        {
            ScreenMirrorFillCalibrationPatternBuffer(pixels);
            image = QImage(pixels.data(), kScreenMirrorCalibrationPatternW, kScreenMirrorCalibrationPatternH,
                           QImage::Format_RGBA8888);
        }
        return image;
    }

    /** The biggest rectangle of the display's shape that fits. */
    QRect PictureRect() const
    {
        const DisplayPlane3D* const plane = FindDisplayPlaneByName(plane_name_);
        const QSizeF shape = plane && plane->GetWidthMM() > 0.0f && plane->GetHeightMM() > 0.0f
            ? QSizeF(plane->GetWidthMM(), plane->GetHeightMM()) : QSizeF(16.0, 9.0);
        const QRect room = rect().adjusted(2, 2, -2, -2);
        QRect picture(QPoint(), shape.scaled(room.size(), Qt::KeepAspectRatio).toSize());
        picture.moveCenter(room.center());
        return picture;
    }

    static QRect PartOf(const QRect& picture, float u_min, float u_max, float v_min, float v_max)
    {
        const int left = picture.left() + (int)(picture.width() * u_min);
        const int top = picture.top() + (int)(picture.height() * (1.0f - v_max));
        return QRect(left, top, picture.left() + (int)(picture.width() * u_max) - left,
                     picture.top() + (int)(picture.height() * (1.0f - v_min)) - top);
    }

    QRect ZoneRect(int index) const
    {
        const CaptureZone& zone = zones_[(size_t)index];
        return PartOf(PictureRect(), zone.u_min, zone.u_max, zone.v_min, zone.v_max);
    }

    /** 0..1 in the picture, v up. */
    QPointF InPicture(const QPoint& pos) const
    {
        const QRect picture = PictureRect();
        return QPointF(std::clamp((double)(pos.x() - picture.left()) / std::max(1, picture.width()), 0.0, 1.0),
                       1.0 - std::clamp((double)(pos.y() - picture.top()) / std::max(1, picture.height()), 0.0, 1.0));
    }

    static QRect CornerRect(const QRect& zone, Grip corner)
    {
        constexpr int kSize = 10;
        const bool right = corner == Grip::TopRight || corner == Grip::BottomRight;
        const bool bottom = corner == Grip::BottomLeft || corner == Grip::BottomRight;
        return QRect(zone.left() + (right ? zone.width() : 0) - kSize / 2,
                     zone.top() + (bottom ? zone.height() : 0) - kSize / 2, kSize, kSize);
    }

    static Grip CornerAt(const QRect& zone, const QPoint& pos)
    {
        for(const Grip corner : kCorners)
        {
            if(CornerRect(zone, corner).contains(pos))
            {
                return corner;
            }
        }
        return Grip::None;
    }

    /** The one on top there, or -1. */
    int ZoneAt(const QPoint& pos) const
    {
        for(int i = (int)zones_.size() - 1; i >= 0; --i)
        {
            if(zones_[(size_t)i].enabled && ZoneRect(i).contains(pos))
            {
                return i;
            }
        }
        return -1;
    }

    ScreenMirror::MonitorSettings& settings_;
    std::vector<CaptureZone>& zones_;
    std::string plane_name_;
    std::function<void()> changed_;
    std::uint64_t shown_frame_id_ = 0;
    int selected_ = -1;
    bool dragging_ = false;
    Grip grip_ = Grip::None; /* held, or under the mouse */
    QPointF drag_from_;
    CaptureZone drag_zone_;
};

CaptureZonesWidget::CaptureZonesWidget(ScreenMirror::MonitorSettings& settings, const std::string& plane_name, QWidget* parent)
    : QWidget(parent)
    , ui(new Ui::CaptureZonesWidget)
{
    ui->setupUi(this);

    ui->propagationSpeedSlider->setValue((int)std::lround(settings.propagation_speed_mm_per_ms));
    propagation_row_ = PromoteSliderLabelToEffectRow(ui->propagationLayout, ui->propagationSpeedSlider,
                                                     ui->propagationSpeedLabel, QStringLiteral("%"));
    wave_time_row_ = new EffectDoubleSliderRow(ui->waveTimeRow);
    wave_time_row_->configure(0.0, 10.0, (double)settings.wave_time_to_edge_sec, 1, 0.1,
                              tr("Seconds for the wave to reach the farthest LED from the display's centre. "
                                 "0 = Off (instant mirror). Above 0, Alt. speed is cleared and hidden: the two are "
                                 "never combined."));
    wave_time_row_->setSuffix(QStringLiteral(" s"));
    ui->waveTimeLayout->addWidget(wave_time_row_, 1);
    AlignFormCaptions(ui->waveForm);
    connect(PropagationSpeedSlider(), &QSlider::valueChanged, this, &CaptureZonesWidget::valueChanged);
    connect(WaveTimeSpin(), &QDoubleSpinBox::valueChanged, this, [this]() {
        SyncWaveRows();
        emit valueChanged();
    });

    QVBoxLayout* const preview_layout = new QVBoxLayout(ui->previewHost);
    preview_layout->setContentsMargins(0, 0, 0, 0);
    preview_ = new CaptureAreaPreviewWidget(settings, plane_name, [this]() {
        SyncZoneButtons();
        emit valueChanged();
    }, ui->previewHost);
    preview_layout->addWidget(preview_);
    ui->addZoneButton->setAccessibleName(tr("Add capture zone"));
    ui->removeZoneButton->setAccessibleName(tr("Remove selected capture zone"));
    connect(ui->addZoneButton, &QPushButton::clicked, preview_, &CaptureAreaPreviewWidget::AddZone);
    connect(ui->removeZoneButton, &QPushButton::clicked, preview_, &CaptureAreaPreviewWidget::RemoveZone);

    Refresh();
}

CaptureZonesWidget::~CaptureZonesWidget()
{
    delete ui;
}

QSlider* CaptureZonesWidget::PropagationSpeedSlider() const { return propagation_row_->slider(); }
QDoubleSpinBox* CaptureZonesWidget::WaveTimeSpin() const { return wave_time_row_->spinBox(); }
QGroupBox* CaptureZonesWidget::WaveGroup() const { return ui->waveGroup; }
QGroupBox* CaptureZonesWidget::ZonesGroup() const { return ui->zonesGroup; }

void CaptureZonesWidget::Refresh()
{
    SyncWaveRows();
    SyncZoneButtons();
    preview_->update();
}

void CaptureZonesWidget::SyncZoneButtons()
{
    ui->addZoneButton->setEnabled(preview_->CanAddZone());
    ui->removeZoneButton->setEnabled(preview_->CanRemoveZone());
}

void CaptureZonesWidget::SyncWaveRows()
{
    const bool by_time = WaveTimeSpin()->value() > 0.0;
    if(by_time)
    {
        SyncEffectSliderValue(PropagationSpeedSlider(), 0);
    }
    ui->propagationCaption->setVisible(!by_time);
    ui->propagationRow->setVisible(!by_time);
}
