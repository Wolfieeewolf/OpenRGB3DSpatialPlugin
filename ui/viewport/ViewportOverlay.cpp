// SPDX-License-Identifier: GPL-2.0-or-later

#include "ViewportOverlay.h"
#include "Gizmo3D.h"
#include "LEDViewport3D.h"
#include "PluginTheme.h"

#include <QAbstractButton>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QVBoxLayout>

static constexpr int kMargin = 10;
static constexpr int kButton = 30;

namespace
{
/* Rounded panel the buttons sit on. */
class OverlayPanel : public QWidget
{
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QPalette& pal = palette();
        p.setPen(QPen(PluginTheme::Line(pal, 50, 70), 1.0));
        p.setBrush(PluginTheme::WithAlpha(PluginTheme::CardFill(pal), 235));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), PluginTheme::kTileRadius,
                          PluginTheme::kTileRadius);
    }
};

/* The hint line: on the view's dark ground, whatever the theme. */
class HintLabel : public QLabel
{
public:
    using QLabel::QLabel;

protected:
    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter p(this);
        p.setPen(QColor(160, 160, 160));
        p.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter, text());
    }
};

/* Icon button: accent tint when on, a light wash on hover. */
class OverlayButton : public QAbstractButton
{
public:
    OverlayButton(PluginTheme::Icon icon, const QString& tip, bool checkable, QWidget* parent)
        : QAbstractButton(parent), icon_(icon)
    {
        setToolTip(tip);
        setAccessibleName(tip);
        setCheckable(checkable);
        setFixedSize(kButton, kButton);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::NoFocus);   /* keys stay with the 3D view */
    }

protected:
    void enterEvent(QEnterEvent* event) override
    {
        QAbstractButton::enterEvent(event);
        update();
    }
    void leaveEvent(QEvent* event) override
    {
        QAbstractButton::leaveEvent(event);
        update();
    }
    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QPalette& pal = palette();
        if(isChecked() || underMouse())
        {
            p.setPen(Qt::NoPen);
            p.setBrush(isChecked() ? PluginTheme::WithAlpha(PluginTheme::Accent(pal), 60)
                                   : PluginTheme::Line(pal, 18, 24));
            p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 6, 6);
        }
        QPalette tinted = pal;
        const QColor colour = isChecked() ? (PluginTheme::IsDark(pal) ? PluginTheme::Accent(pal).lighter(140)
                                                                      : PluginTheme::Accent(pal).darker(130))
                                          : pal.color(QPalette::WindowText);
        tinted.setColor(QPalette::WindowText, colour);
        tinted.setColor(QPalette::ButtonText, colour);
        const int s = 18;
        p.drawPixmap((width() - s) / 2, (height() - s) / 2, PluginTheme::MakeIcon(icon_, tinted, s).pixmap(s, s));
    }

private:
    PluginTheme::Icon icon_;
};
} // namespace

