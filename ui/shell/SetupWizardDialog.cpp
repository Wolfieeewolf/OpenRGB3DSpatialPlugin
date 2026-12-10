// SPDX-License-Identifier: GPL-2.0-or-later

#include "SetupWizardDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFontMetricsF>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

/* One axis of "distance to a wall": which wall, and how far from it. */
class WallDistanceRow : public QWidget
{
public:
    WallDistanceRow(const QString& near_wall, const QString& far_wall, QWidget* parent)
        : QWidget(parent)
    {
        QHBoxLayout* row = new QHBoxLayout(this);
        row->setContentsMargins(0, 0, 0, 0);
        wall_ = new QComboBox(this);
        wall_->addItem(near_wall);
        wall_->addItem(far_wall);
        distance_ = new QDoubleSpinBox(this);
        distance_->setRange(0.0, 20000.0);
        distance_->setDecimals(0);
        distance_->setSingleStep(10.0);
        distance_->setSuffix(QObject::tr(" mm"));
        row->addWidget(new QLabel(QObject::tr("from"), this));
        row->addWidget(wall_);
        row->addWidget(distance_, 1);
    }

    /* Start on the nearer wall, as the plan says (one click switches). */
    void SetPosition(float pos_mm, float room_mm)
    {
        const bool far = pos_mm > room_mm * 0.5f;
        wall_->setCurrentIndex(far ? 1 : 0);
        distance_->setValue(far ? room_mm - pos_mm : pos_mm);
    }

    float Position(float room_mm) const
    {
        const float d = static_cast<float>(distance_->value());
        return wall_->currentIndex() == 1 ? room_mm - d : d;
    }

    template<typename F> void OnChange(QObject* ctx, F f)
    {
        QObject::connect(wall_, QOverload<int>::of(&QComboBox::currentIndexChanged), ctx, f);
        QObject::connect(distance_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), ctx, f);
    }

private:
    QComboBox*      wall_ = nullptr;
    QDoubleSpinBox* distance_ = nullptr;
};

std::vector<SetupWizardPoint> SetupWizardStripLeds(const SetupWizardStrip& strip, int led_count)
{
    std::vector<SetupWizardPoint> leds;
    if(led_count <= 0)
    {
        return leds;
    }
    leds.resize((size_t)led_count, SetupWizardPoint{strip.x_mm, strip.y_mm, strip.z_mm});
    SetupWizardPoint at{strip.x_mm, strip.y_mm, strip.z_mm};
    int first = 0;
    for(size_t k = 0; k < strip.runs.size() && first < led_count - 1; k++)
    {
        const SetupWizardStripRun& run = strip.runs[k];
        const int last = (k + 1 == strip.runs.size()) ? led_count - 1 : std::clamp(run.end_led, first, led_count - 1);
        SetupWizardPoint dir{0.0f, 0.0f, 0.0f};
        switch(run.direction)
        {
        case SetupWizardStripRun::RIGHT: dir.x = 1.0f;  break;
        case SetupWizardStripRun::LEFT:  dir.x = -1.0f; break;
        case SetupWizardStripRun::BACK:  dir.z = 1.0f;  break;
        case SetupWizardStripRun::FRONT: dir.z = -1.0f; break;
        case SetupWizardStripRun::UP:    dir.y = 1.0f;  break;
        default:                         dir.y = -1.0f; break;
        }
        const int steps = last - first;
        for(int i = first; i <= last && steps > 0; i++)
        {
            const float t = run.length_mm * (float)(i - first) / (float)steps;
            leds[(size_t)i] = {at.x + dir.x * t, at.y + dir.y * t, at.z + dir.z * t};
        }
        at = {at.x + dir.x * run.length_mm, at.y + dir.y * run.length_mm, at.z + dir.z * run.length_mm};
        first = last;
    }
    return leds;
}

/* Room drawing beside the wizard pages: the room from above and from the side, a 1 m grid,
   wall names and sizes, and everything entered so far. What the current page is about is drawn
   in the highlight colour, the rest muted. Theme palette only. */
class RoomSketch : public QWidget
{
public:
    explicit RoomSketch(QWidget* parent) : QWidget(parent)
    {
        setMinimumWidth(340);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    }

    void SetState(const SetupWizardState& state, int page)
    {
        state_ = state;
        page_ = page;
        update();
    }

protected:
    enum Page { ROOM = 0, SEAT, SCREENS, DEVICES, STRIPS };

    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QFont small = font();
        small.setPointSizeF(std::max(7.0, small.pointSizeF() * 0.85));
        p.setFont(small);
        const qreal line_h = QFontMetricsF(small).height();

        const QRectF all = QRectF(rect()).adjusted(4, 4, -4, -4);
        const float w = std::max(1.0f, state_.width_mm);
        const float d = std::max(1.0f, state_.depth_mm);
        const float h = std::max(1.0f, state_.height_mm);

        /* Split the height between the two views by how tall each drawing wants to be. */
        const qreal pad = line_h * 1.6;
        const qreal top_want = d / w;
        const qreal side_want = h / d;
        const qreal views_h = all.height() - 4 * pad - 2 * line_h;
        const qreal top_h = views_h * top_want / (top_want + side_want);
        const QRectF top_box(all.left() + pad, all.top() + line_h + pad, all.width() - 2 * pad, top_h);
        const QRectF side_box(all.left() + pad, top_box.bottom() + 2 * pad + line_h, all.width() - 2 * pad,
                              views_h - top_h);

        DrawTop(p, top_box, w, d, line_h);
        DrawSide(p, side_box, d, h, line_h);
    }

