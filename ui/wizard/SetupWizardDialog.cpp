// SPDX-License-Identifier: GPL-2.0-or-later

#include "SetupWizardDialog.h"
#include "DeviceLedSender.h"
#include "EffectDoubleSliderRow.h"
#include "PluginCard.h"
#include "PluginCardSection.h"
#include "PluginUiUtils.h"
#include "PluginTheme.h"
#include "SetupWizardStepBar.h"
#include "SetupWizardHowTo.h"
#include "SetupWizardStripPath.h"
#include "ControllerLayout3D.h"
#include "DisplayPlane3D.h"
#include "GridSpaceUtils.h"
#include "LEDViewport3D.h"
#include "VirtualReferencePoint3D.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QHideEvent>
#include <QPushButton>
#include <QShowEvent>
#include <QScrollArea>
#include <QScreen>
#include <QSplitter>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <QLocale>
#include <QValidator>
#include <QTabBar>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QMouseEvent>
#include <QColor>
#include <QDateTime>

static int g_units = SETUP_WIZARD_MM; /* set by the dialog from the Wizard settings */

static double UnitMm()
{
    return g_units == SETUP_WIZARD_INCHES ? 25.4 : g_units == SETUP_WIZARD_CM ? 10.0 : 1.0;
}
static int UnitDecimals()
{
    /* Enough places that 1 mm still shows. */
    return g_units == SETUP_WIZARD_INCHES ? 2 : g_units == SETUP_WIZARD_CM ? 1 : 0;
}
static QString UnitSuffix()
{
    return g_units == SETUP_WIZARD_INCHES ? QObject::tr(" in") : g_units == SETUP_WIZARD_CM ? QObject::tr(" cm")
                                                                                            : QObject::tr(" mm");
}

namespace
{
/* A length box: its value is mm (so the rest of the wizard only sees mm, stepping 1 mm), shown
   and typed in the wizard's units. */
class LengthSpin : public QDoubleSpinBox
{
public:
    explicit LengthSpin(QWidget* parent) : QDoubleSpinBox(parent)
    {
        setDecimals(0);
        setSingleStep(1.0);
        setSuffix(UnitSuffix());
    }

    QString textFromValue(double mm) const override
    {
        QLocale number = locale();
        number.setNumberOptions(QLocale::OmitGroupSeparator);
        return number.toString(mm / UnitMm(), 'f', UnitDecimals());
    }

    double valueFromText(const QString& text) const override
    {
        bool ok = false;
        const double v = locale().toDouble(Bare(text), &ok);
        return ok ? v * UnitMm() : value();
    }

    QValidator::State validate(QString& text, int&) const override
    {
        const QString bare = Bare(text);
        if(bare.isEmpty() || bare == QStringLiteral("-") || bare.endsWith(locale().decimalPoint()))
        {
            return QValidator::Intermediate;
        }
        bool ok = false;
        const double mm = locale().toDouble(bare, &ok) * UnitMm();
        if(!ok)
        {
            return QValidator::Invalid;
        }
        return (mm >= minimum() - 0.5 && mm <= maximum() + 0.5) ? QValidator::Acceptable : QValidator::Intermediate;
    }

private:
    QString Bare(QString text) const
    {
        if(!prefix().isEmpty() && text.startsWith(prefix()))
        {
            text.remove(0, prefix().size());
        }
        if(!suffix().isEmpty() && text.endsWith(suffix()))
        {
            text.chop(suffix().size());
        }
        return text.trimmed();
    }
};
} // namespace

QString SetupWizardLengthText(float mm)
{
    return QLocale().toString(mm / UnitMm(), 'f', UnitDecimals()) + UnitSuffix();
}

/* Every mm box the same width (room for "15000 mm" plus the style's frame and arrows), so
   slider ends line up too. */
void FixValueWidth(QDoubleSpinBox* spin)
{
    QStyleOptionSpinBox option;
    option.initFrom(spin);
    option.frame = true;
    option.buttonSymbols = spin->buttonSymbols();
    option.subControls = QStyle::SC_SpinBoxFrame | QStyle::SC_SpinBoxEditField | QStyle::SC_SpinBoxUp
                         | QStyle::SC_SpinBoxDown;
    const QSize text(spin->fontMetrics().horizontalAdvance(QStringLiteral("15000 mm")) + 8,
                     spin->fontMetrics().height());
    spin->setFixedWidth(spin->style()->sizeFromContents(QStyle::CT_SpinBox, &option, text, spin).width());
}

/* Every wall picker as wide as the widest, so the sliders after them start in line. */
int WallPickerWidth()
{
    static int width = 0;
    if(width == 0)
    {
        QComboBox probe;
        for(const char* wall : {QT_TR_NOOP("left wall (X)"), QT_TR_NOOP("right wall (X)"), QT_TR_NOOP("front wall (Z)"),
                                QT_TR_NOOP("back wall (Z)"), QT_TR_NOOP("floor (Y)"), QT_TR_NOOP("ceiling (Y)")})
        {
            probe.addItem(QObject::tr(wall));
        }
        width = probe.sizeHint().width();
    }
    return width;
}

/* One axis of "distance to a wall": a slider row (caption, which wall, slider, mm box). The
   slider spans the room along that axis, so it follows the Room page's size. A device's rows
   stop half its size short of each wall (SetMargin), so it always stays inside the room. */
class WallDistanceRow : public EffectDoubleSliderRow
{
public:
    WallDistanceRow(const QString& caption, const QString& near_wall, const QString& far_wall, QWidget* parent)
        : EffectDoubleSliderRow(parent)
    {
        setCaptionText(caption);
        wall_ = new QComboBox(this);
        wall_->addItem(near_wall);
        wall_->addItem(far_wall);
        wall_->setFixedWidth(WallPickerWidth());
        if(QHBoxLayout* row = qobject_cast<QHBoxLayout*>(layout()))
        {
            row->insertWidget(1, wall_);
        }
        adoptExistingSpin(new LengthSpin(this));
        SetRoom(kRoomDefaultWidthMm);
        FixValueWidth(spinBox());
    }

    /* The far end of the slider is the far wall. */
    void SetRoom(float room_mm)
    {
        room_ = std::max(100.0f, room_mm);
        const float margin = std::min(margin_, room_ * 0.5f);
        configure(margin, room_ - margin, spinBox()->value(), 0, 1.0);
    }

