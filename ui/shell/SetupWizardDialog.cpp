// SPDX-License-Identifier: GPL-2.0-or-later

#include "SetupWizardDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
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

/* Top view of the room: front wall at the top, seat and screens drawn in. Theme palette only. */
class RoomSketch : public QWidget
{
public:
    explicit RoomSketch(QWidget* parent) : QWidget(parent) { setMinimumSize(240, 220); }

    void SetState(const SetupWizardState& state)
    {
        state_ = state;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QPalette pal = palette();
        const QRectF area = QRectF(rect()).adjusted(16, 26, -16, -26);
        const float w = std::max(1.0f, state_.width_mm);
        const float d = std::max(1.0f, state_.depth_mm);
        const qreal s = std::min(area.width() / w, area.height() / d);
        const QRectF room(area.center().x() - w * s / 2, area.center().y() - d * s / 2, w * s, d * s);
        auto at = [&](float x, float z) { return QPointF(room.left() + x * s, room.top() + z * s); };

        p.setPen(QPen(pal.color(QPalette::Mid), 2));
        p.setBrush(pal.color(QPalette::Base));
        p.drawRect(room);
        p.setPen(pal.color(QPalette::Text));
        p.drawText(QRectF(room.left(), room.top() - 22, room.width(), 20), Qt::AlignCenter,
                   QObject::tr("Front wall (you face it)"));
        p.drawText(QRectF(room.left(), room.bottom() + 2, room.width(), 20), Qt::AlignCenter, QObject::tr("Back wall"));
        p.setBrush(pal.color(QPalette::Text));
        p.drawEllipse(room.topLeft(), 3, 3); /* 0,0,0: front-left corner on the floor */

        for(const SetupWizardScreen& screen : state_.screens)
        {
            if(!screen.use)
            {
                continue;
            }
            const float yaw = screen.yaw_deg * 3.14159265f / 180.0f;
            const float hx = std::cos(yaw) * screen.width_mm * 0.5f;
            const float hz = -std::sin(yaw) * screen.width_mm * 0.5f;
            p.setPen(QPen(pal.color(QPalette::Highlight), 4, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(at(screen.x_mm - hx, screen.z_mm - hz), at(screen.x_mm + hx, screen.z_mm + hz));
        }
        p.setPen(Qt::NoPen);
        p.setBrush(pal.color(QPalette::Highlight));
        p.drawEllipse(at(state_.seat_x_mm, state_.seat_z_mm), 6, 6);
        p.setPen(pal.color(QPalette::Text));
        p.drawText(at(state_.seat_x_mm, state_.seat_z_mm) + QPointF(9, 4), QObject::tr("You"));
    }

private:
    SetupWizardState state_;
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
    resize(900, 600);

    QVBoxLayout* outer = new QVBoxLayout(this);
    QHBoxLayout* body = new QHBoxLayout();
    outer->addLayout(body, 1);

    steps_ = new QListWidget(this);
    steps_->addItems({tr("1. Room"), tr("2. Where you sit"), tr("3. Screens"), tr("4. Finish")});
    steps_->setSelectionMode(QAbstractItemView::NoSelection);
    steps_->setFocusPolicy(Qt::NoFocus);
    steps_->setFixedWidth(160);
    body->addWidget(steps_);

    pages_ = new QStackedWidget(this);
    pages_->addWidget(BuildRoomPage());
    pages_->addWidget(BuildSeatPage());
    pages_->addWidget(BuildScreensPage());
    pages_->addWidget(BuildFinishPage());
    body->addWidget(pages_, 1);

    sketch_ = new RoomSketch(this);
    body->addWidget(sketch_);

    QDialogButtonBox* buttons = new QDialogButtonBox(this);
    back_ = buttons->addButton(tr("Back"), QDialogButtonBox::ActionRole);
    next_ = buttons->addButton(tr("Next"), QDialogButtonBox::ActionRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    outer->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(back_, &QPushButton::clicked, this, [this]() { GoTo(pages_->currentIndex() - 1); });
    connect(next_, &QPushButton::clicked, this, [this]() {
        if(pages_->currentIndex() == pages_->count() - 1)
        {
            accept();
            return;
        }
        GoTo(pages_->currentIndex() + 1);
    });

    GoTo(0);
}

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
    page = std::clamp(page, 0, pages_->count() - 1);
    pages_->setCurrentIndex(page);
    for(int i = 0; i < steps_->count(); i++)
    {
        QFont font = steps_->item(i)->font();
        font.setBold(i == page);
        steps_->item(i)->setFont(font);
    }
    back_->setEnabled(page > 0);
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
        sketch_->SetState(Result());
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
    return r;
}
