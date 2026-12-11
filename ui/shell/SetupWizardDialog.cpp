// SPDX-License-Identifier: GPL-2.0-or-later

#include "SetupWizardDialog.h"
#include "EffectDoubleSliderRow.h"
#include "PluginCard.h"
#include "PluginCardSection.h"
#include "PluginUiUtils.h"
#include "ControllerLayout3D.h"
#include "DisplayPlane3D.h"
#include "GridSpaceUtils.h"
#include "LEDViewport3D.h"
#include "VirtualReferencePoint3D.h"
#include "viewport/ViewportGLFormat.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QHideEvent>
#include <QPushButton>
#include <QShowEvent>
#include <QScrollArea>
#include <QSpinBox>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

/* Every mm box the same width (room for "15000 mm"), so slider ends line up too. */
void FixValueWidth(QDoubleSpinBox* spin)
{
    spin->setFixedWidth(spin->fontMetrics().horizontalAdvance(QStringLiteral("15000 mm")) + 12);
}

/* One axis of "distance to a wall": a slider row (caption, which wall, slider, mm box). The
   slider spans the room along that axis, so it follows the Room page's size. */
class WallDistanceRow : public EffectDoubleSliderRow
{
public:
    WallDistanceRow(const QString& caption, const QString& near_wall, const QString& far_wall, QWidget* parent)
        : EffectDoubleSliderRow(parent)
    {
        setCaptionText(caption);
        wall_ = new QComboBox(this);
        wall_->addItem(QObject::tr("from %1").arg(near_wall));
        wall_->addItem(QObject::tr("from %1").arg(far_wall));
        /* Every wall picker as wide as the widest, so the sliders after them start in line. */
        static int picker_width = 0;
        if(picker_width == 0)
        {
            QComboBox probe;
            for(const char* wall : {QT_TR_NOOP("left wall"), QT_TR_NOOP("right wall"), QT_TR_NOOP("front wall"),
                                    QT_TR_NOOP("back wall"), QT_TR_NOOP("floor"), QT_TR_NOOP("ceiling")})
            {
                probe.addItem(QObject::tr("from %1").arg(QObject::tr(wall)));
            }
            picker_width = probe.sizeHint().width();
        }
        wall_->setFixedWidth(picker_width);
        if(QHBoxLayout* row = qobject_cast<QHBoxLayout*>(layout()))
        {
            row->insertWidget(1, wall_);
        }
        setSuffix(QObject::tr(" mm"));
        SetRoom(3000.0f);
        FixValueWidth(spinBox());
    }

    /* The far end of the slider is the far wall. */
    void SetRoom(float room_mm)
    {
        configure(0.0, std::max(100.0f, room_mm), spinBox()->value(), 0, 10.0);
    }

    /* Start on the nearer wall, as the plan says (one click switches). */
    void SetPosition(float pos_mm, float room_mm)
    {
        SetRoom(room_mm);
        const bool far = pos_mm > room_mm * 0.5f;
        wall_->setCurrentIndex(far ? 1 : 0);
        spinBox()->setValue(far ? room_mm - pos_mm : pos_mm);
    }

    float Position(float room_mm) const
    {
        const float d = static_cast<float>(spinBox()->value());
        return wall_->currentIndex() == 1 ? room_mm - d : d;
    }

    template<typename F> void OnChange(QObject* ctx, F f)
    {
        QObject::connect(wall_, QOverload<int>::of(&QComboBox::currentIndexChanged), ctx, f);
        QObject::connect(spinBox(), QOverload<double>::of(&QDoubleSpinBox::valueChanged), ctx, f);
    }

private:
    QComboBox* wall_ = nullptr;
};

/* A slider row for a size in mm. */
EffectDoubleSliderRow* MmRow(QWidget* parent, const QString& caption, double min, double max, double value)
{
    EffectDoubleSliderRow* row = new EffectDoubleSliderRow(parent);
    row->setCaptionText(caption);
    row->setSuffix(QObject::tr(" mm"));
    row->configure(min, max, value, 0, 10.0);
    FixValueWidth(row->spinBox());
    return row;
}