    /* Half the thing's size along this axis (mm), measured to its middle. */
    void SetMargin(float margin_mm)
    {
        if(std::fabs(margin_mm - margin_) < 0.5f)
        {
            return;
        }
        margin_ = std::max(0.0f, margin_mm);
        SetRoom(room_);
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
    float      room_ = kRoomDefaultWidthMm;
    float      margin_ = 0.0f;
};

/* A slider row for a size in mm. */
EffectDoubleSliderRow* MmRow(QWidget* parent, const QString& caption, double min, double max, double value,
                             bool beside_wall_rows = true)
{
    EffectDoubleSliderRow* row = new EffectDoubleSliderRow(parent);
    row->setCaptionText(caption);
    row->adoptExistingSpin(new LengthSpin(row));
    row->configure(min, max, value, 0, 1.0);
    /* A gap where the wall rows have their picker, so every slider on the card starts in line. */
    QHBoxLayout* line = beside_wall_rows ? qobject_cast<QHBoxLayout*>(row->layout()) : nullptr;
    if(line)
    {
        line->insertSpacing(1, WallPickerWidth() + line->spacing());
    }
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
    label->setMinimumWidth(EffectDoubleSliderRow::kCaptionWidth);
    label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    h->addWidget(label);
    field->setParent(row);
    /* Long choices ("Lying flat, facing up ...") must not set the page width; the list shows them whole. */
    if(QComboBox* combo = qobject_cast<QComboBox*>(field))
    {
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(18);
    }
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

float SetupWizardStripSpan(const SetupWizardStripCorner& a, const SetupWizardStripCorner& b)
{
    return std::sqrt((b.x_mm - a.x_mm) * (b.x_mm - a.x_mm) + (b.y_mm - a.y_mm) * (b.y_mm - a.y_mm)
                     + (b.z_mm - a.z_mm) * (b.z_mm - a.z_mm));
}

std::vector<int> SetupWizardStripCornerLeds(const SetupWizardStrip& strip, int led_count)
{
    const size_t n = strip.corners.size();
    std::vector<int> leds(n, 0);
    if(n < 2 || led_count < 1)
    {
        return leds;
    }
    const int last_led = led_count - 1;
    /* Distance along the path to each corner. */
    std::vector<float> along(n, 0.0f);
    for(size_t i = 1; i < n; i++)
    {
        along[i] = along[i - 1] + SetupWizardStripSpan(strip.corners[i - 1], strip.corners[i]);
    }
    /* Corners whose LED is known: the ends, and any found by lighting it. */
    std::vector<size_t> known{0};
    leds[0] = 0;
    for(size_t i = 1; i + 1 < n; i++)
    {
        if(strip.corners[i].led >= 0)
        {
            leds[i] = std::clamp(strip.corners[i].led, leds[known.back()], last_led);
            known.push_back(i);
        }
    }
    leds[n - 1] = last_led;
    known.push_back(n - 1);
    /* The rest share out the LEDs between known corners by length. */
    for(size_t k = 0; k + 1 < known.size(); k++)
    {
        const size_t from = known[k];
        const size_t to = known[k + 1];
        const float span = along[to] - along[from];
        for(size_t i = from + 1; i < to; i++)
        {
            const float t = span > 0.0f ? (along[i] - along[from]) / span : (float)(i - from) / (float)(to - from);
            leds[i] = (int)std::lround((float)leds[from] + t * (float)(leds[to] - leds[from]));
        }
    }
    for(size_t i = 1; i < n; i++)
    {
        leds[i] = std::clamp(leds[i], leds[i - 1], last_led);
    }
    return leds;
}

std::vector<Vector3D> SetupWizardStripLeds(const SetupWizardStrip& strip, int led_count)
{
    std::vector<Vector3D> leds;
    if(led_count <= 0 || strip.corners.empty())
    {
        return leds;
    }
    const SetupWizardStripCorner& start = strip.corners.front();
    leds.resize((size_t)led_count, Vector3D{start.x_mm, start.y_mm, start.z_mm});
    const std::vector<int> at = SetupWizardStripCornerLeds(strip, led_count);
    for(size_t k = 0; k + 1 < strip.corners.size(); k++)
    {
        const Vector3D a{strip.corners[k].x_mm, strip.corners[k].y_mm, strip.corners[k].z_mm};
        const Vector3D b{strip.corners[k + 1].x_mm, strip.corners[k + 1].y_mm, strip.corners[k + 1].z_mm};
        const int first = at[k];
        const int last = at[k + 1];
        for(int i = first; i <= last; i++)
        {
            const float t = last > first ? (float)(i - first) / (float)(last - first) : 0.0f;
            leds[(size_t)i] = {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
        }
    }
    return leds;
}

/* One strip on the Strips page: which zone, and its path drawn through the room on view tabs
   (from above, or each wall from inside). The chosen point can be set to the exact mm, and
   each corner's LED is checked by lighting it on the real strip. */
/* A device or screen in its step's list: name, a line about it, Identify (devices) and + / -.
   Added ones are tinted with the system highlight colour; the picked one has the highlight frame. */
class SetupWizardPickRow : public QWidget
{
public:
    SetupWizardPickRow(const QString& title, const QString& subtitle, bool can_place, bool can_identify,
                       QWidget* parent)
        : QWidget(parent)
    {
        setCursor(Qt::PointingHandCursor);
        QHBoxLayout* h = new QHBoxLayout(this);
        h->setContentsMargins(10, 6, 6, 6);
        QVBoxLayout* text = new QVBoxLayout();
        text->setSpacing(0);
        QLabel* name = new QLabel(title, this);
        PluginUiApplyBoldLabel(name);
        more_ = new QLabel(subtitle, this);
        more_->setForegroundRole(QPalette::PlaceholderText);
        more_->setWordWrap(true);
        text->addWidget(name);
        text->addWidget(more_);
        h->addLayout(text, 1);
        identify_ = new QPushButton(QObject::tr("Identify"), this);
        identify_->setCheckable(true);
        identify_->setToolTip(QObject::tr("Light the whole device"));
        toggle_ = PluginTheme::MakeToolButton(PluginTheme::Icon::Add, QString(), this);
        toggle_->setEnabled(can_place);
        identify_->setVisible(can_identify);
        expand_ = new QToolButton(this);
        expand_->setAutoRaise(true);
        expand_->setArrowType(Qt::RightArrow);
        expand_->setToolTip(QObject::tr("Show or hide its settings"));
        h->addWidget(identify_);
        h->addWidget(toggle_);
        h->addWidget(expand_);
        SetPlaced(false);
    }

    QPushButton* Identify() const { return identify_; }
    QToolButton* Toggle() const { return toggle_; }
    QToolButton* Expand() const { return expand_; }
    void SetExpanded(bool open) { expand_->setArrowType(open ? Qt::DownArrow : Qt::RightArrow); }
    void SetSubtitle(const QString& subtitle) { more_->setText(subtitle); }
    std::function<void()> on_click;

    void SetPicked(bool picked)
    {
        picked_ = picked;
        update();
    }
    void SetPlaced(bool placed)
    {
        placed_ = placed;
        toggle_->setIcon(PluginTheme::MakeIcon(placed ? PluginTheme::Icon::Remove : PluginTheme::Icon::Add, palette()));
        toggle_->setToolTip(placed ? QObject::tr("Take it out of the room") : QObject::tr("Place it in the room"));
        expand_->setEnabled(placed);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const QColor base = PluginTheme::TileFill(palette());
        painter.setPen(Qt::NoPen);
        painter.setBrush(base);
        painter.drawRoundedRect(r, PluginTheme::kCardRadius, PluginTheme::kCardRadius);
        if(placed_)
        {
            painter.setBrush(PluginTheme::WithAlpha(PluginTheme::Accent(palette()), 70));
            painter.drawRoundedRect(r, PluginTheme::kCardRadius, PluginTheme::kCardRadius);
        }
        PluginTheme::PaintCardFrame(painter, r, base, picked_, false, palette(), PluginTheme::kCardRadius);
    }
    void mousePressEvent(QMouseEvent* event) override
    {
        QWidget::mousePressEvent(event);
        if(on_click)
        {
            on_click();
        }
    }
    void changeEvent(QEvent* event) override
    {
        QWidget::changeEvent(event);
        if(event->type() == QEvent::PaletteChange)
        {
            SetPlaced(placed_);
        }
    }

private:
    QLabel*      more_ = nullptr;
    QPushButton* identify_ = nullptr;
    QToolButton* toggle_ = nullptr;
    QToolButton* expand_ = nullptr;
    bool picked_ = false;
    bool placed_ = false;
};

/* A plain tile in a card: a bold title, a muted line under it, buttons on the right. The Test
   and Finish steps list what gets placed with these. */
class SetupWizardTileRow : public QWidget
{
public:
    SetupWizardTileRow(const QString& title, const QString& subtitle, QWidget* parent) : QWidget(parent)
    {
        QHBoxLayout* h = new QHBoxLayout(this);
        h->setContentsMargins(10, 6, 6, 6);
        QVBoxLayout* text = new QVBoxLayout();
        text->setSpacing(0);
        QLabel* name = new QLabel(title, this);
        PluginUiApplyBoldLabel(name);
        QLabel* more = new QLabel(subtitle, this);
        more->setForegroundRole(QPalette::PlaceholderText);
        more->setWordWrap(true);
        more->setVisible(!subtitle.isEmpty());
        text->addWidget(name);
        text->addWidget(more);
        h->addLayout(text, 1);
        buttons_ = h;
    }
    void AddButton(QWidget* button) { buttons_->addWidget(button); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(Qt::NoPen);
        painter.setBrush(PluginTheme::TileFill(palette()));
        painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), PluginTheme::kCardRadius,
                                PluginTheme::kCardRadius);
    }

private:
    QHBoxLayout* buttons_ = nullptr;
};

class StripEditor : public PluginCard
{
public:
    StripEditor(SetupWizardDialog* dialog, const SetupWizardStrip& strip, QWidget* parent)
        : PluginCard(parent), dialog_(dialog)
    {
        setTitle(QObject::tr("Strip"));
        QWidget* buttons = new QWidget(this);
        QHBoxLayout* buttons_h = new QHBoxLayout(buttons);
        buttons_h->setContentsMargins(0, 0, 0, 0);
        identify_ = new QPushButton(QObject::tr("Identify"), buttons);
        identify_->setCheckable(true);
        identify_->setToolTip(QObject::tr("Light the strip as a slow rainbow: the colours drift from the first LED towards the last"));
        remove_ = new QPushButton(QObject::tr("Remove"), buttons);
        if(strip.custom_idx >= 0)
        {
            setSubtitle(QObject::tr("Drawn before: Finish updates its custom controller"));
            remove_->setToolTip(QObject::tr("Takes it off this page only: its custom controller stays as it is "
                                            "(delete that in the Custom Controllers list)"));
        }
        buttons_h->addWidget(identify_);
        buttons_h->addWidget(remove_);
        setHeaderWidget(buttons);

        PluginCardSection* which = new PluginCardSection(QObject::tr("Which strip"), this);
        body()->addWidget(which);
        zone_ = new QComboBox(this);
        FillZones(strip.zone);
        which->body()->addWidget(CaptionRow(QObject::tr("Strip"), zone_, which));
        name_ = new QLineEdit(QString::fromStdString(strip.name), this);
        which->body()->addWidget(CaptionRow(QObject::tr("Name"), name_, which));

        /* Where it runs: the points as a row (Start, bends, End), what to do now, then the drawing.
           Clicking the drawing only moves the chosen point; bends are added with a button. */
        PluginCardSection* draw = new PluginCardSection(QObject::tr("Where it runs"), this);
        draw->addHelp(QObject::tr("Pick a point in the row, then click the drawing where it really is (or drag it). "
                                  "Clicking never adds points: press Add a bend for that. Switch view to follow the "
                                  "strip up a wall or over the ceiling."));
        body()->addWidget(draw);
        QHBoxLayout* chips_row = new QHBoxLayout();
        points_layout_ = new QHBoxLayout();
        points_layout_->setSpacing(4);
        chips_row->addLayout(points_layout_);
        add_bend_ = new QPushButton(QObject::tr("Add a bend"), draw);
        add_bend_->setToolTip(QObject::tr("The strip turns a corner: adds a bend before the end"));
        chips_row->addWidget(add_bend_);
        chips_row->addStretch(1);
        draw->body()->addLayout(chips_row);
        now_ = new QLabel(draw);
        now_->setTextFormat(Qt::RichText);
        now_->setWordWrap(true);
        draw->body()->addWidget(now_);
        views_ = new QTabBar(draw);
        views_->setExpanding(false);
        int view_index = 0;
        for(const QString& view : {QObject::tr("From above"), QObject::tr("Front wall"), QObject::tr("Back wall"),
                                   QObject::tr("Left wall"), QObject::tr("Right wall")})
        {
            /* A dot in the wall's colour, the same as its edge on the grid. */
            if(view_index == SetupWizardStripPath::TOP)
            {
                views_->addTab(view);
            }
            else
            {
                QPixmap dot(12, 12);
                dot.fill(Qt::transparent);
                QPainter painter(&dot);
                painter.setRenderHint(QPainter::Antialiasing, true);
                painter.setPen(Qt::NoPen);
                painter.setBrush(SetupWizardStripPath::WallColour(view_index, palette()));
                painter.drawEllipse(QRectF(1, 1, 10, 10));
                painter.end();
                views_->addTab(QIcon(dot), view);
            }
            view_index++;
        }
        snap_ = new QPushButton(QObject::tr("Snap to grid"), draw);
        snap_->setCheckable(true);
        snap_->setChecked(true);
        snap_->setToolTip(QObject::tr("On: points jump to the nearest grid line (every 100 mm, or every metre when "
                                      "the grid is small). Off: points go exactly where you click. The point rows "
                                      "below always take exact numbers."));
        QHBoxLayout* view_row = new QHBoxLayout();
        view_row->addWidget(views_);
        view_row->addStretch(1);
        view_row->addWidget(snap_);
        draw->body()->addLayout(view_row);
        path_ = new SetupWizardStripPath(draw);
        draw->body()->addWidget(path_);
        QObject::connect(snap_, &QPushButton::toggled, path_, &SetupWizardStripPath::SetSnap);

        /* The chosen point: its distances, which LED it is (bends), light it, next point. */
        point_ = new PluginCardSection(QObject::tr("Start"), this);
        point_->addHelp(QObject::tr("Measure from the LED to the walls and floor, or click the drawing."));
        body()->addWidget(point_);
        side_ = dialog_->MakeWallRow(0, point_);
        depth_ = dialog_->MakeWallRow(2, point_);
        up_ = dialog_->MakeWallRow(1, point_);
        AddWallRows(point_->body(), side_, depth_, up_);
        QWidget* bend_led = new QWidget(point_);
        QHBoxLayout* bend_h = new QHBoxLayout(bend_led);
        bend_h->setContentsMargins(0, 0, 0, 0);
        back_ = new QPushButton(QStringLiteral("◀"), bend_led);
        forward_ = new QPushButton(QStringLiteral("▶"), bend_led);
        back_->setToolTip(QObject::tr("The bend is one LED earlier"));
        forward_->setToolTip(QObject::tr("The bend is one LED later"));
        led_label_ = new QLabel(bend_led);
        led_label_->setMinimumWidth(led_label_->fontMetrics().horizontalAdvance(QStringLiteral("LED 0000")) + 8);
        led_label_->setAlignment(Qt::AlignCenter);
        bend_h->addWidget(back_);
        bend_h->addWidget(led_label_);
        bend_h->addWidget(forward_);
        bend_h->addStretch(1);
        bend_row_ = CaptionRow(QObject::tr("LED at the bend"), bend_led, point_);
        point_->body()->addWidget(bend_row_);
        light_ = new QPushButton(QObject::tr("Light its LED"), point_);
        light_->setCheckable(true);
        light_->setToolTip(QObject::tr("Shows that LED on the dimmed strip, so you can see where it is"));
        remove_bend_ = new QPushButton(QObject::tr("Remove this bend"), point_);
        next_point_ = new QPushButton(point_);
        QHBoxLayout* light_row = new QHBoxLayout();
        light_row->addWidget(light_);
        light_row->addWidget(remove_bend_);
        light_row->addStretch(1);
        light_row->addWidget(next_point_);
        point_->body()->addLayout(light_row);

        /* Put the strip in, then wire up. */
        SetupWizardStrip start = strip;
        start.zone = ZoneIndex();
        path_->SetContext(dialog_->Result());
        path_->SetLedCount(LedCount());
        if(start.corners.size() < 2)
        {
            start.corners = DefaultCorners();
        }
        path_->SetStrip(start);
        Refresh();

        QObject::connect(views_, &QTabBar::currentChanged, path_, &SetupWizardStripPath::SetView);
        QObject::connect(zone_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
            identify_->setChecked(false);
            light_->setChecked(false);
            if(const SetupWizardZone* zone = CurrentZone())
            {
                name_->setText(QString::fromStdString(zone->name));
            }
            SetupWizardStrip s = path_->Strip();
            for(SetupWizardStripCorner& c : s.corners)
            {
                c.led = -1;
            }
            path_->SetLedCount(LedCount());
            path_->SetStrip(s);
            Refresh();
            dialog_->UpdateSketch();
        });
        for(WallDistanceRow* row : {side_, depth_, up_})
        {
            row->OnChange(this, [this]() { MoveChosenPoint(); });
        }
        QObject::connect(identify_, &QPushButton::toggled, this, [this](bool on) {
            dialog_->Light(identify_, on, Ctrl(), Zone(), -1);
        });
        QObject::connect(light_, &QPushButton::toggled, this, [this](bool on) {
            on ? ShowLed() : dialog_->Light(light_, false, -1, -1, -1);
        });
        QObject::connect(path_, &SetupWizardStripPath::Changed, this, [this]() {
            Refresh();
            ShowLed();
            dialog_->UpdateSketch();
        });
        QObject::connect(path_, &SetupWizardStripPath::SelectedChanged, this, [this]() { Chosen(); });
        QObject::connect(add_bend_, &QPushButton::clicked, this, [this]() { AddBend(); });
        QObject::connect(back_, &QPushButton::clicked, this, [this]() { StepLed(path_->Selected(), -1); });
        QObject::connect(forward_, &QPushButton::clicked, this, [this]() { StepLed(path_->Selected(), 1); });
        QObject::connect(remove_bend_, &QPushButton::clicked, this, [this]() {
            SetupWizardStrip strip = path_->Strip();
            const int corner = path_->Selected();
            if(corner > 0 && corner + 1 < (int)strip.corners.size())
            {
                strip.corners.erase(strip.corners.begin() + corner);
                path_->SetStrip(strip);
                path_->SetSelected(corner - 1);
                Chosen();
                dialog_->UpdateSketch();
            }
        });
        QObject::connect(next_point_, &QPushButton::clicked, this, [this]() { path_->SetSelected(path_->Selected() + 1); });
    }

    QPushButton* RemoveButton() const { return remove_; }

    /* The strip picker: likely strips, or every line-shaped zone when asked; the zone already
       picked always stays. Items hold the zone's index. */
    void FillZones(int keep)
    {
        const QSignalBlocker block(zone_);
        zone_->clear();
        const std::vector<SetupWizardZone>& zones = dialog_->Zones();
        for(int i = 0; i < (int)zones.size(); i++)
        {
            const SetupWizardZone& z = zones[(size_t)i];
            if(z.likely || dialog_->ShowAllZones() || i == keep)
            {
                zone_->addItem(QObject::tr("%1 (%2 LEDs)").arg(QString::fromStdString(z.name)).arg(z.led_count), i);
            }
        }
        zone_->setCurrentIndex(std::max(0, zone_->findData(keep)));
    }
    int ZoneIndex() const { return zone_->currentData().isValid() ? zone_->currentData().toInt() : -1; }

    SetupWizardStrip Strip() const
    {
        SetupWizardStrip strip = path_->Strip();
        strip.zone = ZoneIndex();
        strip.name = name_->text().trimmed().toStdString();
        return strip;
    }

    /* Room size, seat and screens changed on another page. */
    void SetContext(const SetupWizardState& state)
    {
        path_->SetContext(state);
        Refresh(false);
    }

private:
    QString PointName(int corner, int count) const
    {
        return corner == 0 ? QObject::tr("Start") : corner + 1 == count ? QObject::tr("End") : QObject::tr("Bend %1").arg(corner);
    }

    /* A point was chosen (in the row or on the drawing): light its LED on the real strip. */
    void Chosen()
    {
        if(!light_->isChecked())
        {
            light_->setChecked(true); /* lights it */
        }
        else
        {
            ShowLed();
        }
        Refresh();
    }

    /* A bend before the end, halfway between the point before it and the end, LED halfway too. */
    void AddBend()
    {
        SetupWizardStrip s = path_->Strip();
        const size_t n = s.corners.size();
        if(n < 2)
        {
            return;
        }
        const std::vector<int> leds = SetupWizardStripCornerLeds(s, LedCount());
        const SetupWizardStripCorner& a = s.corners[n - 2];
        const SetupWizardStripCorner& z = s.corners[n - 1];
        SetupWizardStripCorner bend;
        bend.x_mm = (a.x_mm + z.x_mm) * 0.5f;
        bend.y_mm = (a.y_mm + z.y_mm) * 0.5f;
        bend.z_mm = (a.z_mm + z.z_mm) * 0.5f;
        bend.led = leds.size() >= n ? (leds[n - 2] + leds[n - 1]) / 2 : -1;
        s.corners.insert(s.corners.begin() + (long)(n - 1), bend);
        path_->SetStrip(s);
        path_->SetSelected((int)n - 1);
        Chosen();
        dialog_->UpdateSketch();
    }

    const SetupWizardZone* CurrentZone() const
    {
        const int i = ZoneIndex();
        return (i >= 0 && i < (int)dialog_->Zones().size()) ? &dialog_->Zones()[(size_t)i] : nullptr;
    }
    int Ctrl() const { return CurrentZone() ? CurrentZone()->ctrl_idx : -1; }
    int Zone() const { return CurrentZone() ? CurrentZone()->zone_idx : -1; }
    int LedCount() const { return CurrentZone() ? CurrentZone()->led_count : 0; }

    /* A first guess: a metre across the room at desk height, in front of where you sit. */
    std::vector<SetupWizardStripCorner> DefaultCorners() const
    {
        const SetupWizardState r = dialog_->Result();
        const float half = std::min(500.0f, r.width_mm * 0.5f);
        SetupWizardStripCorner a;
        a.x_mm = r.width_mm * 0.5f - half;
        a.y_mm = std::min(750.0f, r.height_mm);
        a.z_mm = std::max(0.0f, r.seat_z_mm - 400.0f);
        SetupWizardStripCorner z = a;
        z.x_mm = r.width_mm * 0.5f + half;
        return {a, z};
    }

    void ShowLed()
    {
        if(!light_->isChecked())
        {
            return;
        }
        const std::vector<int> leds = SetupWizardStripCornerLeds(path_->Strip(), LedCount());
        const int corner = path_->Selected();
        if(corner >= 0 && corner < (int)leds.size())
        {
            dialog_->Light(light_, true, Ctrl(), Zone(), leds[(size_t)corner]);
        }
    }