private:
    QColor Role(bool focus) const
    {
        return palette().color(focus ? QPalette::Highlight : QPalette::Text);
    }
    QColor Muted() const
    {
        QColor c = palette().color(QPalette::Text);
        c.setAlphaF(0.35f);
        return c;
    }

    static QRectF Fit(const QRectF& box, float a, float b)
    {
        const qreal s = std::min(box.width() / a, box.height() / b);
        return QRectF(box.center().x() - a * s / 2, box.center().y() - b * s / 2, a * s, b * s);
    }

    void Grid(QPainter& p, const QRectF& r, float a_mm, float b_mm) const
    {
        QPen pen(Muted(), 1, Qt::DotLine);
        p.setPen(pen);
        for(float m = 1000.0f; m < a_mm; m += 1000.0f)
        {
            const qreal x = r.left() + r.width() * m / a_mm;
            p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
        }
        for(float m = 1000.0f; m < b_mm; m += 1000.0f)
        {
            const qreal y = r.top() + r.height() * m / b_mm;
            p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
        }
    }

    void Walls(QPainter& p, const QRectF& r) const
    {
        p.setPen(QPen(Role(page_ == ROOM), page_ == ROOM ? 2.5 : 1.5));
        p.setBrush(palette().color(QPalette::Base));
        p.drawRect(r);
    }

    static QString Mm(float v) { return QObject::tr("%1 m").arg(v / 1000.0f, 0, 'f', 2); }

    void Caption(QPainter& p, const QRectF& r, qreal line_h, const QString& text) const
    {
        QFont bold = p.font();
        bold.setBold(true);
        p.save();
        p.setFont(bold);
        p.setPen(palette().color(QPalette::Text));
        p.drawText(QRectF(r.left() - 40, r.top() - 2 * line_h - 4, r.width() + 80, line_h), Qt::AlignLeft | Qt::AlignVCenter, text);
        p.restore();
    }

    void Seat(QPainter& p, const QPointF& c, const QPointF& look) const
    {
        const bool focus = page_ == SEAT;
        p.setPen(Qt::NoPen);
        p.setBrush(Role(focus));
        p.drawEllipse(c, 6, 6);
        p.setPen(QPen(Role(focus), 2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(c, c + look * 14);
        p.setPen(palette().color(QPalette::Text));
        p.drawText(c + QPointF(9, 12), QObject::tr("You"));
    }

    void DrawTop(QPainter& p, const QRectF& box, float w, float d, qreal line_h) const
    {
        const QRectF r = Fit(box, w, d);
        const qreal s = r.width() / w;
        auto at = [&](float x, float z) { return QPointF(r.left() + x * s, r.top() + z * s); };
        Caption(p, QRectF(r.left(), r.top() - line_h, r.width(), line_h), line_h, QObject::tr("From above"));

        Walls(p, r);
        Grid(p, r, w, d);
        const QPalette pal = palette();
        p.setPen(pal.color(QPalette::Text));
        p.drawText(QRectF(r.left(), r.top() - line_h - 2, r.width(), line_h), Qt::AlignCenter,
                   QObject::tr("Front wall · %1").arg(Mm(w)));
        p.drawText(QRectF(r.left(), r.bottom() + 2, r.width(), line_h), Qt::AlignCenter, QObject::tr("Back wall"));
        p.save();
        p.translate(r.left() - 3, r.center().y());
        p.rotate(-90);
        p.drawText(QRectF(-r.height() / 2, -line_h, r.height(), line_h), Qt::AlignCenter,
                   QObject::tr("Left · %1").arg(Mm(d)));
        p.restore();
        p.save();
        p.translate(r.right() + 3, r.center().y());
        p.rotate(90);
        p.drawText(QRectF(-r.height() / 2, -line_h, r.height(), line_h), Qt::AlignCenter, QObject::tr("Right"));
        p.restore();
        p.setPen(Qt::NoPen);
        p.setBrush(Role(page_ == ROOM));
        p.drawEllipse(r.topLeft(), 4, 4);
        p.setPen(pal.color(QPalette::Text));
        p.drawText(r.topLeft() + QPointF(6, line_h), QStringLiteral("0,0,0"));

        int number = 1;
        for(const SetupWizardScreen& screen : state_.screens)
        {
            if(!screen.use)
            {
                number++;
                continue;
            }
            const float yaw = screen.yaw_deg * 3.14159265f / 180.0f;
            const float hx = std::cos(yaw) * screen.width_mm * 0.5f;
            const float hz = -std::sin(yaw) * screen.width_mm * 0.5f;
            p.setPen(QPen(Role(page_ == SCREENS), 5, Qt::SolidLine, Qt::FlatCap));
            p.drawLine(at(screen.x_mm - hx, screen.z_mm - hz), at(screen.x_mm + hx, screen.z_mm + hz));
            p.setPen(pal.color(QPalette::Text));
            /* Number on the side away from the seat's view, just behind the screen. */
            const QPointF c = at(screen.x_mm, screen.z_mm);
            const QPointF back(-std::sin(yaw) * (line_h * 0.6 + 4), -std::cos(yaw) * (line_h * 0.6 + 4));
            p.drawText(QRectF(c.x() + back.x() - 8, c.y() + back.y() - line_h / 2, 16, line_h), Qt::AlignCenter,
                       QString::number(number++));
        }

        p.setPen(QPen(Role(page_ == DEVICES), 1.5));
        p.setBrush(pal.color(QPalette::Button));
        for(const SetupWizardDevice& device : state_.devices)
        {
            if(!device.use)
            {
                continue;
            }
            const QPointF c = at(device.x_mm, device.z_mm);
            const qreal half = std::max<qreal>(4.0, device.shape == SetupWizardDevice::GRID ? device.width_mm * s * 0.5 : 4.0);
            p.drawRect(QRectF(c.x() - half, c.y() - 4, half * 2, 8));
        }
        DrawStrips(p, [&](const SetupWizardPoint& led) { return at(led.x, led.z); });

        Seat(p, at(state_.seat_x_mm, state_.seat_z_mm), QPointF(0, -1));
    }

    /* Looking from the right wall: the front wall on the left, floor at the bottom. */
    void DrawSide(QPainter& p, const QRectF& box, float d, float h, qreal line_h) const
    {
        const QRectF r = Fit(box, d, h);
        const qreal s = r.width() / d;
        auto at = [&](float z, float y) { return QPointF(r.left() + z * s, r.bottom() - y * s); };
        Caption(p, QRectF(r.left(), r.top() - line_h, r.width(), line_h), line_h, QObject::tr("From the side"));

        Walls(p, r);
        Grid(p, r, d, h);
        const QPalette pal = palette();
        p.setPen(pal.color(QPalette::Text));
        p.drawText(QRectF(r.left(), r.top() - line_h - 2, r.width(), line_h), Qt::AlignCenter,
                   QObject::tr("Ceiling · %1 up").arg(Mm(h)));
        p.drawText(QRectF(r.left(), r.bottom() + 2, r.width(), line_h), Qt::AlignCenter, QObject::tr("Floor"));
        p.save();
        p.translate(r.left() - 3, r.center().y());
        p.rotate(-90);
        p.drawText(QRectF(-r.height() / 2, -line_h, r.height(), line_h), Qt::AlignCenter, QObject::tr("Front"));
        p.restore();
        p.save();
        p.translate(r.right() + 3, r.center().y());
        p.rotate(90);
        p.drawText(QRectF(-r.height() / 2, -line_h, r.height(), line_h), Qt::AlignCenter, QObject::tr("Back"));
        p.restore();

        for(const SetupWizardScreen& screen : state_.screens)
        {
            if(!screen.use)
            {
                continue;
            }
            const float half = screen.height_mm * 0.5f;
            p.setPen(QPen(Role(page_ == SCREENS), 5, Qt::SolidLine, Qt::FlatCap));
            p.drawLine(at(screen.z_mm, screen.y_mm - half), at(screen.z_mm, screen.y_mm + half));
        }
        p.setPen(QPen(Role(page_ == DEVICES), 1.5));
        p.setBrush(pal.color(QPalette::Button));
        for(const SetupWizardDevice& device : state_.devices)
        {
            if(device.use)
            {
                p.drawRect(QRectF(at(device.z_mm, device.y_mm) - QPointF(4, 4), QSizeF(8, 8)));
            }
        }
        DrawStrips(p, [&](const SetupWizardPoint& led) { return at(led.z, led.y); });

        /* Head height: a dashed line from the floor shows how high you sit. */
        const QPointF head = at(state_.seat_z_mm, state_.seat_y_mm);
        p.setPen(QPen(Muted(), 1, Qt::DashLine));
        p.drawLine(head, at(state_.seat_z_mm, 0.0f));
        Seat(p, head, QPointF(-1, 0));
    }

    template<typename F> void DrawStrips(QPainter& p, F project) const
    {
        for(const SetupWizardStrip& strip : state_.strips)
        {
            if(strip.zone < 0 || strip.zone >= (int)state_.zones.size())
            {
                continue;
            }
            const std::vector<SetupWizardPoint> leds = SetupWizardStripLeds(strip, state_.zones[strip.zone].led_count);
            QPolygonF line;
            for(const SetupWizardPoint& led : leds)
            {
                line << project(led);
            }
            p.setPen(QPen(Role(page_ == STRIPS), 2.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(line);
            if(!line.isEmpty())
            {
                p.setPen(Qt::NoPen);
                p.setBrush(Role(page_ == STRIPS));
                p.drawEllipse(line.first(), 4, 4);
            }
        }
    }

    SetupWizardState state_;
    int              page_ = 0;
};


/* One strip on the Strips page: which zone, where its first LED is, and its straight runs.
   Bends are found by lighting one LED and stepping it to the corner. */
class StripEditor : public QGroupBox
{
public:
    StripEditor(SetupWizardDialog* dialog, const SetupWizardStrip& strip, QWidget* parent)
        : QGroupBox(parent), dialog_(dialog), runs_(strip.runs)
    {
        QFormLayout* form = new QFormLayout(this);

        QHBoxLayout* top = new QHBoxLayout();
        zone_ = new QComboBox(this);
        for(const SetupWizardZone& z : dialog_->Zones())
        {
            zone_->addItem(QObject::tr("%1 (%2 LEDs)").arg(QString::fromStdString(z.name)).arg(z.led_count));
        }
        zone_->setCurrentIndex(std::max(0, strip.zone));
        identify_ = new QPushButton(QObject::tr("Identify"), this);
        identify_->setCheckable(true);
        remove_ = new QPushButton(QObject::tr("Remove"), this);
        top->addWidget(zone_, 1);
        top->addWidget(identify_);
        top->addWidget(remove_);
        form->addRow(QObject::tr("Strip:"), top);

        name_ = new QLineEdit(QString::fromStdString(strip.name), this);
        form->addRow(QObject::tr("Name:"), name_);

        side_ = new WallDistanceRow(QObject::tr("left wall"), QObject::tr("right wall"), this);
        depth_ = new WallDistanceRow(QObject::tr("front wall"), QObject::tr("back wall"), this);
        up_ = new WallDistanceRow(QObject::tr("floor"), QObject::tr("ceiling"), this);
        side_->SetPosition(strip.x_mm, dialog_->RoomWidth());
        depth_->SetPosition(strip.z_mm, dialog_->RoomDepth());
        up_->SetPosition(strip.y_mm, dialog_->RoomHeight());
        form->addRow(new QLabel(QObject::tr("First LED (Identify shows it: the red end):"), this));
        form->addRow(QObject::tr("Side to side:"), side_);
        form->addRow(QObject::tr("Front to back:"), depth_);
        form->addRow(QObject::tr("Height:"), up_);

        QLabel* finder_help = new QLabel(QObject::tr("Bends: light one LED, step it to the LED at the bend, then press "
                                                     "Corner here. Repeat for each bend."), this);
        finder_help->setWordWrap(true);
        form->addRow(finder_help);
        QHBoxLayout* finder = new QHBoxLayout();
        finder_show_ = new QPushButton(QObject::tr("Light this LED"), this);
        finder_show_->setCheckable(true);
        led_ = new QSpinBox(this);
        finder->addWidget(finder_show_);
        for(int step : {-10, -1})
        {
            QPushButton* b = new QPushButton(QString::number(step), this);
            QObject::connect(b, &QPushButton::clicked, this, [this, step]() { led_->setValue(led_->value() + step); });
            finder->addWidget(b);
        }
        finder->addWidget(led_);
        for(int step : {1, 10})
        {
            QPushButton* b = new QPushButton(QStringLiteral("+") + QString::number(step), this);
            QObject::connect(b, &QPushButton::clicked, this, [this, step]() { led_->setValue(led_->value() + step); });
            finder->addWidget(b);
        }
        corner_ = new QPushButton(QObject::tr("Corner here"), this);
        finder->addWidget(corner_);
        finder->addStretch(1);
        form->addRow(finder);

        runs_layout_ = new QVBoxLayout();
        form->addRow(runs_layout_);

        if(runs_.empty())
        {
            ResetRuns();
        }
        UpdateLedRange();
        RebuildRuns();

        QObject::connect(zone_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
            identify_->setChecked(false);
            finder_show_->setChecked(false);
            ResetRuns();
            UpdateLedRange();
            RebuildRuns();
            dialog_->UpdateSketch();
        });
        QObject::connect(identify_, &QPushButton::toggled, this, [this](bool on) {
            dialog_->Light(identify_, on, Ctrl(), Zone(), -1);
        });
        auto show_led = [this]() {
            if(finder_show_->isChecked())
            {
                dialog_->Light(finder_show_, true, Ctrl(), Zone(), led_->value());
            }
        };
        QObject::connect(finder_show_, &QPushButton::toggled, this, [this, show_led](bool on) {
            if(on)
            {
                show_led();
            }
            else
            {
                dialog_->Light(finder_show_, false, -1, -1, -1);
            }
        });
        QObject::connect(led_, QOverload<int>::of(&QSpinBox::valueChanged), this, show_led);
        QObject::connect(corner_, &QPushButton::clicked, this, [this]() { AddCorner(led_->value()); });
        for(WallDistanceRow* row : {side_, depth_, up_})
        {
            row->OnChange(this, [this]() { dialog_->UpdateSketch(); });
        }
    }

    QPushButton* RemoveButton() const { return remove_; }

    SetupWizardStrip Strip() const
    {
        SetupWizardStrip strip;
        strip.zone = zone_->currentIndex();
        strip.name = name_->text().trimmed().toStdString();
        strip.x_mm = side_->Position(dialog_->RoomWidth());
        strip.z_mm = depth_->Position(dialog_->RoomDepth());
        strip.y_mm = up_->Position(dialog_->RoomHeight());
        strip.runs = runs_;
        for(size_t k = 0; k < run_ui_.size() && k < strip.runs.size(); k++)
        {
            strip.runs[k].direction = run_ui_[k].direction->currentIndex();
            strip.runs[k].length_mm = (float)run_ui_[k].length->value();
        }
        if(!strip.runs.empty())
        {
            strip.runs.back().end_led = LedCount() - 1;
        }
        return strip;
    }

private:
    struct RunUi
    {
        QComboBox*      direction = nullptr;
        QDoubleSpinBox* length = nullptr;
    };

    int Ctrl() const
    {
        const int i = zone_->currentIndex();
        return (i >= 0 && i < (int)dialog_->Zones().size()) ? dialog_->Zones()[i].ctrl_idx : -1;
    }
    int Zone() const
    {
        const int i = zone_->currentIndex();
        return (i >= 0 && i < (int)dialog_->Zones().size()) ? dialog_->Zones()[i].zone_idx : -1;
    }
    int LedCount() const
    {
        const int i = zone_->currentIndex();
        return (i >= 0 && i < (int)dialog_->Zones().size()) ? dialog_->Zones()[i].led_count : 0;
    }

    void ResetRuns()
    {
        runs_.assign(1, SetupWizardStripRun());
        runs_[0].end_led = std::max(0, LedCount() - 1);
        const int i = zone_->currentIndex();
        if(i >= 0 && i < (int)dialog_->Zones().size())
        {
            name_->setText(QString::fromStdString(dialog_->Zones()[i].name));
        }
    }

    void UpdateLedRange()
    {
        led_->setRange(0, std::max(0, LedCount() - 1));
    }

    /* Keep what was typed before the rows are rebuilt. */
    void SyncRuns()
    {
        for(size_t k = 0; k < run_ui_.size() && k < runs_.size(); k++)
        {
            runs_[k].direction = run_ui_[k].direction->currentIndex();
            runs_[k].length_mm = (float)run_ui_[k].length->value();
        }
    }

    SetupWizardPoint RunStart(size_t run) const
    {
        const SetupWizardStrip strip = Strip();
        SetupWizardPoint at{strip.x_mm, strip.y_mm, strip.z_mm};
        for(size_t k = 0; k < run && k < strip.runs.size(); k++)
        {
            const float l = strip.runs[k].length_mm;
            switch(strip.runs[k].direction)
            {
            case SetupWizardStripRun::RIGHT: at.x += l; break;
            case SetupWizardStripRun::LEFT:  at.x -= l; break;
            case SetupWizardStripRun::BACK:  at.z += l; break;
            case SetupWizardStripRun::FRONT: at.z -= l; break;
            case SetupWizardStripRun::UP:    at.y += l; break;
            default:                         at.y -= l; break;
            }
        }
        return at;
    }

    void AddCorner(int led)
    {
        SyncRuns();
        int first = 0;
        for(size_t k = 0; k < runs_.size(); k++)
        {
            const int last = (k + 1 == runs_.size()) ? LedCount() - 1 : runs_[k].end_led;
            if(led > first && led < last)
            {
                SetupWizardStripRun next = runs_[k];
                next.end_led = last;
                runs_[k].end_led = led;
                runs_.insert(runs_.begin() + (long)k + 1, next);
                RebuildRuns();
                dialog_->UpdateSketch();
                return;
            }
            first = last;
        }
    }

    void RebuildRuns()
    {
        while(QLayoutItem* item = runs_layout_->takeAt(0))
        {
            if(item->widget())
            {
                item->widget()->deleteLater();
            }
            delete item;
        }
        run_ui_.clear();
        int first = 0;
        for(size_t k = 0; k < runs_.size(); k++)
        {
            const int last = (k + 1 == runs_.size()) ? LedCount() - 1 : runs_[k].end_led;
            QWidget* row = new QWidget(this);
            QHBoxLayout* h = new QHBoxLayout(row);
            h->setContentsMargins(0, 0, 0, 0);
            h->addWidget(new QLabel(QObject::tr("Run %1: LEDs %2 to %3, goes").arg(k + 1).arg(first).arg(last), row));
            RunUi ui;
            ui.direction = new QComboBox(row);
            ui.direction->addItems({QObject::tr("towards the right wall"), QObject::tr("towards the left wall"),
                                    QObject::tr("towards the back wall"), QObject::tr("towards the front wall"),
                                    QObject::tr("up"), QObject::tr("down")});
            ui.direction->setCurrentIndex(runs_[k].direction);
            ui.length = new QDoubleSpinBox(row);
            ui.length->setRange(0.0, 20000.0);
            ui.length->setDecimals(0);
            ui.length->setSingleStep(10.0);
            ui.length->setSuffix(QObject::tr(" mm"));
            ui.length->setValue(runs_[k].length_mm);
            QPushButton* to_wall = new QPushButton(QObject::tr("To the wall"), row);
            to_wall->setToolTip(QObject::tr("Length from where this run starts to the wall it is heading for"));
            h->addWidget(ui.direction);
            h->addWidget(ui.length);
            h->addWidget(to_wall);
            if(k > 0)
            {
                QPushButton* merge = new QPushButton(QObject::tr("No bend here"), row);
                merge->setToolTip(QObject::tr("Join this run to the one before"));
                QObject::connect(merge, &QPushButton::clicked, this, [this, k]() {
                    SyncRuns();
                    runs_[k - 1].end_led = runs_[k].end_led;
                    runs_[k - 1].length_mm += runs_[k].length_mm;
                    runs_.erase(runs_.begin() + (long)k);
                    RebuildRuns();
                    dialog_->UpdateSketch();
                });
                h->addWidget(merge);
            }
            h->addStretch(1);
            QObject::connect(to_wall, &QPushButton::clicked, this, [this, k]() {
                SyncRuns();
                const SetupWizardPoint at = RunStart(k);
                float length = 0.0f;
                switch(run_ui_[k].direction->currentIndex())
                {
                case SetupWizardStripRun::RIGHT: length = dialog_->RoomWidth() - at.x;  break;
                case SetupWizardStripRun::LEFT:  length = at.x;                          break;
                case SetupWizardStripRun::BACK:  length = dialog_->RoomDepth() - at.z;   break;
                case SetupWizardStripRun::FRONT: length = at.z;                          break;
                case SetupWizardStripRun::UP:    length = dialog_->RoomHeight() - at.y;  break;
                default:                         length = at.y;                          break;
                }
                run_ui_[k].length->setValue(std::max(0.0f, length));
            });
            QObject::connect(ui.direction, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                             [this]() { dialog_->UpdateSketch(); });
            QObject::connect(ui.length, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                             [this]() { dialog_->UpdateSketch(); });
            run_ui_.push_back(ui);
            runs_layout_->addWidget(row);
            first = last;
        }
    }

    SetupWizardDialog*               dialog_;
    std::vector<SetupWizardStripRun> runs_;
    std::vector<RunUi>               run_ui_;
    QComboBox*       zone_ = nullptr;
    QLineEdit*       name_ = nullptr;
    QPushButton*     identify_ = nullptr;
    QPushButton*     remove_ = nullptr;
    WallDistanceRow* side_ = nullptr;
    WallDistanceRow* depth_ = nullptr;
    WallDistanceRow* up_ = nullptr;
    QPushButton*     finder_show_ = nullptr;
    QSpinBox*        led_ = nullptr;
    QPushButton*     corner_ = nullptr;
    QVBoxLayout*     runs_layout_ = nullptr;
};

namespace
{
QDoubleSpinBox* MmSpin(QWidget* parent, double value)
{
    QDoubleSpinBox* spin = new QDoubleSpinBox(parent);
    spin->setRange(100.0, 20000.0);
    spin->setDecimals(0);
    spin->setSingleStep(10.0);
    spin->setSuffix(QObject::tr(" mm"));
    spin->setValue(value);
    return spin;
}

QLabel* Wrapped(const QString& text, QWidget* parent)
{
    QLabel* label = new QLabel(text, parent);
    label->setWordWrap(true);
    return label;
}
}

SetupWizardDialog::SetupWizardDialog(const SetupWizardState& start,
                                     std::function<void(QComboBox*, const std::string&)> fill_capture,
                                     std::function<std::string(const QComboBox*)> capture_id_of,
                                     std::function<std::string(const QComboBox*)> capture_label_of,
                                     QWidget* parent)
    : QDialog(parent)
    , state_(start)
    , fill_capture_(std::move(fill_capture))
    , capture_id_of_(std::move(capture_id_of))
    , capture_label_of_(std::move(capture_label_of))
{
    setWindowTitle(tr("Setup wizard"));
    resize(1080, 700);

    QVBoxLayout* outer = new QVBoxLayout(this);
    QHBoxLayout* body = new QHBoxLayout();
    outer->addLayout(body, 1);

    steps_ = new QListWidget(this);
    steps_->addItems({tr("1. Room"), tr("2. Where you sit"), tr("3. Screens"), tr("4. Devices"), tr("5. Strips"), tr("6. Finish")});
    steps_->setSelectionMode(QAbstractItemView::NoSelection);
    steps_->setFocusPolicy(Qt::NoFocus);
    steps_->setFixedWidth(160);
    body->addWidget(steps_);

    pages_ = new QStackedWidget(this);
    pages_->addWidget(BuildRoomPage());
    pages_->addWidget(BuildSeatPage());
    pages_->addWidget(BuildScreensPage());
    pages_->addWidget(BuildDevicesPage());
    pages_->addWidget(BuildStripsPage());
    pages_->addWidget(BuildFinishPage());
    if(state_.devices_only)
    {
        setWindowTitle(tr("Add with wizard"));
        first_page_ = 3;
        steps_->item(4)->setHidden(true);
        for(int i = 0; i < first_page_; i++)
        {
            steps_->item(i)->setHidden(true);
        }
    }
    body->addWidget(pages_, 1);

    sketch_ = new RoomSketch(this);
    body->addWidget(sketch_);

    QDialogButtonBox* buttons = new QDialogButtonBox(this);
    back_ = buttons->addButton(tr("Back"), QDialogButtonBox::ActionRole);
    next_ = buttons->addButton(tr("Next"), QDialogButtonBox::ActionRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    outer->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    /* Steps hidden in "Add with wizard" are skipped. */
    auto step = [this](int dir) {
        int page = pages_->currentIndex() + dir;
        while(page > first_page_ && page < pages_->count() - 1 && steps_->item(page)->isHidden())
        {
            page += dir;
        }
        GoTo(page);
    };
    connect(back_, &QPushButton::clicked, this, [step]() { step(-1); });
    connect(next_, &QPushButton::clicked, this, [this, step]() {
        if(pages_->currentIndex() == pages_->count() - 1)
        {
            accept();
            return;
        }
        step(1);
    });

    GoTo(first_page_);
}

void SetupWizardDialog::done(int result)
{
    light_owner_ = nullptr;
    if(light_)
    {
        light_(-1, -1, -1);
    }
    QDialog::done(result);
}

void SetupWizardDialog::Light(QPushButton* owner, bool on, int ctrl, int zone, int led)
{
    if(on)
    {
        if(light_owner_ && light_owner_ != owner)
        {
            QSignalBlocker block(light_owner_);
            light_owner_->setChecked(false);
        }
        light_owner_ = owner;
        if(light_)
        {
            light_(ctrl, zone, led);
        }
    }
    else if(owner == light_owner_)
    {
        light_owner_ = nullptr;
        if(light_)
        {
            light_(-1, -1, -1);
        }
    }
}

float SetupWizardDialog::RoomWidth() const  { return room_w_ ? (float)room_w_->value() : state_.width_mm; }
float SetupWizardDialog::RoomDepth() const  { return room_d_ ? (float)room_d_->value() : state_.depth_mm; }
float SetupWizardDialog::RoomHeight() const { return room_h_ ? (float)room_h_->value() : state_.height_mm; }

QWidget* SetupWizardDialog::BuildRoomPage()
{
    QWidget* page = new QWidget(this);
    QVBoxLayout* v = new QVBoxLayout(page);
    v->addWidget(Wrapped(tr("Measure the room wall to wall along the floor. The front wall is the one you face when "
                            "you sit at your screen; the corner where it meets the left wall, on the floor, is 0,0,0. "
                            "A laser measure makes this easy."), page));
    v->addWidget(Wrapped(tr("This sets up room \"%1\". Nothing changes until you press Finish.")
                             .arg(QString::fromStdString(state_.room_name)), page));
    QFormLayout* form = new QFormLayout();
    room_w_ = MmSpin(page, state_.width_mm);
    room_d_ = MmSpin(page, state_.depth_mm);
    room_h_ = MmSpin(page, state_.height_mm);
    form->addRow(tr("Left wall to right wall:"), room_w_);
    form->addRow(tr("Front wall to back wall:"), room_d_);
    form->addRow(tr("Floor to ceiling:"), room_h_);
    v->addLayout(form);
    v->addStretch(1);
    for(QDoubleSpinBox* spin : {room_w_, room_d_, room_h_})
    {
        connect(spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this]() { UpdateSketch(); });
    }
    return page;
}

QWidget* SetupWizardDialog::BuildSeatPage()
{
    QWidget* page = new QWidget(this);
    QVBoxLayout* v = new QVBoxLayout(page);
    v->addWidget(Wrapped(tr("Sit the way you normally do. Measure to the middle of your head (between your eyes), "
                            "from whichever wall is easiest to reach on each line."), page));
    QFormLayout* form = new QFormLayout();
    seat_side_ = new WallDistanceRow(tr("left wall"), tr("right wall"), page);
    seat_depth_ = new WallDistanceRow(tr("front wall"), tr("back wall"), page);
    seat_height_ = new WallDistanceRow(tr("floor"), tr("ceiling"), page);
    seat_side_->SetPosition(state_.seat_x_mm, state_.width_mm);
    seat_depth_->SetPosition(state_.seat_z_mm, state_.depth_mm);
    seat_height_->SetPosition(state_.seat_y_mm, state_.height_mm);
    form->addRow(tr("Side to side:"), seat_side_);
    form->addRow(tr("Front to back:"), seat_depth_);
    form->addRow(tr("Height:"), seat_height_);
    v->addLayout(form);
    v->addStretch(1);
    for(WallDistanceRow* row : {seat_side_, seat_depth_, seat_height_})
    {
        row->OnChange(this, [this]() { UpdateSketch(); });
    }
    return page;
}

QWidget* SetupWizardDialog::BuildScreensPage()
{
    QScrollArea* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    QWidget* page = new QWidget(scroll);
    QVBoxLayout* v = new QVBoxLayout(page);
    v->addWidget(Wrapped(tr("Each screen becomes a display plane for Screen Mirror (Ambilight). The size comes from "
                            "the monitor itself; check it against the picture area. Measure to the middle of the "
                            "screen."), page));
    for(const SetupWizardScreen& screen : state_.screens)
    {
        ScreenUi ui;
        ui.name = screen.name;
        ui.keep_yaw = screen.yaw_deg;
        QGroupBox* box = new QGroupBox(QString::fromStdString(screen.name), page);
        QFormLayout* form = new QFormLayout(box);
        ui.use = new QCheckBox(tr("Add this screen"), box);
        ui.use->setChecked(screen.use);
        form->addRow(ui.use);
        ui.capture = new QComboBox(box);
        if(fill_capture_)
        {
            fill_capture_(ui.capture, screen.capture_id);
        }
        form->addRow(tr("Capture:"), ui.capture);
        QHBoxLayout* size = new QHBoxLayout();
        ui.width = MmSpin(box, screen.width_mm);
        ui.height = MmSpin(box, screen.height_mm);
        size->addWidget(ui.width);
        size->addWidget(new QLabel(QStringLiteral("×"), box));
        size->addWidget(ui.height);
        form->addRow(tr("Picture size:"), size);
        ui.side = new WallDistanceRow(tr("left wall"), tr("right wall"), box);
        ui.depth = new WallDistanceRow(tr("front wall"), tr("back wall"), box);
        ui.up = new WallDistanceRow(tr("floor"), tr("ceiling"), box);
        ui.side->SetPosition(screen.x_mm, state_.width_mm);
        ui.depth->SetPosition(screen.z_mm, state_.depth_mm);
        ui.up->SetPosition(screen.y_mm, state_.height_mm);
        form->addRow(tr("Side to side:"), ui.side);
        form->addRow(tr("Front to back:"), ui.depth);
        form->addRow(tr("Height:"), ui.up);
        ui.face_seat = new QCheckBox(tr("Turn it to face where you sit"), box);
        ui.face_seat->setChecked(true);
        form->addRow(ui.face_seat);
        v->addWidget(box);

        auto changed = [this]() { UpdateSketch(); };
        connect(ui.use, &QCheckBox::toggled, this, changed);
        connect(ui.face_seat, &QCheckBox::toggled, this, changed);
        connect(ui.width, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, changed);
        for(WallDistanceRow* row : {ui.side, ui.depth, ui.up})
        {
            row->OnChange(this, changed);
        }
        screen_ui_.push_back(ui);
    }
    if(state_.screens.empty())
    {
        v->addWidget(Wrapped(tr("No screens found."), page));
    }
    v->addStretch(1);
    scroll->setWidget(page);
    return scroll;
}

QWidget* SetupWizardDialog::BuildDevicesPage()
{
    QScrollArea* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    QWidget* page = new QWidget(scroll);
    QVBoxLayout* v = new QVBoxLayout(page);
    v->addWidget(Wrapped(tr("Tick the devices to place. Identify lights one device with a slow rainbow from its "
                            "first LED to its last, everything else dark, so you know which one you are measuring. "
                            "Measure to the middle of the device. Strips that bend round corners come in a later "
                            "step; for now place them by hand or with the Custom Controller creator."), page));
    for(size_t i = 0; i < state_.devices.size(); i++)
    {
        const SetupWizardDevice& device = state_.devices[i];
        DeviceUi ui;
        QString title = tr("%1 (%2 LEDs)").arg(QString::fromStdString(device.name)).arg(device.led_count);
        if(device.placed)
        {
            title += QStringLiteral(" - ") + tr("already in the scene, moved");
        }
        QGroupBox* box = new QGroupBox(title, page);
        QFormLayout* form = new QFormLayout(box);
        QHBoxLayout* top = new QHBoxLayout();
        ui.use = new QCheckBox(tr("Place this device"), box);
        ui.use->setChecked(device.use);
        ui.identify = new QPushButton(tr("Identify"), box);
        ui.identify->setCheckable(true);
        ui.identify->setEnabled(static_cast<bool>(light_));
        top->addWidget(ui.use, 1);
        top->addWidget(ui.identify);
        form->addRow(top);

        ui.shape = new QComboBox(box);
        ui.shape->addItem(tr("Point (all LEDs in one spot: mouse, bulb, small light)"));
        if(device.matrix_cols > 0)
        {
            ui.shape->addItem(tr("Grid (%1 x %2, keyboard or panel)").arg(device.matrix_cols).arg(device.matrix_rows));
        }
        ui.shape->setCurrentIndex(std::min(device.shape, ui.shape->count() - 1));
        form->addRow(tr("Shape:"), ui.shape);

        ui.grid_size = new QWidget(box);
        QHBoxLayout* size = new QHBoxLayout(ui.grid_size);
        size->setContentsMargins(0, 0, 0, 0);
        ui.width = MmSpin(ui.grid_size, device.width_mm);
        ui.height = MmSpin(ui.grid_size, device.height_mm);
        ui.width->setMinimum(0.0);
        ui.height->setMinimum(0.0);
        size->addWidget(ui.width);
        size->addWidget(new QLabel(QStringLiteral("×"), ui.grid_size));
        size->addWidget(ui.height);
        ui.grid_size->setToolTip(tr("First LED column to last, and first row to last"));
        form->addRow(tr("Grid size:"), ui.grid_size);

        ui.side = new WallDistanceRow(tr("left wall"), tr("right wall"), box);
        ui.depth = new WallDistanceRow(tr("front wall"), tr("back wall"), box);
        ui.up = new WallDistanceRow(tr("floor"), tr("ceiling"), box);
        ui.side->SetPosition(device.x_mm, state_.width_mm);
        ui.depth->SetPosition(device.z_mm, state_.depth_mm);
        ui.up->SetPosition(device.y_mm, state_.height_mm);
        form->addRow(tr("Side to side:"), ui.side);
        form->addRow(tr("Front to back:"), ui.depth);
        form->addRow(tr("Height:"), ui.up);

        ui.facing = new QComboBox(box);
        ui.facing->addItems({tr("Standing, facing where you sit"), tr("Standing, facing the back wall"),
                             tr("Standing, facing the front wall"), tr("Standing, facing the left wall"),
                             tr("Standing, facing the right wall"), tr("Lying flat, facing up (top edge away from you)"),
                             tr("Lying flat, facing down")});
        ui.facing->setCurrentIndex(device.facing);
        form->addRow(tr("Facing:"), ui.facing);
        v->addWidget(box);

        auto changed = [this]() { UpdateSketch(); };
        QWidget* grid_size = ui.grid_size;
        grid_size->setVisible(ui.shape->currentIndex() == SetupWizardDevice::GRID);
        connect(ui.shape, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, grid_size](int index) {
            grid_size->setVisible(index == SetupWizardDevice::GRID);
            UpdateSketch();
        });
        connect(ui.use, &QCheckBox::toggled, this, changed);
        connect(ui.width, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, changed);
        for(WallDistanceRow* row : {ui.side, ui.depth, ui.up})
        {
            row->OnChange(this, changed);
        }
        const int ctrl_idx = device.ctrl_idx;
        QPushButton* identify = ui.identify;
        connect(identify, &QPushButton::toggled, this, [this, identify, ctrl_idx](bool on) {
            Light(identify, on, ctrl_idx, -1, -1);
        });
        device_ui_.push_back(ui);
    }
    if(state_.devices.empty())
    {
        v->addWidget(Wrapped(tr("OpenRGB has no devices right now."), page));
    }
    v->addStretch(1);
    scroll->setWidget(page);
    return scroll;
}

QWidget* SetupWizardDialog::BuildStripsPage()
{
    QScrollArea* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    QWidget* page = new QWidget(scroll);
    QVBoxLayout* v = new QVBoxLayout(page);
    v->addWidget(Wrapped(tr("LED strips, light bars and backlights. Measure the first LED to three walls, then say "
                            "which way each straight run goes and how long it is. A run along a wall can take its "
                            "length from the room with To the wall, so a strip round the ceiling needs no tape. "
                            "Each strip becomes its own custom controller you can fix later in the Custom "
                            "Controller creator."), page));
    strips_layout_ = new QVBoxLayout();
    v->addLayout(strips_layout_);
    QPushButton* add = new QPushButton(tr("Add a strip"), page);
    add->setEnabled(!state_.zones.empty());
    QHBoxLayout* add_row = new QHBoxLayout();
    add_row->addWidget(add);
    add_row->addStretch(1);
    v->addLayout(add_row);
    if(state_.zones.empty())
    {
        v->addWidget(Wrapped(tr("OpenRGB has no strips or light bars right now."), page));
    }
    v->addStretch(1);
    connect(add, &QPushButton::clicked, this, [this]() {
        SetupWizardStrip strip;
        strip.zone = 0;
        strip.x_mm = 0.0f;
        strip.z_mm = 0.0f;
        strip.y_mm = RoomHeight();
        AddStripEditor(strip);
        UpdateSketch();
    });
    for(const SetupWizardStrip& strip : state_.strips)
    {
        AddStripEditor(strip);
    }
    scroll->setWidget(page);
    return scroll;
}

void SetupWizardDialog::AddStripEditor(const SetupWizardStrip& strip)
{
    StripEditor* editor = new StripEditor(this, strip, strips_layout_->parentWidget());
    strips_layout_->addWidget(editor);
    strip_editors_.push_back(editor);
    connect(editor->RemoveButton(), &QPushButton::clicked, this, [this, editor]() {
        if(light_owner_ && editor->isAncestorOf(light_owner_))
        {
            Light(light_owner_, false, -1, -1, -1);
        }
        strip_editors_.erase(std::remove(strip_editors_.begin(), strip_editors_.end(), editor), strip_editors_.end());
        editor->deleteLater();
        UpdateSketch();
    });
}

QWidget* SetupWizardDialog::BuildFinishPage()
{
    QWidget* page = new QWidget(this);
    QVBoxLayout* v = new QVBoxLayout(page);
    summary_ = Wrapped(QString(), page);
    v->addWidget(summary_);
    v->addStretch(1);
    return page;
}

void SetupWizardDialog::GoTo(int page)
{
    page = std::clamp(page, first_page_, pages_->count() - 1);
    pages_->setCurrentIndex(page);
    for(int i = 0; i < steps_->count(); i++)
    {
        QFont font = steps_->item(i)->font();
        font.setBold(i == page);
        steps_->item(i)->setFont(font);
    }
    back_->setEnabled(page > first_page_);
    next_->setText(page == pages_->count() - 1 ? tr("Finish") : tr("Next"));
    if(page == pages_->count() - 1)
    {
        RefreshSummary();
    }
    UpdateSketch();
}

void SetupWizardDialog::UpdateSketch()
{
    if(sketch_)
    {
        sketch_->SetState(Result(), pages_ ? pages_->currentIndex() : 0);
    }
}

void SetupWizardDialog::RefreshSummary()
{
    const SetupWizardState r = Result();
    QString text = tr("Press Finish to apply this to room \"%1\":").arg(QString::fromStdString(r.room_name));
    text += QStringLiteral("\n\n") + tr("Room: %1 × %2 × %3 mm (width × depth × height)")
                                          .arg(r.width_mm, 0, 'f', 0).arg(r.depth_mm, 0, 'f', 0).arg(r.height_mm, 0, 'f', 0);
    text += QStringLiteral("\n") + tr("You: %1 mm from the left wall, %2 mm from the front wall, %3 mm up")
                                       .arg(r.seat_x_mm, 0, 'f', 0).arg(r.seat_z_mm, 0, 'f', 0).arg(r.seat_y_mm, 0, 'f', 0);
    for(const SetupWizardScreen& screen : r.screens)
    {
        if(screen.use)
        {
            text += QStringLiteral("\n") + tr("%1: %2 × %3 mm, turned %4°")
                                               .arg(QString::fromStdString(screen.name))
                                               .arg(screen.width_mm, 0, 'f', 0).arg(screen.height_mm, 0, 'f', 0)
                                               .arg(screen.yaw_deg, 0, 'f', 0);
        }
    }
    for(const SetupWizardDevice& device : r.devices)
    {
        if(device.use)
        {
            text += QStringLiteral("\n") + tr("%1: %2 mm from the left wall, %3 mm from the front wall, %4 mm up")
                                               .arg(QString::fromStdString(device.name))
                                               .arg(device.x_mm, 0, 'f', 0).arg(device.z_mm, 0, 'f', 0)
                                               .arg(device.y_mm, 0, 'f', 0);
        }
    }
    for(const SetupWizardStrip& strip : r.strips)
    {
        text += QStringLiteral("\n") + tr("%1: strip, %2 run(s)").arg(QString::fromStdString(strip.name)).arg(strip.runs.size());
    }
    text += QStringLiteral("\n\n") + tr("A screen already linked to the same capture is updated rather than added "
                                        "again, and your seat point is moved rather than duplicated. Everything stays "
                                        "editable in the Setup tab.");
    summary_->setText(text);
}

SetupWizardState SetupWizardDialog::Result() const
{
    SetupWizardState r = state_;
    if(room_w_)
    {
        r.width_mm = static_cast<float>(room_w_->value());
        r.depth_mm = static_cast<float>(room_d_->value());
        r.height_mm = static_cast<float>(room_h_->value());
    }
    if(seat_side_)
    {
        r.seat_x_mm = seat_side_->Position(r.width_mm);
        r.seat_z_mm = seat_depth_->Position(r.depth_mm);
        r.seat_y_mm = seat_height_->Position(r.height_mm);
    }
    for(size_t i = 0; i < screen_ui_.size() && i < r.screens.size(); i++)
    {
        const ScreenUi& ui = screen_ui_[i];
        SetupWizardScreen& screen = r.screens[i];
        screen.use = ui.use->isChecked();
        screen.width_mm = static_cast<float>(ui.width->value());
        screen.height_mm = static_cast<float>(ui.height->value());
        screen.x_mm = ui.side->Position(r.width_mm);
        screen.z_mm = ui.depth->Position(r.depth_mm);
        screen.y_mm = ui.up->Position(r.height_mm);
        if(capture_id_of_)
        {
            screen.capture_id = capture_id_of_(ui.capture);
            screen.capture_label = capture_label_of_ ? capture_label_of_(ui.capture) : std::string();
        }
        /* Yaw that turns the screen's face (+Z at 0°) towards the seat; matches the Setup tab's turn. */
        screen.yaw_deg = ui.face_seat->isChecked()
                             ? std::atan2(r.seat_x_mm - screen.x_mm, r.seat_z_mm - screen.z_mm) * 180.0f / 3.14159265f
                             : ui.keep_yaw;
    }
    if(strips_layout_)
    {
        r.strips.clear();
        for(const StripEditor* editor : strip_editors_)
        {
            r.strips.push_back(editor->Strip());
        }
    }
    for(size_t i = 0; i < device_ui_.size() && i < r.devices.size(); i++)
    {
        const DeviceUi& ui = device_ui_[i];
        SetupWizardDevice& device = r.devices[i];
        device.use = ui.use->isChecked();
        device.shape = ui.shape->currentIndex();
        device.facing = ui.facing->currentIndex();
        device.width_mm = static_cast<float>(ui.width->value());
        device.height_mm = static_cast<float>(ui.height->value());
        device.x_mm = ui.side->Position(r.width_mm);
        device.z_mm = ui.depth->Position(r.depth_mm);
        device.y_mm = ui.up->Position(r.height_mm);

        /* Layouts are drawn rows-down (row 0 at local y = 0), face towards local -Z; the plugin
           turns them Rx * Ry * Rz. Standing: Rz 180 puts row 0 on top, Ry turns it round.
           Flat: Rx 90 lays it down with row 0 away from you, Rz turns it on the desk. */
        const float to_seat = std::atan2(r.seat_x_mm - device.x_mm, r.seat_z_mm - device.z_mm) * 180.0f / 3.14159265f;
        float yaw = 0.0f;
        switch(device.facing)
        {
        case SetupWizardDevice::FACE_SEAT:       yaw = to_seat; break;
        case SetupWizardDevice::FACE_BACK_WALL:  yaw = 0.0f;    break;
        case SetupWizardDevice::FACE_FRONT_WALL: yaw = 180.0f;  break;
        case SetupWizardDevice::FACE_LEFT_WALL:  yaw = -90.0f;  break;
        case SetupWizardDevice::FACE_RIGHT_WALL: yaw = 90.0f;   break;
        default: break;
        }
        if(device.facing == SetupWizardDevice::FLAT_UP)
        {
            device.rot_x = 90.0f;
            device.rot_y = 0.0f;
            device.rot_z = -to_seat;
        }
        else if(device.facing == SetupWizardDevice::FLAT_DOWN)
        {
            device.rot_x = -90.0f;
            device.rot_y = 0.0f;
            device.rot_z = 0.0f;
        }
        else
        {
            device.rot_x = 0.0f;
            device.rot_y = std::remainder(yaw + 180.0f, 360.0f);
            device.rot_z = 180.0f;
        }
    }
    return r;
}