/* A caption and a field lined up with the slider rows. */
QWidget* CaptionRow(const QString& caption, QWidget* field, QWidget* parent)
{
    QWidget* row = new QWidget(parent);
    QHBoxLayout* h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(6);
    QLabel* label = new QLabel(caption, row);
    label->setMinimumWidth(96);
    label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    h->addWidget(label);
    field->setParent(row);
    h->addWidget(field, 1);
    return row;
}

/* The three wall rows of a "where is it" tile. */
void AddWallRows(QVBoxLayout* into, WallDistanceRow* side, WallDistanceRow* depth, WallDistanceRow* up)
{
    into->addWidget(side);
    into->addWidget(depth);
    into->addWidget(up);
}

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

/* One strip on the Strips page: which zone, where its first LED is, and its straight runs.
   Bends are found by lighting one LED and stepping it to the corner. */
class StripEditor : public PluginCard
{
public:
    StripEditor(SetupWizardDialog* dialog, const SetupWizardStrip& strip, QWidget* parent)
        : PluginCard(parent), dialog_(dialog), runs_(strip.runs)
    {
        setTitle(QObject::tr("Strip"));
        PluginCardSection* which = new PluginCardSection(QObject::tr("Which strip"), this);
        body()->addWidget(which);
        QVBoxLayout* form = which->body();

        zone_ = new QComboBox(this);
        for(const SetupWizardZone& z : dialog_->Zones())
        {
            zone_->addItem(QObject::tr("%1 (%2 LEDs)").arg(QString::fromStdString(z.name)).arg(z.led_count));
        }
        zone_->setCurrentIndex(std::max(0, strip.zone));
        QWidget* buttons = new QWidget(this);
        QHBoxLayout* buttons_h = new QHBoxLayout(buttons);
        buttons_h->setContentsMargins(0, 0, 0, 0);
        identify_ = new QPushButton(QObject::tr("Identify"), buttons);
        identify_->setCheckable(true);
        remove_ = new QPushButton(QObject::tr("Remove"), buttons);
        buttons_h->addWidget(identify_);
        buttons_h->addWidget(remove_);
        setHeaderWidget(buttons);
        form->addWidget(CaptionRow(QObject::tr("Zone"), zone_, which));
        name_ = new QLineEdit(QString::fromStdString(strip.name), this);
        form->addWidget(CaptionRow(QObject::tr("Name"), name_, which));

        PluginCardSection* first = new PluginCardSection(QObject::tr("First LED"), this);
        first->addHelp(QObject::tr("Where the strip starts. Identify shows it: the red end."));
        body()->addWidget(first);
        side_ = dialog_->MakeWallRow(0, first);
        depth_ = dialog_->MakeWallRow(2, first);
        up_ = dialog_->MakeWallRow(1, first);
        side_->SetPosition(strip.x_mm, dialog_->RoomWidth());
        depth_->SetPosition(strip.z_mm, dialog_->RoomDepth());
        up_->SetPosition(strip.y_mm, dialog_->RoomHeight());
        AddWallRows(first->body(), side_, depth_, up_);

        PluginCardSection* bends = new PluginCardSection(QObject::tr("Runs and bends"), this);
        bends->addHelp(QObject::tr("Light one LED, step it to the LED at the bend, then press Corner here. "
                                   "Repeat for each bend."));
        body()->addWidget(bends);
        form = bends->body();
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
        form->addLayout(finder);

        runs_layout_ = new QVBoxLayout();
        form->addLayout(runs_layout_);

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
            /* A slider row like the others: caption, direction, length slider and box, then buttons. */
            EffectDoubleSliderRow* row = MmRow(this, QObject::tr("Run %1").arg(k + 1), 0.0, 10000.0,
                                               runs_[k].length_mm);
            row->setToolTip(QObject::tr("LEDs %1 to %2").arg(first).arg(last));
            QHBoxLayout* h = qobject_cast<QHBoxLayout*>(row->layout());
            RunUi ui;
            ui.direction = new QComboBox(row);
            ui.direction->addItems({QObject::tr("towards the right wall"), QObject::tr("towards the left wall"),
                                    QObject::tr("towards the back wall"), QObject::tr("towards the front wall"),
                                    QObject::tr("up"), QObject::tr("down")});
            ui.direction->setCurrentIndex(runs_[k].direction);
            ui.direction->setToolTip(QObject::tr("Which way this run goes"));
            ui.length = row->spinBox();
            QPushButton* to_wall = new QPushButton(QObject::tr("To the wall"), row);
            to_wall->setToolTip(QObject::tr("Length from where this run starts to the wall it is heading for"));
            QPushButton* merge = new QPushButton(QObject::tr("No bend here"), row);
            merge->setToolTip(QObject::tr("Join this run to the one before"));
            /* The first run has nothing to join: its button keeps its space, so the rows stay in line. */
            QSizePolicy keep = merge->sizePolicy();
            keep.setRetainSizeWhenHidden(true);
            merge->setSizePolicy(keep);
            merge->setVisible(k > 0);
            QLabel* leds = new QLabel(QObject::tr("LEDs %1–%2").arg(first).arg(last), row);
            PluginUiApplyMutedSecondaryLabel(leds);
            leds->setMinimumWidth(leds->fontMetrics().horizontalAdvance(QStringLiteral("LEDs 0000–0000")));
            if(h)
            {
                h->insertWidget(1, ui.direction);
                h->addWidget(to_wall);
                h->addWidget(merge);
                h->addWidget(leds);
            }
            if(k > 0)
            {
                QObject::connect(merge, &QPushButton::clicked, this, [this, k]() {
                    SyncRuns();
                    runs_[k - 1].end_led = runs_[k].end_led;
                    runs_[k - 1].length_mm += runs_[k].length_mm;
                    runs_.erase(runs_.begin() + (long)k);
                    RebuildRuns();
                    dialog_->UpdateSketch();
                });
            }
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
    const QStringList step_names = {tr("Room"), tr("Where you sit"), tr("Screens"),
                                    tr("Devices"), tr("Strips"), tr("Finish")};
    steps_->addItems(step_names);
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
        first_page_ = PAGE_DEVICES;
        steps_->item(PAGE_STRIPS)->setHidden(true);
        for(int i = 0; i < first_page_; i++)
        {
            steps_->item(i)->setHidden(true);
        }
    }
    else if(state_.new_room)
    {
        setWindowTitle(tr("Set up room \"%1\"").arg(QString::fromStdString(state_.room_name)));
    }
    for(int i = 0, n = 1; i < steps_->count(); i++)
    {
        if(!steps_->item(i)->isHidden())
        {
            steps_->item(i)->setText(QStringLiteral("%1. %2").arg(n++).arg(step_names[i]));
        }
    }
    body->addWidget(pages_, 1);