    /* Step the LED at a bend; the bends either side stay put. */
    void StepLed(int corner, int step)
    {
        SetupWizardStrip s = path_->Strip();
        const std::vector<int> leds = SetupWizardStripCornerLeds(s, LedCount());
        if(corner <= 0 || corner + 1 >= (int)leds.size())
        {
            return;
        }
        const int lo = leds[(size_t)corner - 1];
        const int hi = leds[(size_t)corner + 1];
        s.corners[(size_t)corner].led = std::clamp(leds[(size_t)corner] + step, lo, hi);
        path_->SetStrip(s);
        path_->SetSelected(corner);
        Refresh();
        ShowLed();
        dialog_->UpdateSketch();
    }

    /* The chosen point's mm rows were changed. */
    void MoveChosenPoint()
    {
        if(syncing_)
        {
            return;
        }
        SetupWizardStrip s = path_->Strip();
        const int corner = path_->Selected();
        if(corner < 0 || corner >= (int)s.corners.size())
        {
            return;
        }
        SetupWizardStripCorner& c = s.corners[(size_t)corner];
        c.x_mm = side_->Position(dialog_->RoomWidth());
        c.z_mm = depth_->Position(dialog_->RoomDepth());
        c.y_mm = up_->Position(dialog_->RoomHeight());
        path_->SetStrip(s);
        Refresh(false);
        dialog_->UpdateSketch();
    }

    /* The row of points (Start, bends, End), what to do now, and the chosen point's section. The
       mm rows are filled only when the point was picked or moved on the drawing, not while typed in
       (that would swap which wall they measure from mid-edit). */
    void Refresh(bool fill_rows = true)
    {
        const SetupWizardStrip& s = path_->Strip();
        const int n = (int)s.corners.size();
        if((int)points_.size() != n)
        {
            for(QPushButton* chip : points_)
            {
                chip->deleteLater();
            }
            points_.clear();
            for(int i = 0; i < n; i++)
            {
                QPushButton* chip = new QPushButton(this);
                chip->setCheckable(true);
                const int corner = i;
                QObject::connect(chip, &QPushButton::clicked, this, [this, corner]() {
                    path_->SetSelected(corner);
                    Chosen();
                });
                points_layout_->addWidget(chip);
                points_.push_back(chip);
            }
        }
        const std::vector<int> leds = SetupWizardStripCornerLeds(s, LedCount());
        const int corner = path_->Selected();
        for(int i = 0; i < n; i++)
        {
            points_[(size_t)i]->setText(PointName(i, n));
            points_[(size_t)i]->setChecked(i == corner);
        }
        const bool start = corner == 0;
        const bool end = corner == n - 1;
        const QString name = PointName(corner, n);
        const QString led = corner >= 0 && corner < (int)leds.size() ? QObject::tr("LED %1").arg(leds[(size_t)corner]) : QString();
        if(start)
        {
            now_->setText(QObject::tr("<b>Now: the start.</b> Its first LED is lit on your strip. Find that LED, then "
                                      "click the drawing where it is, or measure it below. On a wall? Pick the wall's "
                                      "tab first. Done? Press <b>Next point</b>."));
        }
        else if(end)
        {
            now_->setText(QObject::tr("<b>Now: the end.</b> Its last LED is lit on your strip. Click the drawing where "
                                      "it is, or measure it below. Does the strip turn a corner on the way? Press "
                                      "<b>Add a bend</b>."));
        }
        else
        {
            now_->setText(QObject::tr("<b>Now: %1.</b> Press ◀ ▶ below until the lit LED sits right on the corner of "
                                      "the strip, then click the drawing where that corner is, or measure it below.")
                              .arg(name));
        }
        point_->setTitle(QObject::tr("%1: where is it?").arg(name));
        bend_row_->setVisible(!start && !end);
        led_label_->setText(led);
        remove_bend_->setVisible(!start && !end);
        next_point_->setVisible(!end);
        next_point_->setText(QObject::tr("Next point: %1").arg(PointName(corner + 1, n)));
        if(fill_rows && corner >= 0 && corner < n)
        {
            const SetupWizardStripCorner& c = s.corners[(size_t)corner];
            syncing_ = true;
            side_->SetPosition(c.x_mm, dialog_->RoomWidth());
            depth_->SetPosition(c.z_mm, dialog_->RoomDepth());
            up_->SetPosition(c.y_mm, dialog_->RoomHeight());
            syncing_ = false;
        }
    }

    SetupWizardDialog*    dialog_;
    QComboBox*            zone_ = nullptr;
    QLineEdit*            name_ = nullptr;
    QPushButton*          identify_ = nullptr;
    QPushButton*          remove_ = nullptr;
    QTabBar*              views_ = nullptr;
    QPushButton*          snap_ = nullptr;
    SetupWizardStripPath* path_ = nullptr;
    WallDistanceRow*      side_ = nullptr;
    WallDistanceRow*      depth_ = nullptr;
    WallDistanceRow*      up_ = nullptr;
    QPushButton*          light_ = nullptr;
    QHBoxLayout*          points_layout_ = nullptr;
    std::vector<QPushButton*> points_;
    QPushButton*          add_bend_ = nullptr;
    QLabel*               now_ = nullptr;
    PluginCardSection*    point_ = nullptr;
    QWidget*              bend_row_ = nullptr;
    QPushButton*          back_ = nullptr;
    QPushButton*          forward_ = nullptr;
    QLabel*               led_label_ = nullptr;
    QPushButton*          remove_bend_ = nullptr;
    QPushButton*          next_point_ = nullptr;
    bool                  syncing_ = false;
};

static QLabel* Wrapped(const QString& text, QWidget* parent)
{
    QLabel* label = new QLabel(text, parent);
    label->setWordWrap(true);
    return label;
}

/* A step's reminder: what to do, as a short bullet list. */
static QLabel* Steps(const QStringList& items, QWidget* parent)
{
    QString html = QStringLiteral("<b>") + QObject::tr("What to do") + QStringLiteral("</b><ul style=\"-qt-list-indent:1; margin-top:2px;\">");
    for(const QString& item : items)
    {
        html += QStringLiteral("<li>") + item.toHtmlEscaped() + QStringLiteral("</li>");
    }
    QLabel* label = new QLabel(html + QStringLiteral("</ul>"), parent);
    label->setTextFormat(Qt::RichText);
    label->setWordWrap(true);
    return label;
}

namespace
{
/* The Devices and Screens steps: a titled card with a short list that scrolls on its own (so the
   picked one's settings stay just below), then a "Settings" divider. */
/* A card listing devices or screens; each row's settings open right under it (Fold). */
struct PickList
{
    PluginCard*  card = nullptr;
    QVBoxLayout* rows = nullptr;
};
} // namespace

static PickList MakePickList(QWidget* page, QVBoxLayout* v, const QString& title)
{
    PickList made;
    made.card = new PluginCard(page);
    made.card->setTitle(title);
    made.rows = new QVBoxLayout();
    made.rows->setContentsMargins(0, 0, 0, 0);
    made.rows->setSpacing(4);
    made.card->body()->addLayout(made.rows);
    v->addWidget(made.card);
    return made;
}