ViewportOverlay::ViewportOverlay(LEDViewport3D* viewport) : QObject(viewport), viewport_(viewport)
{
    /* Tool strip */
    tools_ = new OverlayPanel(viewport);
    QVBoxLayout* tools_layout = new QVBoxLayout(tools_);
    tools_layout->setContentsMargins(3, 3, 3, 3);
    tools_layout->setSpacing(1);
    const struct
    {
        PluginTheme::Icon icon;
        const char*       tip;
        int               mode;
    } tools[5] = {{PluginTheme::Icon::Move, QT_TR_NOOP("Move (W)"), GIZMO_MODE_MOVE},
                  {PluginTheme::Icon::Rotate, QT_TR_NOOP("Turn (E)"), GIZMO_MODE_ROTATE},
                  {PluginTheme::Icon::Scale, QT_TR_NOOP("Size (R)"), GIZMO_MODE_SCALE},
                  {PluginTheme::Icon::Skew, QT_TR_NOOP("Skew (Y)"), GIZMO_MODE_SKEW},
                  {PluginTheme::Icon::FreeMove, QT_TR_NOOP("Free move on the view (T)"), GIZMO_MODE_FREEROAM}};
    for(int i = 0; i < 5; ++i)
    {
        OverlayButton* b = new OverlayButton(tools[i].icon, QObject::tr(tools[i].tip), true, tools_);
        tool_buttons_[i] = b;
        tools_layout->addWidget(b);
        const int mode = tools[i].mode;
        connect(b, &QAbstractButton::clicked, viewport, [this, mode]() {
            viewport_->SetGizmoMode(mode);
            syncState();
        });
    }
    QFrame* line = new QFrame(tools_);
    line->setFixedHeight(5);
    tools_layout->addWidget(line);
    snap_button_ = new OverlayButton(PluginTheme::Icon::Snap, QObject::tr("Snap moves to the grid (Q)"), true, tools_);
    tools_layout->addWidget(snap_button_);
    connect(snap_button_, &QAbstractButton::clicked, viewport, [this]() {
        viewport_->SetGridSnapEnabled(!viewport_->IsGridSnapEnabled());
    });

    /* View buttons */
    view_ = new OverlayPanel(viewport);
    QHBoxLayout* view_layout = new QHBoxLayout(view_);
    view_layout->setContentsMargins(3, 3, 3, 3);
    view_layout->setSpacing(1);
    OverlayButton* frame = new OverlayButton(PluginTheme::Icon::Frame, QObject::tr("Frame the selection (F)"), false, view_);
    OverlayButton* home = new OverlayButton(PluginTheme::Icon::Home, QObject::tr("Reset the view (Home)"), false, view_);
    keys_button_ = new OverlayButton(PluginTheme::Icon::Keyboard, QObject::tr("Keys and mouse"), true, view_);
    view_layout->addWidget(frame);
    view_layout->addWidget(home);
    view_layout->addWidget(keys_button_);
    connect(frame, &QAbstractButton::clicked, viewport, [this]() { viewport_->FocusSelectionInView(); });
    connect(home, &QAbstractButton::clicked, viewport, [this]() { viewport_->ResetCameraToDefault(); });

    /* Keys card */
    keys_ = new OverlayPanel(viewport);
    QGridLayout* keys_layout = new QGridLayout(keys_);
    keys_layout->setContentsMargins(12, 10, 12, 10);
    keys_layout->setHorizontalSpacing(14);
    keys_layout->setVerticalSpacing(3);
    QLabel* title = new QLabel(QObject::tr("Keys and mouse"), keys_);
    QFont bold = title->font();
    bold.setBold(true);
    title->setFont(bold);
    keys_layout->addWidget(title, 0, 0, 1, 2);
    const char* rows[][2] = {{QT_TR_NOOP("Right-drag"), QT_TR_NOOP("Orbit")},
                             {QT_TR_NOOP("Middle-drag, Shift+right-drag"), QT_TR_NOOP("Pan")},
                             {QT_TR_NOOP("Wheel, pinch"), QT_TR_NOOP("Zoom")},
                             {QT_TR_NOOP("Left-click"), QT_TR_NOOP("Select")},
                             {QT_TR_NOOP("Left-drag on empty floor"), QT_TR_NOOP("Slide the view target")},
                             {QT_TR_NOOP("Click the room, then drag"), QT_TR_NOOP("Spin the room (view only)")},
                             {QT_TR_NOOP("W  E  R"), QT_TR_NOOP("Move, turn, size")},
                             {QT_TR_NOOP("Y  T"), QT_TR_NOOP("Skew, free move")},
                             {QT_TR_NOOP("Yellow sphere"), QT_TR_NOOP("Next gizmo tool")},
                             {QT_TR_NOOP("Q"), QT_TR_NOOP("Grid snap on or off")},
                             {QT_TR_NOOP("F  Home"), QT_TR_NOOP("Frame selection, reset view")},
                             {QT_TR_NOOP("Esc"), QT_TR_NOOP("Clear selection")},
                             {QT_TR_NOOP("Delete"), QT_TR_NOOP("Remove from the view")}};
    int r = 1;
    for(const char* const (&row)[2] : rows)
    {
        QLabel* key = new QLabel(QObject::tr(row[0]), keys_);
        QLabel* what = new QLabel(QObject::tr(row[1]), keys_);
        what->setForegroundRole(QPalette::PlaceholderText);
        keys_layout->addWidget(key, r, 0);
        keys_layout->addWidget(what, r, 1);
        ++r;
    }
    keys_->hide();
    connect(keys_button_, &QAbstractButton::toggled, this, [this](bool on) {
        keys_->setVisible(on && view_wanted_);
        place();
    });

    /* Hint line */
    hint_ = new HintLabel(QObject::tr("Right-drag orbit · Middle-drag pan · Wheel zoom"), viewport);
    hint_->setAttribute(Qt::WA_TransparentForMouseEvents);

    connect(viewport, &LEDViewport3D::GizmoModeChanged, this, [this](int) { syncState(); });
    connect(viewport, &LEDViewport3D::GridSnapChanged, this, [this](bool) { syncState(); });
    viewport->installEventFilter(this);
    viewport->setProperty("pluginToolStrip", true);
    syncState();
    place();
}

void ViewportOverlay::setToolStripVisible(bool visible)
{
    tools_wanted_ = visible;
    tools_->setVisible(visible);
    /* Without the strip, the viewport's own "Gizmo: ..." note shows the tool again. */
    viewport_->setProperty("pluginToolStrip", visible);
    place();
}

void ViewportOverlay::setViewButtonsVisible(bool visible)
{
    view_wanted_ = visible;
    view_->setVisible(visible);
    keys_->setVisible(visible && keys_button_->isChecked());
    place();
}

void ViewportOverlay::setHintVisible(bool visible)
{
    hint_wanted_ = visible;
    hint_->setVisible(visible);
}

void ViewportOverlay::syncState()
{
    const int mode = viewport_->GizmoModeValue();
    const int modes[5] = {GIZMO_MODE_MOVE, GIZMO_MODE_ROTATE, GIZMO_MODE_SCALE, GIZMO_MODE_SKEW, GIZMO_MODE_FREEROAM};
    for(int i = 0; i < 5; ++i)
    {
        tool_buttons_[i]->setChecked(modes[i] == mode);
    }
    snap_button_->setChecked(viewport_->IsGridSnapEnabled());
}

bool ViewportOverlay::eventFilter(QObject* watched, QEvent* event)
{
    if(watched == viewport_ && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
    {
        place();
    }
    return QObject::eventFilter(watched, event);
}

void ViewportOverlay::place()
{
    const int w = viewport_->width();
    const int h = viewport_->height();
    tools_->adjustSize();
    tools_->move(kMargin, kMargin);
    view_->adjustSize();
    view_->move(w - view_->width() - kMargin, kMargin);
    keys_->adjustSize();
    keys_->move(w - keys_->width() - kMargin, kMargin + view_->height() + 6);
    hint_->adjustSize();
    hint_->move(kMargin + 2, h - hint_->height() - 8);
    for(QWidget* part : {tools_, view_, keys_, static_cast<QWidget*>(hint_)})
    {
        part->raise();
    }
}