    QVBoxLayout* view_column = new QVBoxLayout();
    view_ = new LEDViewport3D(this);
    ViewportGLFormat::ApplyToWidget(view_);
    view_->setMinimumSize(380, 300);
    view_->SetShowRoomGuideLabels(true);
    view_->SetShowRoomGridOverlay(false);
    view_->SetGridScaleMM(state_.grid_scale_mm);
    view_->SetGridLineSpacingMM(500.0f);
    view_->SetGridSnapEnabled(false);
    view_->SetReferencePoints(&view_points_);
    view_->SetDisplayPlanes(&view_planes_);
    view_->SetControllerTransforms(&view_items_);
    QLabel* view_hint = new QLabel(tr("Drag to look around · wheel to zoom"), this);
    view_hint->setAlignment(Qt::AlignCenter);
    view_column->addWidget(view_, 1);
    view_column->addWidget(view_hint);
    body->addLayout(view_column, 1);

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

SetupWizardDialog::~SetupWizardDialog()
{
    if(view_)
    {
        view_->SetControllerTransforms(nullptr);
        view_->SetReferencePoints(nullptr);
        view_->SetDisplayPlanes(nullptr);
    }
}

void SetupWizardDialog::showEvent(QShowEvent* event)
{
    QDialog::showEvent(event);
    if(view_)
    {
        view_->SetViewportPaintingEnabled(true);
        FrameRoom();
    }
}

void SetupWizardDialog::hideEvent(QHideEvent* event)
{
    QDialog::hideEvent(event);
    if(view_)
    {
        view_->SetViewportPaintingEnabled(false);
    }
}

/* Camera behind and above where you sit, looking at the front wall, the whole room in view. */
void SetupWizardDialog::FrameRoom()
{
    const float scale = std::max(0.001f, state_.grid_scale_mm);
    const float w = RoomWidth() / scale;
    const float d = RoomDepth() / scale;
    const float h = RoomHeight() / scale;
    framed_size_[0] = RoomWidth();
    framed_size_[1] = RoomDepth();
    framed_size_[2] = RoomHeight();
    const float radius = 0.5f * std::sqrt(w * w + d * d + h * h);
    const float half_fov = ViewportGLFormat::kDefaultFovyDegrees * 0.5f * 3.14159265f / 180.0f;
    const float aspect = (view_->height() > 0) ? (float)view_->width() / (float)view_->height() : 1.0f;
    const float distance = radius / std::sin(half_fov) / std::min(1.0f, aspect) * 0.95f;
    view_->SetCamera(distance, 65.0f, 30.0f, w * 0.5f, h * 0.4f, d * 0.5f);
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

WallDistanceRow* SetupWizardDialog::MakeWallRow(int axis, QWidget* parent)
{
    static const char* const captions[] = {QT_TR_NOOP("Side to side"), QT_TR_NOOP("Height"), QT_TR_NOOP("Front to back")};
    static const char* const near_walls[] = {QT_TR_NOOP("left wall"), QT_TR_NOOP("floor"), QT_TR_NOOP("front wall")};
    static const char* const far_walls[] = {QT_TR_NOOP("right wall"), QT_TR_NOOP("ceiling"), QT_TR_NOOP("back wall")};
    axis = std::clamp(axis, 0, 2);
    WallDistanceRow* row = new WallDistanceRow(tr(captions[axis]), tr(near_walls[axis]), tr(far_walls[axis]), parent);
    wall_rows_.push_back({QPointer<QWidget>(row), axis});
    return row;
}

/* Wall sliders span the room: when its size changes, so do they. */
void SetupWizardDialog::UpdateWallRows()
{
    const float room[3] = {RoomWidth(), RoomHeight(), RoomDepth()};
    for(const std::pair<QPointer<QWidget>, int>& entry : wall_rows_)
    {
        if(WallDistanceRow* row = static_cast<WallDistanceRow*>(entry.first.data()))
        {
            row->SetRoom(room[entry.second]);
        }
    }
}

QWidget* SetupWizardDialog::BuildRoomPage()
{
    QWidget* page = new QWidget(this);
    QVBoxLayout* v = new QVBoxLayout(page);
    v->addWidget(Wrapped(tr("Measure the room wall to wall along the floor. The front wall is the one you face when "
                            "you sit at your screen; the corner where it meets the left wall, on the floor, is 0,0,0. "
                            "A laser measure makes this easy."), page));
    v->addWidget(Wrapped(state_.new_room
                             ? tr("This sets up the new room \"%1\". It is made when you press Finish.")
                                   .arg(QString::fromStdString(state_.room_name))
                             : tr("This sets up room \"%1\". Nothing changes until you press Finish.")
                                   .arg(QString::fromStdString(state_.room_name)),
                         page));
    PluginCard* card = new PluginCard(page);
    card->setTitle(tr("Room size"));
    card->setSubtitle(tr("Wall to wall along the floor, and floor to ceiling"));
    /* One scale for all three, so the sliders compare: a longer wall sits further along. */
    const double room_max = 10000.0;
    EffectDoubleSliderRow* w = MmRow(card, tr("Width"), 100.0, room_max, state_.width_mm);
    EffectDoubleSliderRow* d = MmRow(card, tr("Depth"), 100.0, room_max, state_.depth_mm);
    EffectDoubleSliderRow* h = MmRow(card, tr("Height"), 100.0, room_max, state_.height_mm);
    w->spinBox()->setToolTip(tr("Left wall to right wall"));
    d->spinBox()->setToolTip(tr("Front wall to back wall"));
    h->spinBox()->setToolTip(tr("Floor to ceiling"));
    room_w_ = w->spinBox();
    room_d_ = d->spinBox();
    room_h_ = h->spinBox();
    card->body()->addWidget(w);
    card->body()->addWidget(d);
    card->body()->addWidget(h);
    v->addWidget(card);
    v->addStretch(1);
    for(QDoubleSpinBox* spin : {room_w_, room_d_, room_h_})
    {
        connect(spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this]() {
            UpdateWallRows();
            UpdateSketch();
        });
    }
    return page;
}

QWidget* SetupWizardDialog::BuildSeatPage()
{
    QWidget* page = new QWidget(this);
    QVBoxLayout* v = new QVBoxLayout(page);
    v->addWidget(Wrapped(tr("Sit the way you normally do. Measure to the middle of your head (between your eyes), "
                            "from whichever wall is easiest to reach on each line."), page));
    PluginCard* card = new PluginCard(page);
    card->setTitle(tr("Your head"));
    card->setSubtitle(tr("The middle of your head, between your eyes"));
    seat_side_ = MakeWallRow(0, card);
    seat_depth_ = MakeWallRow(2, card);
    seat_height_ = MakeWallRow(1, card);
    seat_side_->SetPosition(state_.seat_x_mm, state_.width_mm);
    seat_depth_->SetPosition(state_.seat_z_mm, state_.depth_mm);
    seat_height_->SetPosition(state_.seat_y_mm, state_.height_mm);
    AddWallRows(card->body(), seat_side_, seat_depth_, seat_height_);
    v->addWidget(card);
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
    v->addWidget(Wrapped(tr("Each screen you add becomes a display plane for Screen Mirror (Ambilight)."), page));
    for(const SetupWizardScreen& screen : state_.screens)
    {
        ScreenUi ui;
        ui.name = screen.name;
        PluginCard* card = new PluginCard(page);
        card->setIcon(PluginTheme::MakeIcon(PluginTheme::Icon::Ambilight, palette(), 16));
        card->setTitle(QString::fromStdString(screen.name));
        ui.use = new QCheckBox(tr("Add"), card);
        ui.use->setChecked(screen.use);
        card->setHeaderWidget(ui.use);

        PluginCardSection* picture = new PluginCardSection(tr("Picture"), card);
        picture->addHelp(tr("The size comes from the monitor itself; check it against the lit picture area."));
        card->body()->addWidget(picture);
        ui.capture = new QComboBox(card);
        if(fill_capture_)
        {
            fill_capture_(ui.capture, screen.capture_id);
        }
        picture->body()->addWidget(CaptionRow(tr("Capture"), ui.capture, picture));
        EffectDoubleSliderRow* width = MmRow(picture, tr("Width"), 100.0, 3000.0, screen.width_mm);
        EffectDoubleSliderRow* height = MmRow(picture, tr("Height"), 100.0, 3000.0, screen.height_mm);
        ui.width = width->spinBox();
        ui.height = height->spinBox();
        picture->body()->addWidget(width);
        picture->body()->addWidget(height);

        PluginCardSection* where = new PluginCardSection(tr("Where it is"), card);
        where->addHelp(tr("Measure to the middle of the screen."));
        card->body()->addWidget(where);
        ui.side = MakeWallRow(0, where);
        ui.depth = MakeWallRow(2, where);
        ui.up = MakeWallRow(1, where);
        ui.side->SetPosition(screen.x_mm, state_.width_mm);
        ui.depth->SetPosition(screen.z_mm, state_.depth_mm);
        ui.up->SetPosition(screen.y_mm, state_.height_mm);
        AddWallRows(where->body(), ui.side, ui.depth, ui.up);
        /* Turn: 0° faces straight back into the room, plus turns its face towards the right wall.
           A number, so the setup can be copied either way: set the screen to match, or type it. */
        EffectDoubleSliderRow* turn = new EffectDoubleSliderRow(where);
        turn->setCaptionText(tr("Turn"));
        turn->setSuffix(QStringLiteral("°"));
        turn->configure(-180.0, 180.0, std::remainder(screen.yaw_deg, 360.0f), 0, 1.0);
        FixValueWidth(turn->spinBox());
        turn->setToolTip(tr("0° faces straight back into the room. Turning it towards the right wall "
                            "is plus, towards the left wall is minus."));
        ui.turn = turn->spinBox();
        QPushButton* face_me = new QPushButton(tr("Face me"), turn);
        face_me->setToolTip(tr("Turn it to face where you sit"));
        if(QHBoxLayout* h = qobject_cast<QHBoxLayout*>(turn->layout()))
        {
            h->addWidget(face_me);
        }
        where->body()->addWidget(turn);
        WallDistanceRow* side = ui.side;
        WallDistanceRow* depth = ui.depth;
        QDoubleSpinBox* turn_box = ui.turn;
        connect(face_me, &QPushButton::clicked, this, [this, side, depth, turn_box]() {
            const float dx = seat_side_->Position(RoomWidth()) - side->Position(RoomWidth());
            const float dz = seat_depth_->Position(RoomDepth()) - depth->Position(RoomDepth());
            turn_box->setValue(std::round(std::atan2(dx, dz) * 180.0f / 3.14159265f));
        });
        v->addWidget(card);
        auto enable = [picture, where](bool on) {
            picture->setEnabled(on);
            where->setEnabled(on);
        };
        enable(screen.use);
        connect(ui.use, &QCheckBox::toggled, this, enable);

        auto changed = [this]() { UpdateSketch(); };
        connect(ui.use, &QCheckBox::toggled, this, changed);
        connect(ui.turn, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, changed);
        connect(ui.width, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, changed);
        connect(ui.height, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, changed);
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
        PluginCard* card = new PluginCard(page);
        card->setTitle(QString::fromStdString(device.name));
        card->setSubtitle(device.placed ? tr("%1 LEDs, already placed").arg(device.led_count)
                                        : tr("%1 LEDs").arg(device.led_count));
        QWidget* header = new QWidget(card);
        QHBoxLayout* top = new QHBoxLayout(header);
        top->setContentsMargins(0, 0, 0, 0);
        ui.identify = new QPushButton(tr("Identify"), header);
        ui.identify->setCheckable(true);
        ui.identify->setEnabled(static_cast<bool>(light_));
        ui.use = new QCheckBox(tr("Place"), header);
        ui.use->setChecked(device.use);
        top->addWidget(ui.identify);
        top->addWidget(ui.use);
        card->setHeaderWidget(header);

        PluginCardSection* shape = new PluginCardSection(tr("Shape"), card);
        card->body()->addWidget(shape);
        ui.shape = new QComboBox(card);
        ui.shape->addItem(tr("Point (all LEDs in one spot: mouse, bulb, small light)"));
        if(device.matrix_cols > 0)
        {
            ui.shape->addItem(tr("Grid (%1 x %2, keyboard or panel)").arg(device.matrix_cols).arg(device.matrix_rows));
        }
        ui.shape->setCurrentIndex(std::min(device.shape, ui.shape->count() - 1));
        shape->body()->addWidget(CaptionRow(tr("Shape"), ui.shape, shape));

        ui.grid_size = new QWidget(shape);
        QVBoxLayout* size = new QVBoxLayout(ui.grid_size);
        size->setContentsMargins(0, 0, 0, 0);
        EffectDoubleSliderRow* width = MmRow(ui.grid_size, tr("Grid width"), 0.0, 3000.0, device.width_mm);
        EffectDoubleSliderRow* height = MmRow(ui.grid_size, tr("Grid height"), 0.0, 3000.0, device.height_mm);
        ui.width = width->spinBox();
        ui.height = height->spinBox();
        size->addWidget(width);
        size->addWidget(height);
        ui.grid_size->setToolTip(tr("First LED column to last, and first row to last"));
        shape->body()->addWidget(ui.grid_size);

        PluginCardSection* where = new PluginCardSection(tr("Where it is"), card);
        where->addHelp(tr("Measure to the middle of the device."));
        card->body()->addWidget(where);
        ui.side = MakeWallRow(0, where);
        ui.depth = MakeWallRow(2, where);
        ui.up = MakeWallRow(1, where);
        ui.side->SetPosition(device.x_mm, state_.width_mm);
        ui.depth->SetPosition(device.z_mm, state_.depth_mm);
        ui.up->SetPosition(device.y_mm, state_.height_mm);
        AddWallRows(where->body(), ui.side, ui.depth, ui.up);

        ui.facing = new QComboBox(card);
        ui.facing->addItems({tr("Standing, facing where you sit"), tr("Standing, facing the back wall"),
                             tr("Standing, facing the front wall"), tr("Standing, facing the left wall"),
                             tr("Standing, facing the right wall"), tr("Lying flat, facing up (top edge away from you)"),
                             tr("Lying flat, facing down")});
        ui.facing->setCurrentIndex(device.facing);
        where->body()->addWidget(CaptionRow(tr("Facing"), ui.facing, where));
        v->addWidget(card);
        auto enable = [shape, where](bool on) {
            shape->setEnabled(on);
            where->setEnabled(on);
        };
        enable(device.use);
        connect(ui.use, &QCheckBox::toggled, this, enable);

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
    reached_ = std::max(reached_, page);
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
    if(!view_)
    {
        return;
    }
    const SetupWizardState r = Result();
    const float scale = std::max(0.001f, r.grid_scale_mm);
    auto units = [scale](float x, float y, float z) {
        return Vector3D{MMToGridUnits(x, scale), MMToGridUnits(y, scale), MMToGridUnits(z, scale)};
    };
    view_->SetRoomDimensions(r.width_mm, r.depth_mm, r.height_mm, true);
    if(framed_size_[0] != r.width_mm || framed_size_[1] != r.depth_mm || framed_size_[2] != r.height_mm)
    {
        FrameRoom();
    }

    /* Only the steps reached so far: the room first, then you, screens, devices, strips. */
    if(reached_ < PAGE_SEAT)
    {
        view_points_.clear();
    }
    else if(view_points_.empty())
    {
        view_points_.push_back(std::make_unique<VirtualReferencePoint3D>(tr("You").toStdString(), REF_POINT_USER));
    }
    if(!view_points_.empty())
    {
        view_points_[0]->SetPosition(units(r.seat_x_mm, r.seat_y_mm, r.seat_z_mm));
    }
    while(view_planes_.size() < r.screens.size())
    {
        view_planes_.push_back(std::make_unique<DisplayPlane3D>(r.screens[view_planes_.size()].name));
    }
    for(size_t i = 0; i < r.screens.size(); i++)
    {
        const SetupWizardScreen& screen = r.screens[i];
        DisplayPlane3D* plane = view_planes_[i].get();
        plane->SetVisible(screen.use && reached_ >= PAGE_SCREENS);
        plane->SetWidthMM(screen.width_mm);
        plane->SetHeightMM(screen.height_mm);
        plane->GetTransform().position = units(screen.x_mm, screen.y_mm, screen.z_mm);
        plane->GetTransform().rotation = {0.0f, screen.yaw_deg, 0.0f};
    }

    /* Devices and strips, laid out the way Finish will lay them out. */
    view_items_.clear();
    auto add_item = [this](RGBControllerInterface* controller, std::vector<LEDPosition3D> leds,
                           const Vector3D& position, const Rotation3D& rotation) {
        std::unique_ptr<ControllerTransform> item = std::make_unique<ControllerTransform>();
        item->controller = controller;
        item->virtual_controller = nullptr;
        item->hidden_by_virtual = false;
        item->led_spacing_mm_x = item->led_spacing_mm_y = item->led_spacing_mm_z = 10.0f;
        item->granularity = 0;
        item->item_idx = 0;
        item->display_color = palette().color(QPalette::Highlight).rgb() & 0xFFFFFF;
        for(LEDPosition3D& led : leds)
        {
            led.preview_color = ToRGBColor(255, 255, 255);
        }
        item->led_positions = std::move(leds);
        item->transform.position = position;
        item->transform.rotation = rotation;
        item->transform.scale = {1.0f, 1.0f, 1.0f};
        item->world_positions_dirty = true;
        ControllerLayout3D::UpdateWorldPositions(item.get());
        view_items_.push_back(std::move(item));
    };
    for(const SetupWizardDevice& device : r.devices)
    {
        if(reached_ < PAGE_DEVICES || !device.use || !device.controller)
        {
            continue;
        }
        const bool grid = device.shape == SetupWizardDevice::GRID && device.matrix_cols > 0;
        const float sx = grid ? (device.matrix_cols > 1 ? device.width_mm / (device.matrix_cols - 1) : 10.0f) : 0.01f;
        const float sy = grid ? (device.matrix_rows > 1 ? device.height_mm / (device.matrix_rows - 1) : 10.0f) : 0.01f;
        add_item(device.controller,
                 ControllerLayout3D::GenerateCustomGridLayoutWithSpacing(device.controller, 10, 10, sx, sy,
                                                                         grid ? 10.0f : 0.01f, scale),
                 units(device.x_mm, device.y_mm, device.z_mm), {device.rot_x, device.rot_y, device.rot_z});
    }
    for(const SetupWizardStrip& strip : r.strips)
    {
        if(reached_ < PAGE_STRIPS || strip.zone < 0 || strip.zone >= (int)r.zones.size()
           || !r.zones[strip.zone].controller)
        {
            continue;
        }
        const SetupWizardZone& zone = r.zones[strip.zone];
        std::vector<LEDPosition3D> leds;
        Vector3D lo{0, 0, 0};
        Vector3D hi{0, 0, 0};
        const std::vector<SetupWizardPoint> points = SetupWizardStripLeds(strip, zone.led_count);
        for(size_t i = 0; i < points.size(); i++)
        {
            LEDPosition3D led{};
            led.controller = zone.controller;
            led.zone_idx = (unsigned int)zone.zone_idx;
            led.led_idx = (unsigned int)i;
            led.local_position = units(points[i].x, points[i].y, points[i].z);
            const Vector3D& p = led.local_position;
            lo = i ? Vector3D{std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)} : p;
            hi = i ? Vector3D{std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)} : p;
            leds.push_back(led);
        }
        /* Local positions are already in the room; the transform sits on their centre. */
        add_item(zone.controller, std::move(leds),
                 {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f}, {0.0f, 0.0f, 0.0f});
    }
    view_->SetControllerTransforms(&view_items_);
    view_->update();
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
        /* The screen's face is +Z at 0°, the same turn the Setup tab uses. */
        screen.yaw_deg = static_cast<float>(ui.turn->value());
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