/* Holds a row's settings card under the row, set in a little so it reads as the row's. */
static QWidget* Fold(QWidget* settings, QWidget* parent)
{
    QWidget* fold = new QWidget(parent);
    QVBoxLayout* v = new QVBoxLayout(fold);
    v->setContentsMargins(18, 0, 0, 8);
    v->addWidget(settings);
    settings->show();
    fold->hide();
    return fold;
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
    g_units = std::clamp(state_.units, (int)SETUP_WIZARD_MM, (int)SETUP_WIZARD_INCHES);
    setWindowTitle(tr("Setup wizard"));
    setWindowFlags(windowFlags() | Qt::WindowMinMaxButtonsHint);
    setSizeGripEnabled(true);

    QVBoxLayout* outer = new QVBoxLayout(this);
    /* The steps across the top, so the pages and the 3D view get the full width. */
    steps_ = new SetupWizardStepBar({tr("Room"), tr("Where you sit"), tr("Screens"), tr("Devices"), tr("Strips"),
                                     tr("Test"), tr("Finish")},
                                    this);
    outer->addWidget(steps_);
    connect(steps_, &SetupWizardStepBar::StepClicked, this, [this](int step) { GoTo(step); });
    QHBoxLayout* body = new QHBoxLayout();
    outer->addLayout(body, 1);

    pages_ = new QStackedWidget(this);
    pages_->addWidget(BuildRoomPage());
    pages_->addWidget(BuildSeatPage());
    pages_->addWidget(BuildScreensPage());
    pages_->addWidget(BuildDevicesPage());
    pages_->addWidget(BuildStripsPage());
    pages_->addWidget(BuildTestPage());
    pages_->addWidget(BuildFinishPage());
    if(state_.devices_only)
    {
        setWindowTitle(tr("Add with wizard"));
        first_page_ = PAGE_DEVICES;
        steps_->SetHidden(PAGE_STRIPS, true);
        for(int i = 0; i < first_page_; i++)
        {
            steps_->SetHidden(i, true);
        }
    }
    else if(state_.new_room)
    {
        setWindowTitle(tr("Set up room \"%1\"").arg(QString::fromStdString(state_.room_name)));
    }
    /* Pages never scroll sideways: they are as wide as their widest card needs, and the 3D view
       beside them takes the rest. The divider between them can be dragged. */
    int page_width = 0;
    for(int i = 0; i < pages_->count(); i++)
    {
        QWidget* page = pages_->widget(i);
        if(QScrollArea* scroll = qobject_cast<QScrollArea*>(page))
        {
            scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            if(scroll->widget())
            {
                page_width = std::max(page_width, scroll->widget()->minimumSizeHint().width()
                                                      + scroll->verticalScrollBar()->sizeHint().width()
                                                      + 2 * scroll->frameWidth());
            }
        }
        else
        {
            page_width = std::max(page_width, page->minimumSizeHint().width());
        }
    }
    pages_->setMinimumWidth(page_width);
    QSplitter* split = new QSplitter(Qt::Horizontal, this);
    split->setChildrenCollapsible(false);
    front_ = new QStackedWidget(this);
    front_->addWidget(pages_);
    howto_ = new SetupWizardHowTo(this);
    QScrollArea* howto_scroll = new QScrollArea(this);
    howto_scroll->setWidgetResizable(true);
    howto_scroll->setFrameShape(QFrame::NoFrame);
    howto_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    howto_scroll->setWidget(howto_);
    front_->addWidget(howto_scroll);
    split->addWidget(front_);
    body->addWidget(split, 1);

    QWidget* view_box = new QWidget(split);
    QVBoxLayout* view_column = new QVBoxLayout(view_box);
    view_column->setContentsMargins(0, 0, 0, 0);
    view_ = new LEDViewport3D(this);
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
    split->addWidget(view_box);
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 1);

    /* Units can be picked from the start and changed any time; lengths are still kept in mm. */
    QHBoxLayout* bottom = new QHBoxLayout();
    QLabel* units_label = new QLabel(tr("Measure in"), this);
    units_ = new QComboBox(this);
    units_->addItem(tr("Millimetres (mm)"), (int)SETUP_WIZARD_MM);
    units_->addItem(tr("Centimetres (cm)"), (int)SETUP_WIZARD_CM);
    units_->addItem(tr("Inches (in)"), (int)SETUP_WIZARD_INCHES);
    units_->setCurrentIndex(std::max(0, units_->findData(g_units)));
    units_->setToolTip(tr("What the wizard shows and takes lengths in"));
    units_label->setBuddy(units_);
    bottom->addWidget(units_label);
    bottom->addWidget(units_);
    bottom->addStretch(1);
    QDialogButtonBox* buttons = new QDialogButtonBox(this);
    back_ = buttons->addButton(tr("Back"), QDialogButtonBox::ActionRole);
    next_ = buttons->addButton(tr("Next"), QDialogButtonBox::ActionRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    bottom->addWidget(buttons);
    outer->addLayout(bottom);
    connect(units_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        SetUnits(units_->currentData().toInt());
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    /* Steps hidden in "Add with wizard" are skipped. */
    auto step = [this](int dir) {
        if(dir > 0 && return_to_ >= 0)
        {
            GoTo(return_to_, false);
            return;
        }
        int page = pages_->currentIndex() + dir;
        while(page > first_page_ && page < pages_->count() - 1 && steps_->IsHidden(page))
        {
            page += dir;
        }
        GoTo(page, dir > 0);
    };
    connect(back_, &QPushButton::clicked, this, [this, step]() {
        /* Back from a step's page shows its how-to again first, so the picture can be looked at again. */
        const int page = pages_->currentIndex();
        if(!howto_showing_ && HasHowTo(page))
        {
            howto_showing_ = true;
            howto_->SetKind(page);
            front_->setCurrentIndex(1);
            back_->setEnabled(page > first_page_);
            return;
        }
        step(-1);
    });
    connect(next_, &QPushButton::clicked, this, [this, step]() {
        if(howto_showing_)
        {
            /* Past the how-to: the step's own page. */
            howto_showing_ = false;
            front_->setCurrentIndex(0);
            back_->setEnabled(true);
            return;
        }
        if(pages_->currentIndex() == pages_->count() - 1)
        {
            accept();
            return;
        }
        step(1);
    });

    GoTo(first_page_);

    /* Wide enough for the pages and a useful 3D view, but never bigger than the screen. */
    QSize want = minimumSizeHint().expandedTo(QSize(page_width + 640, 660));
    if(QScreen* screen = (parentWidget() ? parentWidget()->window()->screen() : this->screen()))
    {
        want = want.boundedTo(screen->availableGeometry().size() - QSize(40, 60));
    }
    resize(want);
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
    /* Scrolling a page must not turn the box under the mouse. */
    PluginUiGuardWheelIn(this);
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
    framed_size_[0] = RoomWidth();
    framed_size_[1] = RoomDepth();
    framed_size_[2] = RoomHeight();
    Bounds3D room;
    room.Add({0.0f, 0.0f, 0.0f});
    room.Add({RoomWidth() / scale, RoomHeight() / scale, RoomDepth() / scale});
    view_->FrameBox(room, {room.hi.x * 0.5f, room.hi.y * 0.4f, room.hi.z * 0.5f}, 65.0f, 30.0f, 0.95f);
}

void SetupWizardDialog::done(int result)
{
    if(sketch_timer_)
    {
        sketch_timer_->stop();
    }
    if(sweep_timer_)
    {
        sweep_timer_->stop();
    }
    light_owner_ = nullptr;
    if(light_)
    {
        light_(-1, -1, -1);
    }
    QDialog::done(result);
}

void SetupWizardDialog::Light(QPushButton* owner, bool on, int ctrl, int zone, int led)
{
    if(on || owner == light_owner_)
    {
        StopWave();
    }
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

void SetupWizardDialog::LightKeys(QPushButton* owner, bool on, const std::vector<LedKey>& keys)
{
    if(on)
    {
        if(light_owner_ && light_owner_ != owner)
        {
            QSignalBlocker block(light_owner_);
            light_owner_->setChecked(false);
        }
        light_owner_ = owner;
        StartWave(keys, false);
    }
    else if(owner == light_owner_)
    {
        light_owner_ = nullptr;
        StopWave();
        if(light_)
        {
            light_(-1, -1, -1);
        }
    }
}

void SetupWizardDialog::StartWave(const std::vector<LedKey>& keys, bool in_view)
{
    wave_index_.clear();
    for(const LedKey& key : keys)
    {
        wave_index_.emplace(key, (int)wave_index_.size());
    }
    wave_count_ = (int)wave_index_.size();
    wave_in_view_ = in_view;
    sweep_started_ms_ = QDateTime::currentMSecsSinceEpoch();
    if(sweep_timer_)
    {
        sweep_timer_->start();
    }
    PaintSweepFrame();
}

void SetupWizardDialog::StopWave()
{
    if(wave_count_ == 0)
    {
        return;
    }
    wave_index_.clear();
    wave_count_ = 0;
    if(sweep_timer_ && sweep_axis_ < 0)
    {
        sweep_timer_->stop();
    }
}

float SetupWizardDialog::RoomWidth() const  { return room_w_ ? (float)room_w_->value() : state_.width_mm; }
float SetupWizardDialog::RoomDepth() const  { return room_d_ ? (float)room_d_->value() : state_.depth_mm; }
float SetupWizardDialog::RoomHeight() const { return room_h_ ? (float)room_h_->value() : state_.height_mm; }

WallDistanceRow* SetupWizardDialog::MakeWallRow(int axis, QWidget* parent)
{
    /* Each row is a distance to one wall ("Distance to [left wall]"), not a size across the room. */
    static const char* const captions[] = {QT_TR_NOOP("Distance to"), QT_TR_NOOP("Distance to"), QT_TR_NOOP("Distance to")};
    static const char* const near_walls[] = {QT_TR_NOOP("left wall (X)"), QT_TR_NOOP("floor (Y)"), QT_TR_NOOP("front wall (Z)")};
    static const char* const far_walls[] = {QT_TR_NOOP("right wall (X)"), QT_TR_NOOP("ceiling (Y)"), QT_TR_NOOP("back wall (Z)")};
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
    v->addWidget(Steps({tr("The front wall is the one you face at your screen; the back wall is behind you."),
                        tr("Width (X): how wide the room is. Left wall to right wall, along the floor."),
                        tr("Depth (Z): how long the room is. Front wall to the wall behind you, along the floor."),
                        tr("Height (Y): how tall the room is. Floor to ceiling."),
                        tr("Rough is fine to start; every number can be fine-tuned later.")},
                       page));
    v->addWidget(Wrapped(state_.new_room
                             ? tr("This sets up the new room \"%1\". It is made when you press Finish.")
                                   .arg(QString::fromStdString(state_.room_name))
                             : tr("This sets up room \"%1\". Nothing changes until you press Finish.")
                                   .arg(QString::fromStdString(state_.room_name)),
                         page));
    PluginCard* card = new PluginCard(page);
    card->setTitle(tr("Room size"));
    card->setSubtitle(tr("Width (X) left to right, depth (Z) front to back, height (Y) floor to ceiling"));
    /* One scale for all three, so the sliders compare: a longer wall sits further along. */
    const double room_max = 10000.0;
    EffectDoubleSliderRow* w = MmRow(card, tr("Width (X)"), 100.0, room_max, state_.width_mm, false);
    EffectDoubleSliderRow* d = MmRow(card, tr("Depth (Z)"), 100.0, room_max, state_.depth_mm, false);
    EffectDoubleSliderRow* h = MmRow(card, tr("Height (Y)"), 100.0, room_max, state_.height_mm, false);
    w->setToolTip(tr("How wide the room is: left wall to right wall, along the floor"));
    d->setToolTip(tr("How long the room is: front wall to back wall, along the floor"));
    h->setToolTip(tr("How tall the room is: floor to ceiling"));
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
    v->addWidget(Steps({tr("Sit the way you normally do."),
                        tr("Measure from the spot between your eyes."),
                        tr("Side to side: to whichever side wall is easier."),
                        tr("Front to back: straight ahead to the front wall."),
                        tr("Height: down to the floor."),
                        tr("Lighting effects are aimed at this point.")},
                       page));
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
    v->addWidget(Steps({tr("Press + on each screen you want; its settings open right under it. The arrow opens or closes them."),
                        tr("Screen size: the width and height of the lit area, not the frame."),
                        tr("Find the middle of the screen. Measure from that point, not the edges: to a side wall, "
                           "to the front wall, and down to the floor."),
                        tr("Angled screen, like a second monitor? Measure its left end and right end to the front "
                           "wall; the turn is worked out. Face me does the reverse: it gives you the two distances."),
                        tr("Each screen becomes a display plane for Screen Mirror (Ambilight).")},
                       page));
    const PickList list = MakePickList(page, v, tr("Your screens"));
    screen_list_card_ = list.card;
    screen_hint_ = Wrapped(QString(), page);
    screen_hint_->hide();
    v->addWidget(screen_hint_);
    for(const SetupWizardScreen& screen : state_.screens)
    {
        ScreenUi ui;
        ui.name = screen.name;
        ui.on = screen.use;
        PluginCard* card = new PluginCard(page);
        ui.card = card;
        card->setTitle(tr("Settings"));
        ui.row = new SetupWizardPickRow(QString::fromStdString(screen.name),
                                        tr("%1 × %2").arg(SetupWizardLengthText(screen.width_mm),
                                                          SetupWizardLengthText(screen.height_mm)),
                                        true, false, list.rows->parentWidget());
        ui.row->SetPlaced(ui.on);
        list.rows->addWidget(ui.row);
        const int screen_index = (int)screen_ui_.size();
        auto by_hand = [this, screen_index]() {
            ScreenUi& s = screen_ui_[(size_t)screen_index];
            if(s.on)
            {
                s.open = !s.open;
                s.manual = s.open;
            }
            if(s.open)
            {
                CloseAutoOpened(-1, screen_index);
            }
            PickScreen(screen_index);
        };
        ui.row->on_click = by_hand;
        connect(ui.row->Expand(), &QToolButton::clicked, this, by_hand);
        connect(ui.row->Toggle(), &QToolButton::clicked, this, [this, screen_index]() {
            ScreenUi& s = screen_ui_[(size_t)screen_index];
            s.on = !s.on;
            s.row->SetPlaced(s.on);
            if(s.on)
            {
                s.open = true;
                CloseAutoOpened(-1, screen_index);
            }
            else if(!s.manual)
            {
                s.open = false;
            }
            UpdateScreenCount();
            PickScreen(screen_index);
            UpdateSketch();
        });

        PluginCardSection* picture = new PluginCardSection(tr("Screen size"), card);
        picture->addHelp(tr("The lit area only, not the frame around it."));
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
        where->addHelp(tr("Measure from the middle of the screen, not its edges."));
        card->body()->addWidget(where);
        QLabel* where_note = Wrapped(tr("From the middle of the screen (the centre of the lit area), not its edges."), where);
        where_note->setForegroundRole(QPalette::PlaceholderText);
        where->body()->addWidget(where_note);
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
        /* Facing into the room only: past 90° you would be looking at the back of the screen. */
        turn->configure(-90.0, 90.0, std::clamp(std::remainder(screen.yaw_deg, 360.0f), -90.0f, 90.0f), 0, 1.0);
        FixValueWidth(turn->spinBox());
        turn->setToolTip(tr("Only for a screen angled towards you, like a second monitor. 0° is flat to the front "
                            "wall, facing back into the room. Turning it towards the right wall is plus, towards "
                            "the left wall is minus. Easiest: measure both ends to the front wall below, or press "
                            "Face me to face where you sit."));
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

        /* The turn from two tape measurements: each end of the screen to the front wall. A turn
           towards the right wall brings the right end nearer the wall, so
           sin(turn) = (left - right) / width. It works both ways: a typed turn or Face me fills in
           the two distances, so the screen can be set to match. */
        QLabel* ends_note = Wrapped(tr("Angled screen? From above, measure how far each end of it is from the front "
                                       "wall. The turn is worked out for you. The screen turns about its middle, so "
                                       "moving one end moves the other the opposite way."), where);
        ends_note->setForegroundRole(QPalette::PlaceholderText);
        where->body()->addWidget(ends_note);
        EffectDoubleSliderRow* left_row = MmRow(where, tr("Left end to front wall"), 0.0, 10000.0, 0.0);
        EffectDoubleSliderRow* right_row = MmRow(where, tr("Right end to front wall"), 0.0, 10000.0, 0.0);
        left_row->setToolTip(tr("From the front wall to the left end of the screen, seen from above"));
        right_row->setToolTip(tr("From the front wall to the right end of the screen, seen from above"));
        where->body()->addWidget(left_row);
        where->body()->addWidget(right_row);
        QDoubleSpinBox* left_box = left_row->spinBox();
        QDoubleSpinBox* right_box = right_row->spinBox();
        QDoubleSpinBox* width_box = ui.width;
        std::shared_ptr<bool> syncing = std::make_shared<bool>(false);
        /* How far an end can swing from the middle: half the width, but never through the front wall. */
        auto swing = [this, depth, width_box]() {
            const double z = depth->Position(RoomDepth());
            return std::max(0.0, std::min(std::max(1.0, width_box->value()) * 0.5, z));
        };
        /* The sliders end where the screen can actually go, so a full slider is a full turn. */
        auto fit_ranges = [this, depth, left_row, right_row, swing]() {
            const double z = depth->Position(RoomDepth());
            const double h = swing();
            for(EffectDoubleSliderRow* row : {left_row, right_row})
            {
                row->configure(z - h, z + h, std::clamp(row->spinBox()->value(), z - h, z + h), 0, 1.0);
            }
        };
        auto ends_from_turn = [this, depth, turn_box, left_box, right_box, width_box, syncing, fit_ranges]() {
            if(*syncing)
            {
                return;
            }
            *syncing = true;
            fit_ranges();
            const double z = depth->Position(RoomDepth());
            const double s = std::sin(turn_box->value() * 3.14159265 / 180.0) * width_box->value() * 0.5;
            left_box->setValue(std::round(z + s));
            right_box->setValue(std::round(z - s));
            *syncing = false;
        };
        /* Moving one end turns the screen about its middle (its depth is measured above), so the
           other end moves the opposite way and the turn follows. */
        auto end_moved = [this, depth, turn_box, width_box, syncing, swing](QDoubleSpinBox* moved, QDoubleSpinBox* other,
                                                                            double sign) {
            if(*syncing)
            {
                return;
            }
            *syncing = true;
            const double z = depth->Position(RoomDepth());
            const double half = std::max(1.0, width_box->value()) * 0.5;
            const double h = swing();
            const double offset = std::clamp(moved->value() - z, -h, h);
            if(std::fabs(moved->value() - (z + offset)) > 0.5)
            {
                moved->setValue(z + offset);
            }
            other->setValue(z - offset);
            turn_box->setValue(std::round(std::asin(sign * offset / half) * 180.0 / 3.14159265));
            *syncing = false;
        };
        connect(left_box, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                [end_moved, left_box, right_box]() { end_moved(left_box, right_box, 1.0); });
        connect(right_box, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                [end_moved, left_box, right_box]() { end_moved(right_box, left_box, -1.0); });
        connect(turn_box, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, ends_from_turn);
        connect(width_box, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, ends_from_turn);
        depth->OnChange(this, ends_from_turn);
        ends_from_turn();
        ui.fold = Fold(card, list.rows->parentWidget());
        list.rows->addWidget(ui.fold);

        auto changed = [this]() { UpdateSketch(); };
        connect(ui.width, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this]() { UpdateScreenSizes(); });
        connect(ui.height, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this]() { UpdateScreenSizes(); });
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
        screen_list_card_->hide();
        screen_hint_->setText(tr("No screens found."));
        screen_hint_->show();
    }
    else
    {
        UpdateScreenCount();
        const std::vector<ScreenUi>::const_iterator first_on = std::find_if(
            screen_ui_.cbegin(), screen_ui_.cend(), [](const ScreenUi& s) { return s.on; });
        PickScreen(first_on == screen_ui_.cend() ? 0 : (int)(first_on - screen_ui_.cbegin()));
    }
    v->addStretch(1);
    scroll->setWidget(page);
    return scroll;
}

std::vector<LEDPosition3D> SetupWizardPartLeds(RGBControllerInterface* controller, const std::vector<LEDPosition3D>& all_leds,
                                               int part, int item)
{
    if(!controller || part == SetupWizardDevice::WHOLE)
    {
        return all_leds;
    }
    std::vector<LEDPosition3D> leds;
    for(const LEDPosition3D& led : all_leds)
    {
        unsigned int global = 0;
        if(part == SetupWizardDevice::ZONE
               ? (int)led.zone_idx == item
               : (DeviceLedSender::GlobalLedIndex(controller, led.zone_idx, led.led_idx, &global) && (int)global == item))
        {
            leds.push_back(led);
        }
    }
    return leds;
}

void SetupWizardDeviceSpacing(const SetupWizardDevice& device, float* sx, float* sy, float* sz)
{
    constexpr float kPointMm = 0.01f;
    const bool own = device.shape == SetupWizardDevice::OWN_LAYOUT;
    const bool grid = device.shape == SetupWizardDevice::GRID && device.matrix_cols > 0;
    *sx = own ? 10.0f : grid ? (device.matrix_cols > 1 ? device.width_mm / (device.matrix_cols - 1) : 10.0f) : kPointMm;
    *sy = own ? 10.0f : grid ? (device.matrix_rows > 1 ? device.height_mm / (device.matrix_rows - 1) : 10.0f) : kPointMm;
    *sz = (own || grid) ? 10.0f : kPointMm;
}

std::string SetupWizardPartName(const SetupWizardDevice& device)
{
    RGBControllerInterface* c = device.controller;
    if(!c || device.part == SetupWizardDevice::WHOLE)
    {
        return std::string();
    }
    if(device.part == SetupWizardDevice::ZONE)
    {
        return device.item >= 0 && device.item < (int)c->GetZoneCount() ? c->GetZoneName(device.item) : std::string();
    }
    const std::string led = device.item >= 0 && device.item < (int)c->GetLEDCount() ? c->GetLEDName(device.item)
                                                                                    : std::string();
    return QObject::tr("LED %1").arg(device.item + 1).toStdString() + (led.empty() ? std::string() : ": " + led);
}

/* Global LED range of a zone; empty when there is no such zone. */
static void ZoneLeds(RGBControllerInterface* c, int zone, unsigned int* first, unsigned int* count)
{
    if(!c || zone < 0 || !DeviceLedSender::ZoneRange(c, (unsigned int)zone, first, count))
    {
        *first = 0;
        *count = 0;
    }
}

bool SetupWizardDialog::Held(size_t index, unsigned int led) const
{
    const std::vector<int>& held = state_.devices[index].held_leds;
    return std::find(held.begin(), held.end(), (int)led) != held.end();
}

bool SetupWizardDialog::PartCovers(size_t index, unsigned int led) const
{
    const DeviceUi& ui = device_ui_[index];
    RGBControllerInterface* c = state_.devices[index].controller;
    const int part = ui.part ? ui.part->currentData().toInt() : SetupWizardDevice::WHOLE;
    const int item = ui.item ? ui.item->currentData().toInt() : 0;
    if(part == SetupWizardDevice::WHOLE)
    {
        return true;
    }
    if(part == SetupWizardDevice::ZONE)
    {
        unsigned int first = 0;
        unsigned int count = 0;
        ZoneLeds(c, item, &first, &count);
        return led >= first && led < first + count;
    }
    return (int)led == item;
}

void SetupWizardDialog::AddDevicePart(size_t index)
{
    const SetupWizardDevice& device = state_.devices[index];
    RGBControllerInterface* controller = device.controller;
    const std::vector<DeviceCardUi>::const_iterator card_it = std::find_if(
        device_cards_.cbegin(), device_cards_.cend(),
        [&device](const DeviceCardUi& c) { return device.ctrl_idx >= 0 && c.ctrl_idx == device.ctrl_idx; });
    int card_idx = card_it == device_cards_.cend() ? -1 : (int)(card_it - device_cards_.cbegin());
    if(card_idx < 0)
    {
        /* The device's card: its name, Identify for the whole device, Place, then its parts. */
        DeviceCardUi made;
        made.ctrl_idx = device.ctrl_idx;
        PluginCard* card = new PluginCard(device_rows_->parentWidget());
        made.card = card;
        card->setTitle(tr("Settings"));
        QString subtitle = device.custom_idx >= 0 ? tr("Custom controller, %1 LEDs").arg(device.led_count)
                                                  : tr("%1 LEDs").arg(device.led_count);
        if(!device.in_custom.empty())
        {
            subtitle = tr("%1 LEDs, in custom controller %2: place that instead")
                           .arg(device.led_count).arg(QString::fromStdString(device.in_custom));
        }
        else if(device.placed)
        {
            subtitle += tr(", already placed");
        }
        if(!device.held_by.empty())
        {
            subtitle += tr(", %n in custom controller %1", "", (int)device.held_leds.size())
                            .arg(QString::fromStdString(device.held_by));
        }
        made.on = device.use && device.in_custom.empty();
        made.splittable = controller && device.custom_idx < 0
                          && (controller->GetZoneCount() > 1 || controller->GetLEDCount() > 1);
        /* Pieces: what is placed so far and "Add the next piece" at the top, the pieces below. */
        made.add = new QPushButton(tr("Add the next piece"), card);
        made.add->setToolTip(tr("For a device in two places, like a left and right speaker: place the next zone or "
                                "LED somewhere else, with its own position"));
        made.add->setVisible(made.splittable);
        card->setHeaderWidget(made.add);
        made.status = new QLabel(card);
        made.status->setWordWrap(true);
        made.status->setVisible(made.splittable);
        card->body()->addWidget(made.status);
        made.parts = new QVBoxLayout();
        made.parts->setContentsMargins(0, 0, 0, 0);
        card->body()->addLayout(made.parts);

        made.row = new SetupWizardPickRow(QString::fromStdString(device.name), subtitle, device.in_custom.empty(), true,
                                          device_rows_->parentWidget());
        /* SetLight comes after the pages are built, so light_ is only checked when pressed. */
        made.row->Identify()->setEnabled(device.ctrl_idx >= 0 || device.custom_idx >= 0);
        made.row->SetPlaced(made.on);
        device_rows_->addWidget(made.row);
        made.fold = Fold(card, device_rows_->parentWidget());
        device_rows_->addWidget(made.fold);
        device_cards_.push_back(made);
        card_idx = (int)device_cards_.size() - 1;

        const int ctrl_idx = device.ctrl_idx;
        QPushButton* identify = made.row->Identify();
        const size_t device_index = index;
        connect(identify, &QPushButton::toggled, this, [this, identify, ctrl_idx, card_idx, device_index](bool on) {
            if(on)
            {
                PickDevice(card_idx);
            }
            if(ctrl_idx >= 0)
            {
                Light(identify, on, ctrl_idx, -1, -1);
                return;
            }
            /* A custom controller: its LEDs in its own order, wherever they live. */
            std::vector<LedKey> keys;
            for(const LEDPosition3D& led : state_.devices[device_index].layout)
            {
                unsigned int global = 0;
                if(led.controller && DeviceLedSender::GlobalLedIndex(led.controller, led.zone_idx, led.led_idx, &global))
                {
                    keys.push_back({led.controller, global});
                }
            }
            LightKeys(identify, on, keys);
        });
        /* The row or its arrow opens or closes the settings by hand; they then stay as left. */
        auto by_hand = [this, card_idx]() {
            DeviceCardUi& c = device_cards_[(size_t)card_idx];
            if(c.on)
            {
                c.open = !c.open;
                c.manual = c.open;
            }
            if(c.open)
            {
                CloseAutoOpened(card_idx, -1);
            }
            PickDevice(card_idx);
        };
        made.row->on_click = by_hand;
        connect(made.row->Expand(), &QToolButton::clicked, this, by_hand);
        connect(made.row->Toggle(), &QToolButton::clicked, this, [this, card_idx]() {
            SetDevicePlaced(card_idx, !device_cards_[(size_t)card_idx].on);
        });
        connect(made.add, &QPushButton::clicked, this, [this, card_idx]() {
            const DeviceCardUi& c = device_cards_[card_idx];
            RGBControllerInterface* ctrl = state_.devices[c.uis.front()].controller;
            if(!ctrl)
            {
                return;
            }
            auto covered = [this, &c](unsigned int led) {
                if(Held(c.uis.front(), led))
                {
                    return true;
                }
                for(size_t u : c.uis)
                {
                    if(!device_ui_[u].removed && PartCovers(u, led))
                    {
                        return true;
                    }
                }
                return false;
            };
            /* The next part: the first zone with nothing placed, else the first LED left. */
            int part = -1;
            int item = 0;
            for(unsigned int z = 0; z < ctrl->GetZoneCount() && part < 0 && ctrl->GetZoneCount() > 1; z++)
            {
                unsigned int first = 0;
                unsigned int count = 0;
                ZoneLeds(ctrl, (int)z, &first, &count);
                bool any = count == 0;
                for(unsigned int l = first; l < first + count && !any; l++)
                {
                    any = covered(l);
                }
                if(!any)
                {
                    part = SetupWizardDevice::ZONE;
                    item = (int)z;
                }
            }
            for(unsigned int l = 0; l < ctrl->GetLEDCount() && part < 0; l++)
            {
                if(!covered(l))
                {
                    part = SetupWizardDevice::ONE_LED;
                    item = (int)l;
                }
            }
            if(part < 0)
            {
                return;
            }
            SetupWizardDevice added = state_.devices[c.uis.front()];
            added.layout = added.whole_layout.empty() ? added.layout : added.whole_layout;
            added.placed = false;
            added.use = true;
            added.part = part;
            added.item = item;
            added.shape = SetupWizardDevice::OWN_LAYOUT;
            if(added.facing == SetupWizardDevice::KEEP_TURN)
            {
                added.facing = SetupWizardDevice::FACE_BACK_WALL;
            }
            const SetupWizardState now = Result();
            const SetupWizardDevice& from = now.devices[c.uis.back()];
            added.x_mm = from.x_mm;
            added.y_mm = from.y_mm;
            added.z_mm = from.z_mm;
            state_.devices.push_back(added);
            AddDevicePart(state_.devices.size() - 1);
            RefreshDeviceCard(card_idx);
            UpdateSketch();
        });
    }
    DeviceCardUi& card_ui = device_cards_[card_idx];
    PluginCard* card = card_ui.card;

    DeviceUi ui;
    ui.card = card_idx;
    ui.box = new QWidget(card);
    QVBoxLayout* box = new QVBoxLayout(ui.box);
    box->setContentsMargins(0, 0, 0, 0);

    /* What to place: the whole device, one zone or one LED. */
    ui.part_tile = new PluginCardSection(tr("All in one place?"), ui.box);
    box->addWidget(ui.part_tile);
    ui.part = new QComboBox(ui.part_tile);
    ui.part->addItem(tr("All of it in one spot (most devices)"), (int)SetupWizardDevice::WHOLE);
    if(controller && controller->GetZoneCount() > 1)
    {
        ui.part->addItem(tr("Just one zone of it (like the left speaker)"), (int)SetupWizardDevice::ZONE);
    }
    if(controller && controller->GetLEDCount() > 1)
    {
        ui.part->addItem(tr("Just one LED of it"), (int)SetupWizardDevice::ONE_LED);
    }
    ui.part->setCurrentIndex(std::max(0, ui.part->findData(device.part)));
    ui.item = new QComboBox(ui.part_tile);
    /* Long zone and LED names must not set the page width; the list shows them whole. */
    ui.item->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    ui.item->setMinimumContentsLength(14);
    ui.part_identify = new QPushButton(tr("Identify"), ui.part_tile);
    ui.part_identify->setCheckable(true);
    ui.part_identify->setEnabled(device.ctrl_idx >= 0);
    ui.part_identify->setToolTip(tr("Light just this part"));
    ui.remove = new QPushButton(tr("Remove"), ui.part_tile);
    ui.remove->setToolTip(tr("Take this part out again"));
    QWidget* which = new QWidget(ui.part_tile);
    QHBoxLayout* which_row = new QHBoxLayout(which);
    which_row->setContentsMargins(0, 0, 0, 0);
    which_row->addWidget(ui.item, 1);
    which_row->addWidget(ui.part_identify);
    which_row->addWidget(ui.remove);
    ui.part_tile->body()->addWidget(CaptionRow(tr("Put in the room"), ui.part, ui.part_tile));
    ui.which_row = CaptionRow(tr("Which one"), which, ui.part_tile);
    ui.part_tile->body()->addWidget(ui.which_row);
    ui.part_tile->setVisible(device.custom_idx < 0 && ui.part->count() > 1);
    /* A part already in the scene stays that part; it is only moved and turned. */
    ui.part->setEnabled(!device.placed);
    ui.item->setEnabled(!device.placed);

    ui.shape_tile = new PluginCardSection(tr("Shape"), ui.box);
    box->addWidget(ui.shape_tile);
    ui.shape = new QComboBox(ui.shape_tile);
    ui.shape->addItem(device.placed ? tr("Its own layout (as it is in the scene now)")
                                    : tr("Its own layout (OpenRGB's zones: lines, rings, matrix maps)"));
    ui.shape->addItem(tr("Point (all LEDs in one spot: mouse, bulb, small light)"));
    if(device.matrix_cols > 0)
    {
        ui.shape->addItem(tr("Grid (%1 x %2, keyboard or panel)").arg(device.matrix_cols).arg(device.matrix_rows));
    }
    ui.shape->setCurrentIndex(std::min(device.shape, ui.shape->count() - 1));
    ui.shape_tile->body()->addWidget(CaptionRow(tr("Shape"), ui.shape, ui.shape_tile));

    ui.grid_size = new QWidget(ui.shape_tile);
    QVBoxLayout* size = new QVBoxLayout(ui.grid_size);
    size->setContentsMargins(0, 0, 0, 0);
    EffectDoubleSliderRow* width = MmRow(ui.grid_size, tr("Grid width"), 0.0, 3000.0, device.width_mm);
    EffectDoubleSliderRow* height = MmRow(ui.grid_size, tr("Grid height"), 0.0, 3000.0, device.height_mm);
    ui.width = width->spinBox();
    ui.height = height->spinBox();
    size->addWidget(width);
    size->addWidget(height);
    ui.grid_size->setToolTip(tr("First LED column to last, and first row to last"));
    ui.shape_tile->body()->addWidget(ui.grid_size);

    PluginCardSection* where = new PluginCardSection(tr("Where it is"), ui.box);
    where->addHelp(tr("Measure from its middle, not its edges."));
    box->addWidget(where);
    QLabel* where_note = Wrapped(tr("From the middle of the device, not its edges."), where);
    where_note->setForegroundRole(QPalette::PlaceholderText);
    where->body()->addWidget(where_note);
    ui.side = MakeWallRow(0, where);
    ui.depth = MakeWallRow(2, where);
    ui.up = MakeWallRow(1, where);
    ui.side->SetPosition(device.x_mm, state_.width_mm);
    ui.depth->SetPosition(device.z_mm, state_.depth_mm);
    ui.up->SetPosition(device.y_mm, state_.height_mm);
    AddWallRows(where->body(), ui.side, ui.depth, ui.up);

    ui.facing = new QComboBox(where);
    ui.facing->addItems({tr("Standing, facing the back wall"),
                         tr("Standing, facing the front wall"), tr("Standing, facing the left wall"),
                         tr("Standing, facing the right wall"),
                         tr("Lying flat, facing up (top edge towards the front wall)"),
                         tr("Lying flat, facing down")});
    if(device.placed)
    {
        ui.facing->addItem(tr("Turned as it is now"));
    }
    ui.facing->setCurrentIndex(device.facing);
    where->body()->addWidget(CaptionRow(tr("Facing"), ui.facing, where));
    card_ui.parts->addWidget(ui.box);

    const size_t index_ui = device_ui_.size();
    auto fill_items = [this, index_ui, controller]() {
        DeviceUi& u = device_ui_[index_ui];
        const int part = u.part->currentData().toInt();
        const int keep = u.item->currentData().isValid() ? u.item->currentData().toInt() : state_.devices[index_ui].item;
        QSignalBlocker block(u.item);
        u.item->clear();
        if(!controller || part == SetupWizardDevice::WHOLE)
        {
            u.item->addItem(tr("All %1 LEDs").arg(controller ? controller->GetLEDCount() : 0), 0);
        }
        else if(part == SetupWizardDevice::ZONE)
        {
            for(unsigned int z = 0; z < controller->GetZoneCount(); z++)
            {
                u.item->addItem(tr("%1 (%2 LEDs)").arg(QString::fromStdString(controller->GetZoneName(z)))
                                    .arg(controller->GetZoneLEDsCount(z)), (int)z);
            }
        }
        else
        {
            for(unsigned int l = 0; l < controller->GetLEDCount(); l++)
            {
                const QString name = QString::fromStdString(controller->GetLEDName(l));
                u.item->addItem(name.isEmpty() ? tr("LED %1").arg(l + 1) : tr("LED %1: %2").arg(l + 1).arg(name), (int)l);
            }
        }
        const int at = u.item->findData(keep);
        u.item->setCurrentIndex(std::max(0, at));
    };
    device_ui_.push_back(ui);
    card_ui.uis.push_back(index_ui);
    fill_items();

    auto changed = [this]() { UpdateSketch(); };
    QWidget* grid_size = ui.grid_size;
    grid_size->setVisible(ui.shape->currentIndex() == SetupWizardDevice::GRID);
    connect(ui.shape, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, grid_size](int index) {
        grid_size->setVisible(index == SetupWizardDevice::GRID);
        UpdateSketch();
    });
    connect(ui.part, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, fill_items, card_idx, index_ui]() {
        fill_items();
        /* Start on something nothing else covers. */
        DeviceUi& u = device_ui_[index_ui];
        if(QStandardItemModel* model = qobject_cast<QStandardItemModel*>(u.item->model()))
        {
            RefreshDeviceCard(card_idx);
            for(int r = 0; r < u.item->count(); r++)
            {
                if(model->item(r) && model->item(r)->isEnabled())
                {
                    u.item->setCurrentIndex(r);
                    break;
                }
            }
        }
        RefreshDeviceCard(card_idx);
        UpdateSketch();
    });
    connect(ui.item, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, card_idx, index_ui]() {
        DeviceUi& u = device_ui_[index_ui];
        if(u.part_identify->isChecked())
        {
            u.part_identify->setChecked(false);
        }
        RefreshDeviceCard(card_idx);
        UpdateSketch();
    });
    const int ctrl_idx = device.ctrl_idx;
    QPushButton* part_identify = ui.part_identify;
    connect(part_identify, &QPushButton::toggled, this, [this, part_identify, ctrl_idx, index_ui](bool on) {
        const DeviceUi& u = device_ui_[index_ui];
        const int part = u.part->currentData().toInt();
        const int item = u.item->currentData().toInt();
        Light(part_identify, on, ctrl_idx, part == SetupWizardDevice::ZONE ? item : -1,
              part == SetupWizardDevice::ONE_LED ? item : -1);
    });
    connect(ui.remove, &QPushButton::clicked, this, [this, card_idx, index_ui]() {
        DeviceUi& u = device_ui_[index_ui];
        if(light_owner_ && u.box->isAncestorOf(light_owner_))
        {
            Light(light_owner_, false, -1, -1, -1);
        }
        u.removed = true;
        u.box->hide();
        RefreshDeviceCard(card_idx);
        UpdateSketch();
    });
    connect(ui.facing, QOverload<int>::of(&QComboBox::currentIndexChanged), this, changed);
    connect(ui.height, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, changed);
    connect(ui.width, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, changed);
    for(WallDistanceRow* row : {ui.side, ui.depth, ui.up})
    {
        row->OnChange(this, changed);
    }
    PluginUiGuardWheelIn(device_cards_[(size_t)card_idx].card);
}

void SetupWizardDialog::RefreshDeviceCard(int card_idx)
{
    if(card_idx < 0 || card_idx >= (int)device_cards_.size())
    {
        return;
    }
    const DeviceCardUi& card = device_cards_[card_idx];
    RGBControllerInterface* c = state_.devices[card.uis.front()].controller;
    std::vector<size_t> live;
    for(size_t u : card.uis)
    {
        if(!device_ui_[u].removed)
        {
            live.push_back(u);
        }
    }
    const size_t first = card.uis.front();
    auto covered_by_others = [this, &live, first](size_t self, unsigned int led) {
        if(Held(first, led))
        {
            return true;
        }
        for(size_t u : live)
        {
            if(u != self && PartCovers(u, led))
            {
                return true;
            }
        }
        return false;
    };
    bool any_whole = false;
    for(size_t n = 0; n < live.size(); n++)
    {
        DeviceUi& u = device_ui_[live[n]];
        const int part = u.part->currentData().toInt();
        any_whole = any_whole || part == SetupWizardDevice::WHOLE;
        u.part_tile->setTitle(live.size() > 1 ? tr("Piece %1").arg(n + 1) : tr("All in one place?"));
        /* "Which" (the zone or LED, Identify, Remove) is only for a part. */
        u.which_row->setVisible(part != SetupWizardDevice::WHOLE);
        u.remove->setVisible(n > 0 && !state_.devices[live[n]].placed);
        u.shape_tile->setVisible(state_.devices[live[n]].custom_idx < 0 && part != SetupWizardDevice::ONE_LED);
        /* The whole device can't share the card with other parts; zones and LEDs other parts
           already place can't be picked again. */
        if(QStandardItemModel* model = qobject_cast<QStandardItemModel*>(u.part->model()))
        {
            const int whole = u.part->findData((int)SetupWizardDevice::WHOLE);
            if(whole >= 0 && model->item(whole))
            {
                model->item(whole)->setEnabled(live.size() == 1 && state_.devices[first].held_leds.empty());
            }
        }
        QStandardItemModel* items = qobject_cast<QStandardItemModel*>(u.item->model());
        for(int r = 0; items && c && r < u.item->count(); r++)
        {
            const int item = u.item->itemData(r).toInt();
            bool taken = false;
            if(part == SetupWizardDevice::ZONE)
            {
                unsigned int zone_first = 0;
                unsigned int count = 0;
                ZoneLeds(c, item, &zone_first, &count);
                for(unsigned int l = zone_first; l < zone_first + count && !taken; l++)
                {
                    taken = covered_by_others(live[n], l);
                }
            }
            else if(part == SetupWizardDevice::ONE_LED)
            {
                taken = covered_by_others(live[n], (unsigned int)item);
            }
            if(items->item(r))
            {
                items->item(r)->setEnabled(!taken);
            }
        }
    }

    /* What is placed and what is left. */
    if(!c || !card.splittable)
    {
        return;
    }
    const unsigned int total = c->GetLEDCount() - (unsigned int)state_.devices[first].held_leds.size();
    unsigned int placed = 0;
    for(unsigned int l = 0; l < c->GetLEDCount(); l++)
    {
        placed += (!Held(first, l) && covered_by_others((size_t)-1, l)) ? 1 : 0;
    }
    QStringList left;
    unsigned int left_leds = 0;
    for(unsigned int z = 0; z < c->GetZoneCount(); z++)
    {
        unsigned int zone_first = 0;
        unsigned int count = 0;
        ZoneLeds(c, (int)z, &zone_first, &count);
        unsigned int open = 0;
        for(unsigned int l = zone_first; l < zone_first + count; l++)
        {
            open += covered_by_others((size_t)-1, l) ? 0 : 1;
        }
        if(open == count && count > 0)
        {
            left << QString::fromStdString(c->GetZoneName(z));
        }
        else if(open > 0)
        {
            left_leds += open;
        }
    }
    if(left_leds > 0)
    {
        left << tr("%n more LED(s)", "", (int)left_leds);
    }
    QString status;
    if(!card.on)
    {
        status = tr("Not placed.");
    }
    else if(placed >= total)
    {
        status = any_whole ? tr("Placed as one piece. Most devices are. Only if it sits in two places, like a "
                                "left and right speaker: pick \"Just one zone\" below, then Add the next piece.")
                           : tr("Every piece is placed.");
    }
    else
    {
        status = tr("%1 of %2 LEDs placed. Still to place: %3.").arg(placed).arg(total).arg(left.join(QStringLiteral(", ")));
    }
    if(any_whole && card.on && state_.devices[card.uis.front()].placed)
    {
        status += QStringLiteral(" ") + tr("To place it in pieces, remove it from the scene in the Setup tab first.");
    }
    card.status->setText(status);
    card.add->setEnabled(card.on && !any_whole && placed < total);
}

void SetupWizardDialog::PickDevice(int card)
{
    if(card < 0 || card >= (int)device_cards_.size())
    {
        return;
    }
    if(picked_card_ != card && light_owner_ && picked_card_ >= 0
       && device_cards_[(size_t)picked_card_].card->isAncestorOf(light_owner_))
    {
        QSignalBlocker block(light_owner_);
        light_owner_->setChecked(false);
        Light(light_owner_, false, -1, -1, -1);
    }
    picked_card_ = card;
    for(size_t i = 0; i < device_cards_.size(); i++)
    {
        const DeviceCardUi& c = device_cards_[i];
        c.row->SetPicked((int)i == card);
        c.fold->setVisible(c.open && c.on);
        c.row->SetExpanded(c.open && c.on);
    }
}

void SetupWizardDialog::PickScreen(int screen)
{
    if(screen < 0 || screen >= (int)screen_ui_.size())
    {
        return;
    }
    for(size_t i = 0; i < screen_ui_.size(); i++)
    {
        const ScreenUi& s = screen_ui_[i];
        s.row->SetPicked((int)i == screen);
        s.fold->setVisible(s.open && s.on);
        s.row->SetExpanded(s.open && s.on);
    }
}

void SetupWizardDialog::UpdateScreenCount()
{
    const int added = (int)std::count_if(screen_ui_.begin(), screen_ui_.end(), [](const ScreenUi& s) { return s.on; });
    screen_list_card_->setSubtitle(tr("%1 of %2 added. + adds one and opens its settings under it; − takes it out. The arrow opens or closes the settings.")
                                       .arg(added).arg(screen_ui_.size()));
}

void SetupWizardDialog::UpdateDeviceCount()
{
    const int placed = (int)std::count_if(device_cards_.begin(), device_cards_.end(),
                                          [](const DeviceCardUi& c) { return c.on; });
    device_list_card_->setSubtitle(tr("%1 of %2 placed. + places one and opens its settings under it; − takes it "
                                      "out. The arrow opens or closes the settings. Identify lights just that one.")
                                       .arg(placed).arg(device_cards_.size()));
}

/* Settings that + opened close again when another row opens; ones opened by hand stay. */
void SetupWizardDialog::CloseAutoOpened(int keep_card, int keep_screen)
{
    for(int i = 0; i < (int)device_cards_.size(); i++)
    {
        DeviceCardUi& c = device_cards_[(size_t)i];
        if(i != keep_card && !c.manual)
        {
            c.open = false;
        }
    }
    for(int i = 0; i < (int)screen_ui_.size(); i++)
    {
        ScreenUi& s = screen_ui_[(size_t)i];
        if(i != keep_screen && !s.manual)
        {
            s.open = false;
        }
    }
}

void SetupWizardDialog::SetDevicePlaced(int card, bool on)
{
    DeviceCardUi& c = device_cards_[(size_t)card];
    if(!on && light_owner_ && c.card->isAncestorOf(light_owner_))
    {
        QSignalBlocker block(light_owner_);
        light_owner_->setChecked(false);
        Light(light_owner_, false, -1, -1, -1);
    }
    c.on = on;
    c.row->SetPlaced(on);
    /* + opens its settings under it; − closes them, unless they were opened by hand. */
    if(on)
    {
        c.open = true;
        CloseAutoOpened(card, -1);
    }
    else if(!c.manual)
    {
        c.open = false;
    }
    UpdateDeviceCount();
    PickDevice(card);
    RefreshDeviceCard(card);
    UpdateSketch();
}

QWidget* SetupWizardDialog::BuildDevicesPage()
{
    QScrollArea* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    QWidget* page = new QWidget(scroll);
    QVBoxLayout* v = new QVBoxLayout(page);
    v->addWidget(Steps({tr("Press Identify on a card below: just that device lights up, so you know which it is."),
                        tr("Press + to place it; its settings open right under it. The arrow opens or closes them."),
                        tr("Find the middle of the device. Measure from that point, not its edges: to a side wall (X), "
                           "the floor (Y) and the front wall (Z). Then pick which way it faces."),
                        tr("One device in two places, like speakers? Set Put in the room to Just one zone, then "
                           "Add the next piece for the other one. Most devices don't need this."),
                        tr("LED strips are drawn on the next step."),
                        tr("Fans, GPUs and LEDs in layers or 3D shapes go in as a simple shape here. For an exact "
                           "layout, build them as a custom controller (before or after the wizard) and place that.")},
                       page));
    const PickList list = MakePickList(page, v, tr("Your devices"));
    device_list_card_ = list.card;
    device_rows_ = list.rows;
    device_hint_ = Wrapped(QString(), page);
    device_hint_->hide();
    v->addWidget(device_hint_);
    for(size_t i = 0; i < state_.devices.size(); i++)
    {
        AddDevicePart(i);
    }
    for(int c = 0; c < (int)device_cards_.size(); c++)
    {
        RefreshDeviceCard(c);
    }
    UpdateDeviceCount();
    if(state_.devices.empty())
    {
        device_list_card_->hide();
        device_hint_->setText(tr("OpenRGB has no devices right now."));
        device_hint_->show();
    }
    else
    {
        const std::vector<DeviceCardUi>::const_iterator first_on = std::find_if(
            device_cards_.cbegin(), device_cards_.cend(), [](const DeviceCardUi& c) { return c.on; });
        PickDevice(first_on == device_cards_.cend() ? 0 : (int)(first_on - device_cards_.cbegin()));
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
    v->addWidget(Steps({tr("Press Add a strip and pick which strip it is. Identify lights it up so you can check."),
                        tr("Start: its first LED lights up. Click the drawing where that LED is (or measure it)."),
                        tr("Next point: the end. Its last LED lights up; click where it is."),
                        tr("Does the strip turn a corner? Press Add a bend, move the lit LED onto the corner with ◀ ▶, "
                           "then click where the corner is."),
                        tr("Clicking only moves the chosen point, so you can't add points by mistake. On a wall? Pick "
                           "its tab first."),
                        tr("Strips are optional: skip this step if you have none.")},
                       page));
    strips_layout_ = new QVBoxLayout();
    v->addLayout(strips_layout_);
    QPushButton* add = new QPushButton(tr("Add a strip"), page);
    QHBoxLayout* add_row = new QHBoxLayout();
    add_row->addWidget(add);
    add_row->addStretch(1);
    v->addLayout(add_row);
    /* Only zones that look like strips are listed; the rest are a tick away, so a strip
       OpenRGB names oddly is never lost. */
    const bool any_likely = std::any_of(state_.zones.begin(), state_.zones.end(),
                                        [](const SetupWizardZone& z) { return z.likely; });
    const bool any_other = std::any_of(state_.zones.begin(), state_.zones.end(),
                                       [](const SetupWizardZone& z) { return !z.likely; });
    QCheckBox* show_all = new QCheckBox(tr("My strip isn't listed: show every line of LEDs (fans, rings and more)"), page);
    show_all->setToolTip(tr("Fan rings and other round or layered LEDs come out better built as a custom controller "
                            "than drawn as a strip"));
    show_all->setVisible(any_other);
    v->addWidget(show_all);
    QLabel* none = Wrapped(state_.zones.empty() ? tr("OpenRGB has no strips or light bars right now.")
                                                : tr("No strips or light bars found. If you have one, tick the box above."),
                           page);
    none->setVisible(!any_likely);
    v->addWidget(none);
    add->setEnabled(any_likely);
    connect(show_all, &QCheckBox::toggled, this, [this, add, none, any_likely](bool on) {
        show_all_zones_ = on;
        add->setEnabled(any_likely || (on && !state_.zones.empty()));
        none->setVisible(!any_likely && !on);
        for(StripEditor* editor : strip_editors_)
        {
            editor->FillZones(editor->Strip().zone);
        }
    });
    v->addStretch(1);
    connect(add, &QPushButton::clicked, this, [this]() {
        SetupWizardStrip strip;
        const std::vector<SetupWizardZone>::const_iterator first = std::find_if(
            state_.zones.cbegin(), state_.zones.cend(),
            [this](const SetupWizardZone& z) { return z.likely || show_all_zones_; });
        strip.zone = first == state_.zones.cend() ? 0 : (int)(first - state_.zones.cbegin());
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
    PluginUiGuardWheelIn(editor);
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
    QScrollArea* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    QWidget* page = new QWidget(scroll);
    QVBoxLayout* v = new QVBoxLayout(page);
    finish_title_ = new QLabel(page);
    QFont big = finish_title_->font();
    big.setPointSizeF(big.pointSizeF() * 1.35);
    big.setBold(true);
    finish_title_->setFont(big);
    finish_title_->setWordWrap(true);
    v->addWidget(finish_title_);
    summary_ = Wrapped(QString(), page);
    v->addWidget(summary_);
    finish_cards_ = new QVBoxLayout();
    finish_cards_->setContentsMargins(0, 0, 0, 0);
    v->addLayout(finish_cards_);
    QLabel* note = Wrapped(tr("Anything already in the room is updated, not added twice. You can change it all later in "
                              "the Setup tab.\n\nThe wizard sets up the basic layout. Fans, GPUs and LEDs in layers or "
                              "3D shapes are placed as a simple shape; for an exact layout, build them in the custom "
                              "controller editor and place that in the Setup tab."), page);
    note->setForegroundRole(QPalette::PlaceholderText);
    v->addWidget(note);
    v->addStretch(1);
    scroll->setWidget(page);
    return scroll;
}

QWidget* SetupWizardDialog::BuildTestPage()
{
    QScrollArea* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    QWidget* page = new QWidget(scroll);
    QVBoxLayout* v = new QVBoxLayout(page);
    v->addWidget(Steps({tr("Check it with your own eyes before anything changes."),
                        tr("Pick a direction: a rainbow band moves slowly across the room and the 3D view, over and over."),
                        tr("Each light should glow as the band passes the spot where it really is."),
                        tr("Show it lights just one thing; Fix it takes you to its settings, and Back to Test brings you here.")},
                       page));

    PluginCard* sweep = new PluginCard(page);
    sweep->setTitle(tr("Sweep the room"));
    sweep->setSubtitle(tr("The band keeps going until you stop it or leave this step"));
    /* Three big buttons side by side, one per direction; the line under them says what is happening. */
    QHBoxLayout* row = new QHBoxLayout();
    const QString names[3] = {tr("→  Left to right"), tr("↓  Front to back"), tr("↑  Floor to ceiling")};
    for(int axis = 0; axis < 3; axis++)
    {
        QPushButton* button = new QPushButton(names[axis], sweep);
        button->setCheckable(true);
        button->setMinimumHeight(button->sizeHint().height() * 2);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        row->addWidget(button, 1);
        sweep_buttons_.push_back(button);
        connect(button, &QPushButton::clicked, this, [this, axis](bool on) {
            StartSweep(on ? axis : -1);
            UpdateSweepStatus(on ? axis : -1);
        });
    }
    sweep->body()->addLayout(row);
    sweep_status_ = Wrapped(QString(), sweep);
    sweep_status_->setForegroundRole(QPalette::PlaceholderText);
    sweep->body()->addWidget(sweep_status_);
    UpdateSweepStatus(-1);
    v->addWidget(sweep);

    PluginCard* items = new PluginCard(page);
    items->setTitle(tr("What gets placed"));
    items->setSubtitle(tr("Not sure which one is which? Show it lights just that one. Lit in the wrong place? "
                          "Fix it takes you back to it; Back to Test brings you here again."));
    test_rows_ = new QWidget(items);
    QVBoxLayout* rows = new QVBoxLayout(test_rows_);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(4);
    items->body()->addWidget(test_rows_);
    test_empty_ = Wrapped(tr("Nothing to test yet: go back and add a device or a strip."), items);
    items->body()->addWidget(test_empty_);
    v->addWidget(items);

    /* Fans, GPUs and layered LEDs go in as a simple shape: say so here, where it shows. */
    PluginCard* advanced = new PluginCard(page);
    advanced->setTitle(tr("A device still looks a bit off?"));
    advanced->setSubtitle(tr("Fans, GPUs and LEDs in layers or 3D shapes"));
    advanced->body()->addWidget(Wrapped(
        tr("The wizard places every device as a simple shape. That's fine for most things, but a fan ring, a GPU or "
           "LEDs stacked in layers may light in the wrong order or shape. That's expected, not something you did wrong."),
        advanced));
    advanced->body()->addWidget(Wrapped(
        tr("For an exact layout, use the custom controller editor (Setup tab, Custom controllers). It's an advanced "
           "tool: finish this basic setup first, use it for a while, and come back to it once you know your way "
           "around."),
        advanced));
    v->addWidget(advanced);
    v->addStretch(1);

    sweep_timer_ = new QTimer(this);
    sweep_timer_->setInterval(50);
    connect(sweep_timer_, &QTimer::timeout, this, &SetupWizardDialog::PaintSweepFrame);
    scroll->setWidget(page);
    return scroll;
}

/* The list and the LED positions come from the preview, laid out the way Finish will place them. */
void SetupWizardDialog::UpdateSweepStatus(int axis)
{
    if(!sweep_status_)
    {
        return;
    }
    static const char* const what[] = {QT_TR_NOOP("left to right"), QT_TR_NOOP("front to back"), QT_TR_NOOP("floor to ceiling")};
    sweep_status_->setText(axis < 0 || axis > 2
                               ? tr("Pick a direction to start. Press it again to stop.")
                               : tr("Watch your lights: the band moves %1, here and in the 3D view. Press it again to "
                                    "stop.").arg(tr(what[axis])));
}

void SetupWizardDialog::RefreshTestPage()
{
    StopTest();
    for(QWidget* child : test_rows_->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly))
    {
        delete child;
    }
    show_buttons_.clear();
    sweep_where_.clear();
    item_leds_.assign(view_items_.size(), {});

    const SetupWizardState r = Result();
    const float scale = std::max(0.001f, r.grid_scale_mm);
    sweep_room_[0] = std::max(1.0f, MMToGridUnits(r.width_mm, scale));
    sweep_room_[1] = std::max(1.0f, MMToGridUnits(r.height_mm, scale));
    sweep_room_[2] = std::max(1.0f, MMToGridUnits(r.depth_mm, scale));
    QVBoxLayout* rows = static_cast<QVBoxLayout*>(test_rows_->layout());
    for(size_t i = 0; i < view_items_.size() && i < view_sources_.size(); i++)
    {
        const std::vector<LEDPosition3D>& leds = view_items_[i]->led_positions;
        for(size_t slot = 0; slot < leds.size(); slot++)
        {
            const LEDPosition3D& led = leds[slot];
            unsigned int global = 0;
            if(led.controller && DeviceLedSender::GlobalLedIndex(led.controller, led.zone_idx, led.led_idx, &global))
            {
                const Vector3D& p = led.world_position;
                sweep_where_[{led.controller, global}] = {p.x / sweep_room_[0], p.y / sweep_room_[1], p.z / sweep_room_[2]};
                item_leds_[i].push_back({slot, {led.controller, global}});
            }
        }
        const int item = (int)i;
        const int lit = (int)item_leds_[i].size();
        SetupWizardTileRow* tile = new SetupWizardTileRow(
            view_sources_[i].name,
            view_sources_[i].strip >= 0 ? tr("LED strip · %n LED(s)", "", lit) : tr("Device · %n LED(s)", "", lit),
            test_rows_);
        rows->addWidget(tile);
        QPushButton* show = new QPushButton(tr("Show it"), tile);
        show->setCheckable(true);
        show->setToolTip(tr("Light just this one as a slow rainbow, first LED to last, so you can see which it is"));
        QPushButton* fix = new QPushButton(tr("Fix it"), tile);
        fix->setToolTip(view_sources_[i].strip >= 0 ? tr("Back to this strip on the Strips step")
                                                    : tr("Back to this device on the Devices step"));
        tile->AddButton(show);
        tile->AddButton(fix);
        show_buttons_.push_back(show);
        connect(show, &QPushButton::clicked, this, [this, item](bool on) { ShowOnly(on ? item : -1); });
        connect(fix, &QPushButton::clicked, this, [this, item]() { FixItem(item); });
    }
    test_empty_->setVisible(view_items_.empty());
    for(QPushButton* button : sweep_buttons_)
    {
        button->setEnabled(!view_items_.empty());
    }
}

void SetupWizardDialog::StartSweep(int axis)
{
    StopWave();
    shown_item_ = -1;
    sweep_axis_ = axis;
    for(size_t i = 0; i < show_buttons_.size(); i++)
    {
        show_buttons_[i]->setChecked(false);
    }
    for(size_t i = 0; i < sweep_buttons_.size(); i++)
    {
        sweep_buttons_[i]->setChecked((int)i == axis);
    }
    if(axis < 0)
    {
        StopTest();
        return;
    }
    sweep_started_ms_ = QDateTime::currentMSecsSinceEpoch();
    sweep_timer_->start();
    PaintSweepFrame();
}

/* One frame: a hard-edged rainbow band crosses in about 8 s, starting and ending just off the
   walls, then again; red leads, violet trails. */
void SetupWizardDialog::ShowColours(const Colour& colour)
{
    if(colour && paint_)
    {
        paint_(colour);
    }
    /* The 3D view shows the same; back to plain white when the test stops. */
    for(size_t i = 0; i < item_leds_.size() && i < view_items_.size(); i++)
    {
        std::vector<LEDPosition3D>& leds = view_items_[i]->led_positions;
        for(const std::pair<size_t, LedKey>& led : item_leds_[i])
        {
            if(led.first < leds.size())
            {
                leds[led.first].preview_color = colour ? colour(led.second.first, led.second.second) : ToRGBColor(255, 255, 255);
            }
        }
    }
    if(view_)
    {
        view_->update();
    }
}

void SetupWizardDialog::PaintSweepFrame()
{
    const float seconds = (float)(QDateTime::currentMSecsSinceEpoch() - sweep_started_ms_) / 1000.0f;
    if(sweep_axis_ < 0 && wave_count_ > 0)
    {
        /* Red at the first LED, drifting on towards the last: smooth, never blinking. */
        const float drift = seconds * 40.0f;
        const int count = wave_count_;
        const Colour colour = [this, drift, count](RGBControllerInterface* c, unsigned int led) -> unsigned int {
            const std::map<LedKey, int>::const_iterator it = wave_index_.find({c, led});
            if(it == wave_index_.end())
            {
                return 0;
            }
            const float along = count > 1 ? 300.0f * it->second / (count - 1) : 0.0f;
            const int hue = (int)std::fmod(std::fmod(along - drift, 360.0f) + 360.0f, 360.0f);
            const QColor q = QColor::fromHsv(hue, 255, 255);
            return (unsigned int)q.red() | ((unsigned int)q.green() << 8) | ((unsigned int)q.blue() << 16);
        };
        if(wave_in_view_)
        {
            ShowColours(colour);
        }
        else if(paint_)
        {
            paint_(colour);
        }
        return;
    }
    if(sweep_axis_ < 0)
    {
        return;
    }
    const float t = std::fmod(seconds / 6.0f, 1.3f) - 0.15f;
    const float band = 0.12f;
    const int axis = sweep_axis_;
    ShowColours([this, t, band, axis](RGBControllerInterface* c, unsigned int led) -> unsigned int {
        const std::map<LedKey, Vector3D>::const_iterator it = sweep_where_.find({c, led});
        if(it == sweep_where_.end())
        {
            return 0;
        }
        const float pos = axis == 0 ? it->second.x : axis == 1 ? it->second.z : it->second.y;
        const float offset = (t - pos) / band; /* -1 at the leading edge, 1 at the trailing edge */
        if(std::fabs(offset) >= 1.0f)
        {
            return 0;
        }
        const QColor q = QColor::fromHsv((int)(150.0f * (offset + 1.0f)) % 360, 255, 255);
        return (unsigned int)q.red() | ((unsigned int)q.green() << 8) | ((unsigned int)q.blue() << 16);
    });
}

void SetupWizardDialog::ShowOnly(int item)
{
    if(sweep_timer_)
    {
        sweep_timer_->stop();
    }
    sweep_axis_ = -1;
    for(QPushButton* button : sweep_buttons_)
    {
        button->setChecked(false);
    }
    for(size_t i = 0; i < show_buttons_.size(); i++)
    {
        show_buttons_[i]->setChecked((int)i == item);
    }
    shown_item_ = item;
    if(item < 0 || item >= (int)item_leds_.size())
    {
        StopTest();
        return;
    }
    std::vector<LedKey> keys;
    for(const std::pair<size_t, LedKey>& led : item_leds_[(size_t)item])
    {
        keys.push_back(led.second);
    }
    StartWave(keys, true);
}

void SetupWizardDialog::StopTest()
{
    UpdateSweepStatus(-1);
    StopWave();
    if(sweep_timer_)
    {
        sweep_timer_->stop();
    }
    const bool was_lit = sweep_axis_ >= 0 || shown_item_ >= 0;
    sweep_axis_ = -1;
    shown_item_ = -1;
    for(QPushButton* button : sweep_buttons_)
    {
        button->setChecked(false);
    }
    for(QPushButton* button : show_buttons_)
    {
        button->setChecked(false);
    }
    if(was_lit)
    {
        ShowColours(nullptr);
        if(light_)
        {
            light_(-1, -1, -1);
        }
    }
}

void SetupWizardDialog::FixItem(int item)
{
    if(item < 0 || item >= (int)view_sources_.size())
    {
        return;
    }
    const ViewSource source = view_sources_[(size_t)item];
    QWidget* target = nullptr;
    int page = PAGE_DEVICES;
    if(source.strip >= 0 && source.strip < (int)strip_editors_.size())
    {
        page = PAGE_STRIPS;
        target = strip_editors_[(size_t)source.strip];
    }
    else if(source.device >= 0 && source.device < (int)device_ui_.size())
    {
        const DeviceUi& ui = device_ui_[(size_t)source.device];
        DeviceCardUi& c = device_cards_[(size_t)ui.card];
        c.open = true;
        c.manual = true;
        PickDevice(ui.card);
        target = device_cards_[(size_t)ui.card].card;
    }
    if(!target)
    {
        return;
    }
    GoTo(page, false);
    return_to_ = PAGE_TEST;
    next_->setText(ReturnText());
    /* After the page is laid out, scroll its card into view. */
    QScrollArea* scroll = qobject_cast<QScrollArea*>(pages_->widget(page));
    QPointer<QWidget> keep(target);
    QTimer::singleShot(0, this, [scroll, keep]() {
        if(scroll && keep)
        {
            scroll->ensureWidgetVisible(keep, 0, 40);
        }
    });
}

int SetupWizardDialog::Units() const
{
    return g_units;
}

void SetupWizardDialog::SetUnits(int units)
{
    g_units = std::clamp(units, (int)SETUP_WIZARD_MM, (int)SETUP_WIZARD_INCHES);
    state_.units = g_units;
    for(QDoubleSpinBox* spin : findChildren<QDoubleSpinBox*>())
    {
        if(LengthSpin* length = dynamic_cast<LengthSpin*>(spin))
        {
            length->setSuffix(UnitSuffix()); /* also redraws the number in the new units */
        }
    }
    UpdateScreenSizes();
    if(howto_showing_)
    {
        howto_->SetKind(pages_->currentIndex());
    }
    if(pages_->currentIndex() == pages_->count() - 1)
    {
        RefreshSummary();
    }
}

void SetupWizardDialog::UpdateScreenSizes()
{
    for(const ScreenUi& s : screen_ui_)
    {
        s.row->SetSubtitle(tr("%1 × %2").arg(SetupWizardLengthText((float)s.width->value()),
                                              SetupWizardLengthText((float)s.height->value())));
    }
}

bool SetupWizardDialog::HowToHidden() const
{
    return howto_ && howto_->HideBox()->isChecked();
}

bool SetupWizardDialog::HasHowTo(int page) const
{
    return howto_ && state_.show_howto && !HowToHidden() && page < PAGE_TEST;
}

QString SetupWizardDialog::ReturnText() const
{
    return return_to_ == PAGE_TEST ? tr("Back to Test") : tr("Back to Finish");
}

void SetupWizardDialog::GoTo(int page, bool forward)
{
    page = std::clamp(page, first_page_, pages_->count() - 1);
    if(pages_->currentIndex() == PAGE_TEST && page != PAGE_TEST)
    {
        StopTest();
    }
    pages_->setCurrentIndex(page);
    /* The first time a step is reached going forward, its how-to comes first. */
    howto_showing_ = forward && HasHowTo(page) && !(howto_seen_ & (1 << page));
    if(howto_showing_)
    {
        howto_seen_ |= 1 << page;
        howto_->SetKind(page);
    }
    front_->setCurrentIndex(howto_showing_ ? 1 : 0);
    reached_ = std::max(reached_, page);
    steps_->SetCurrent(page, reached_);
    back_->setEnabled(page > first_page_ || (!howto_showing_ && HasHowTo(page)));
    if(page == return_to_)
    {
        return_to_ = -1;
    }
    next_->setText(page == pages_->count() - 1 ? tr("Finish") : return_to_ >= 0 ? ReturnText() : tr("Next"));
    if(page == pages_->count() - 1)
    {
        RefreshSummary();
    }
    if(page == PAGE_TEST)
    {
        /* An Identify still lit on another step goes out; the list needs the preview now. */
        if(light_owner_)
        {
            QSignalBlocker block(light_owner_);
            light_owner_->setChecked(false);
            Light(light_owner_, false, -1, -1, -1);
        }
        if(sketch_timer_)
        {
            sketch_timer_->stop();
        }
        RebuildSketch();
        RefreshTestPage();
        return;
    }
    UpdateSketch();
}

void SetupWizardDialog::UpdateSketch()
{
    if(!view_)
    {
        return;
    }
    if(!sketch_timer_)
    {
        sketch_timer_ = new QTimer(this);
        sketch_timer_->setSingleShot(true);
        sketch_timer_->setInterval(16);
        connect(sketch_timer_, &QTimer::timeout, this, &SetupWizardDialog::RebuildSketch);
    }
    if(!sketch_timer_->isActive())
    {
        sketch_timer_->start();
    }
}

void SetupWizardDialog::RebuildSketch()
{
    const SetupWizardState r = Result();
    for(StripEditor* editor : strip_editors_)
    {
        editor->SetContext(r);
    }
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
    view_sources_.clear();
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
    for(size_t index = 0; index < r.devices.size(); index++)
    {
        const SetupWizardDevice& device = r.devices[index];
        if(reached_ < PAGE_DEVICES || !device.use || !device.controller)
        {
            continue;
        }
        if(!device.in_custom.empty())
        {
            continue;
        }
        ViewSource source;
        source.device = (int)index;
        source.name = QString::fromStdString(device.name);
        if(device.part == SetupWizardDevice::ZONE && device.item >= 0
           && device.item < (int)device.controller->GetZoneCount())
        {
            source.name += QStringLiteral(" - ") + QString::fromStdString(device.controller->GetZoneName(device.item));
        }
        else if(device.part == SetupWizardDevice::ONE_LED)
        {
            source.name += QStringLiteral(" - ") + tr("LED %1").arg(device.item + 1);
        }
        view_sources_.push_back(source);
        float sx = 0.0f, sy = 0.0f, sz = 0.0f;
        SetupWizardDeviceSpacing(device, &sx, &sy, &sz);
        const bool own = device.shape == SetupWizardDevice::OWN_LAYOUT || device.custom_idx >= 0;
        add_item(device.controller,
                 SetupWizardPartLeds(device.controller,
                                     own ? device.layout
                                         : ControllerLayout3D::GenerateCustomGridLayoutWithSpacing(
                                               device.controller, r.grid_cols, r.grid_rows, sx, sy, sz, scale),
                                     device.part, device.item),
                 units(device.x_mm, device.y_mm, device.z_mm), {device.rot_x, device.rot_y, device.rot_z});

        /* Its size as turned now keeps its sliders inside the room. */
        const ControllerTransform* placed = view_items_.back().get();
        float half[3] = {0.0f, 0.0f, 0.0f};
        for(const LEDPosition3D& led : placed->led_positions)
        {
            half[0] = std::max(half[0], std::fabs(led.world_position.x - placed->transform.position.x));
            half[1] = std::max(half[1], std::fabs(led.world_position.y - placed->transform.position.y));
            half[2] = std::max(half[2], std::fabs(led.world_position.z - placed->transform.position.z));
        }
        if(index < device_ui_.size())
        {
            const DeviceUi& ui = device_ui_[index];
            ui.side->SetMargin(half[0] * scale);
            ui.up->SetMargin(half[1] * scale);
            ui.depth->SetMargin(half[2] * scale);
        }
    }
    for(size_t index = 0; index < r.strips.size(); index++)
    {
        const SetupWizardStrip& strip = r.strips[index];
        if(reached_ < PAGE_STRIPS || strip.zone < 0 || strip.zone >= (int)r.zones.size()
           || !r.zones[strip.zone].controller)
        {
            continue;
        }
        const SetupWizardZone& zone = r.zones[strip.zone];
        ViewSource source;
        source.strip = (int)index;
        source.name = QString::fromStdString(strip.name.empty() ? zone.name : strip.name);
        view_sources_.push_back(source);
        std::vector<LEDPosition3D> leds;
        Bounds3D box;
        const std::vector<Vector3D> points = SetupWizardStripLeds(strip, zone.led_count);
        for(size_t i = 0; i < points.size(); i++)
        {
            LEDPosition3D led{};
            led.controller = zone.controller;
            led.zone_idx = (unsigned int)zone.zone_idx;
            led.led_idx = (unsigned int)i;
            led.local_position = units(points[i].x, points[i].y, points[i].z);
            box.Add(led.local_position);
            leds.push_back(led);
        }
        /* Local positions are already in the room; the transform sits on their centre. */
        add_item(zone.controller, std::move(leds), box.Centre(), {0.0f, 0.0f, 0.0f});
    }
    view_->SetControllerTransforms(&view_items_);
    view_->update();
}

void SetupWizardDialog::RefreshSummary()
{
    const SetupWizardState r = Result();
    auto L = [](float mm) { return SetupWizardLengthText(mm); };
    auto where = [&](float x, float y, float z) {
        return tr("%1 from the left wall (X) · %2 up (Y) · %3 from the front wall (Z)").arg(L(x), L(y), L(z));
    };
    int screens = 0;
    int devices = 0;
    for(const SetupWizardScreen& screen : r.screens)
    {
        screens += screen.use ? 1 : 0;
    }
    for(const SetupWizardDevice& device : r.devices)
    {
        devices += device.use ? 1 : 0;
    }
    const int strips = (int)r.strips.size();
    finish_title_->setText(tr("Ready to set up \"%1\"").arg(QString::fromStdString(r.room_name)));
    summary_->setText(tr("%1 · %2 · %3. Look it over here and in the 3D view, then press Finish.")
                          .arg(tr("%n screen(s)", "", screens), tr("%n device(s)", "", devices), tr("%n strip(s)", "", strips)));

    while(QLayoutItem* item = finish_cards_->takeAt(0))
    {
        if(item->widget())
        {
            item->widget()->deleteLater();
        }
        delete item;
    }
    /* One card per step, with Edit to go back to it. */
    auto card = [&](const QString& title, const QString& subtitle, int page) {
        PluginCard* made = new PluginCard(finish_title_->parentWidget());
        made->setTitle(title);
        made->setSubtitle(subtitle);
        if(!steps_->IsHidden(page))
        {
            QPushButton* edit = new QPushButton(tr("Edit"), made);
            edit->setToolTip(tr("Go back to this step"));
            connect(edit, &QPushButton::clicked, this, [this, page]() {
                GoTo(page, false);
                return_to_ = pages_->count() - 1;
                next_->setText(ReturnText());
            });
            made->setHeaderWidget(edit);
        }
        finish_cards_->addWidget(made);
        return made;
    };
    auto tile = [](PluginCard* in, const QString& title, const QString& subtitle) {
        in->body()->addWidget(new SetupWizardTileRow(title, subtitle, in));
    };

    PluginCard* room = card(tr("Room"), QString(), PAGE_ROOM);
    tile(room, tr("Size"), tr("%1 wide (X) · %2 deep (Z) · %3 high (Y)").arg(L(r.width_mm), L(r.depth_mm), L(r.height_mm)));
    tile(room, tr("Where you sit"), where(r.seat_x_mm, r.seat_y_mm, r.seat_z_mm));

    PluginCard* screen_card = card(tr("Screens"), tr("%n added", "", screens), PAGE_SCREENS);
    for(const SetupWizardScreen& screen : r.screens)
    {
        if(screen.use)
        {
            tile(screen_card, QString::fromStdString(screen.name),
                 tr("%1 × %2, turned %3° · %4").arg(L(screen.width_mm), L(screen.height_mm))
                     .arg(screen.yaw_deg, 0, 'f', 0).arg(where(screen.x_mm, screen.y_mm, screen.z_mm)));
        }
    }
    if(screens == 0)
    {
        tile(screen_card, tr("None added"), tr("Screen Mirror (Ambilight) needs a screen. You can add one later too."));
    }

    PluginCard* device_card = card(tr("Devices"), tr("%n placed", "", devices), PAGE_DEVICES);
    for(const SetupWizardDevice& device : r.devices)
    {
        if(device.use)
        {
            const std::string part = SetupWizardPartName(device);
            tile(device_card, QString::fromStdString(part.empty() ? device.name : device.name + " - " + part),
                 where(device.x_mm, device.y_mm, device.z_mm));
        }
    }
    if(devices == 0)
    {
        tile(device_card, tr("None placed"), tr("Press + on a device on the Devices step to place it."));
    }

    PluginCard* strip_card = card(tr("LED strips"), tr("%n drawn", "", strips), PAGE_STRIPS);
    for(const SetupWizardStrip& strip : r.strips)
    {
        const bool known = strip.zone >= 0 && strip.zone < (int)r.zones.size();
        QString name = QString::fromStdString(strip.name);
        if(name.isEmpty())
        {
            name = known ? QString::fromStdString(r.zones[(size_t)strip.zone].name) : tr("Strip");
        }
        const int bends = std::max(0, (int)strip.corners.size() - 2);
        tile(strip_card, name,
             known ? tr("%1 · %2").arg(tr("%n LED(s)", "", r.zones[(size_t)strip.zone].led_count), tr("%n bend(s)", "", bends))
                   : tr("%n bend(s)", "", bends));
    }
    if(strips == 0)
    {
        tile(strip_card, tr("None drawn"), tr("Strips are optional; you can draw one later."));
    }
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
        screen.use = ui.on;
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
        device.use = device_cards_[(size_t)ui.card].on && !ui.removed && device.in_custom.empty();
        device.part = device.custom_idx >= 0 ? (int)SetupWizardDevice::WHOLE : ui.part->currentData().toInt();
        device.item = device.part == SetupWizardDevice::WHOLE ? 0 : ui.item->currentData().toInt();
        device.shape = device.custom_idx >= 0 ? SetupWizardDevice::OWN_LAYOUT : ui.shape->currentIndex();
        device.facing = ui.facing->currentIndex();
        device.width_mm = static_cast<float>(ui.width->value());
        device.height_mm = static_cast<float>(ui.height->value());
        device.x_mm = ui.side->Position(r.width_mm);
        device.z_mm = ui.depth->Position(r.depth_mm);
        device.y_mm = ui.up->Position(r.height_mm);

        /* Layouts are drawn rows-down (row 0 at local y = 0), face towards local -Z; the plugin
           turns them Rx * Ry * Rz. Standing: Rz 180 puts row 0 on top, Ry turns it to face a wall.
           Flat: Rx +-90 lays it face up or face down. Keep: the turn read from the scene stays. */
        auto stand = [&device](float yaw) {
            device.rot_x = 0.0f;
            device.rot_y = std::remainder(yaw + 180.0f, 360.0f);
            device.rot_z = 180.0f;
        };
        switch(device.facing)
        {
        case SetupWizardDevice::KEEP_TURN:       break;
        case SetupWizardDevice::FLAT_UP:         device.rot_x = 90.0f;  device.rot_y = device.rot_z = 0.0f; break;
        case SetupWizardDevice::FLAT_DOWN:       device.rot_x = -90.0f; device.rot_y = device.rot_z = 0.0f; break;
        case SetupWizardDevice::FACE_FRONT_WALL: stand(180.0f); break;
        case SetupWizardDevice::FACE_LEFT_WALL:  stand(-90.0f); break;
        case SetupWizardDevice::FACE_RIGHT_WALL: stand(90.0f);  break;
        default:                                 stand(0.0f);   break; /* facing the back wall */
        }
    }
    return r;
}
