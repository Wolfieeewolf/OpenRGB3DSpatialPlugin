// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef PLUGIN_UI_UTILS_H
#define PLUGIN_UI_UTILS_H

#include "EffectCollapsibleSection.h"
#include "PluginTheme.h"
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QScrollBar>
#include <QEvent>
#include <QPainter>

#include <QAbstractScrollArea>
#include <QAction>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QShortcut>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTabWidget>
#include <QSizePolicy>
#include <QToolButton>
#include <QWidget>
#include <QScreen>
#include <QWindow>
#include <QVBoxLayout>
#include <QColor>
#include <QFont>
#include <QIcon>
#include <QPalette>
#include <QPixmap>
#include <QString>
#include <QWidget>
#include <algorithm>
#include <string>

inline QColor PluginUiPaletteColor(const QWidget* w, QPalette::ColorRole role)
{
    if(!w)
    {
        return QColor();
    }
    return w->palette().color(role);
}

/**
 * Side-panel / tab scroll areas must NOT advertise their content height as sizeHint
 * (AdjustToContents), or the splitter grows past the window and clips with no scrollbar.
 * Content widget stays Minimum vertically so it can grow taller than the viewport.
 */
inline void PluginUiConfigureEmbeddedScrollArea(QScrollArea* scroll)
{
    if(!scroll)
    {
        return;
    }
    scroll->setWidgetResizable(true);
    /* Vertical scroll only — horizontal overflow was clipping section borders/sliders. */
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    scroll->setMinimumSize(0, 0);
    scroll->setMaximumHeight(QWIDGETSIZE_MAX);
    /* Critical: AdjustToContents makes the splitter grow with content and clips the window. */
    scroll->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
    if(QWidget* content = scroll->widget())
    {
        /* Ignored width: shrink with the viewport when the vertical scrollbar appears. */
        content->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
        content->setMinimumWidth(0);
        content->setMinimumHeight(0);
        content->setMaximumHeight(QWIDGETSIZE_MAX);
    }
}

/** Lists nested inside an outer scroll.
 *  max_h <= 0 → no height cap (list may Expand and fill leftover column space). */
inline void PluginUiConfigureListInOuterScroll(QListWidget* list, int min_h = 120, int max_h = 280)
{
    if(!list)
    {
        return;
    }
    list->setSizePolicy(QSizePolicy::Expanding,
                        max_h > 0 ? QSizePolicy::Preferred : QSizePolicy::Expanding);
    list->setMinimumHeight(min_h);
    if(max_h > 0)
    {
        list->setMaximumHeight(max_h);
    }
    else
    {
        list->setMaximumHeight(QWIDGETSIZE_MAX);
    }
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    list->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
}

inline QColor PluginUiGridEmptyCellColor(const QWidget* w)
{
    return PluginUiPaletteColor(w, QPalette::Base);
}

inline QColor PluginUiGridHoleCellColor(const QWidget* w)
{
    return PluginUiPaletteColor(w, QPalette::AlternateBase);
}

inline QColor PluginUiGridSelectionColor(const QWidget* w)
{
    return PluginUiPaletteColor(w, QPalette::Highlight);
}

inline QColor PluginUiBlendColors(const QColor& base, const QColor& overlay, float overlay_weight)
{
    const float keep = 1.0f - overlay_weight;
    return QColor(
        static_cast<int>(overlay.red() * overlay_weight + base.red() * keep),
        static_cast<int>(overlay.green() * overlay_weight + base.green() * keep),
        static_cast<int>(overlay.blue() * overlay_weight + base.blue() * keep));
}

inline QString PluginUiColorCss(const QColor& c)
{
    return c.name(QColor::HexRgb);
}

/** Visual Map–like controller card: raised panel fill, subtle border, raised toolbuttons. */
/* Paints a card frame from the host palette (PluginTheme); see PluginUiApplyControllerCardChrome. */
class PluginUiCardChromePainter : public QObject
{
public:
    static PluginUiCardChromePainter* instance()
    {
        static PluginUiCardChromePainter* painter = new PluginUiCardChromePainter();
        return painter;
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if(event->type() == QEvent::Paint)
        {
            QWidget* w = static_cast<QWidget*>(watched);
            QPainter p(w);
            p.setRenderHint(QPainter::Antialiasing, true);
            const QPalette& pal = w->palette();
            const bool selected = w->property("pluginCardSelected").toBool();
            const QRectF r = QRectF(w->rect()).adjusted(0.5, 0.5, -0.5, -0.5);
            p.setPen(QPen(selected ? PluginTheme::Accent(pal) : PluginTheme::Line(pal, 50, 70), 1.0));
            p.setBrush(PluginTheme::CardFill(pal));
            p.drawRoundedRect(r, PluginTheme::kTileRadius, PluginTheme::kTileRadius);
            if(selected)
            {
                p.setPen(Qt::NoPen);
                p.setBrush(PluginTheme::WithAlpha(PluginTheme::Accent(pal), 40));
                p.drawRoundedRect(r, PluginTheme::kTileRadius, PluginTheme::kTileRadius);
            }
        }
        return false;
    }
};

/* A controller card frame: rounded card painted from the host palette, accent edge when selected.
   No style sheet, so labels and buttons inside keep the OpenRGB theme. */
inline void PluginUiApplyControllerCardChrome(QFrame* frame, bool selected = false)
{
    if(!frame)
    {
        return;
    }
    frame->setFrameShape(QFrame::NoFrame);
    frame->setFrameShadow(QFrame::Plain);
    frame->setAutoFillBackground(false);
    if(!frame->property("pluginCardChrome").toBool())
    {
        frame->setProperty("pluginCardChrome", true);
        frame->installEventFilter(PluginUiCardChromePainter::instance());
    }
    frame->setProperty("pluginCardSelected", selected);
    frame->update();
}

inline QColor PluginUiReadableTextOn(const QColor& background, const QWidget* w)
{
    if(!w)
    {
        return QColor();
    }
    const int luminance = background.red() + background.green() + background.blue();
    return luminance > 382 ? w->palette().color(QPalette::WindowText)
                           : w->palette().color(QPalette::HighlightedText);
}

/* A stack of pages (or a tab widget's pages) takes the height of the page shown, not of its
   tallest page, so a card around it has no empty band under a short page. Hidden pages get an
   Ignored vertical size policy; the shown one gets its own policy back. */
inline void PluginUiFitStackToCurrent(QStackedWidget* stack)
{
    if(!stack || stack->property("pluginFitStack").toBool())
    {
        return;
    }
    stack->setProperty("pluginFitStack", true);
    auto apply = [stack](int) {
        for(int i = 0; i < stack->count(); ++i)
        {
            QWidget* page = stack->widget(i);
            if(!page->property("pluginFitStackV").isValid())
            {
                page->setProperty("pluginFitStackV", static_cast<int>(page->sizePolicy().verticalPolicy()));
            }
            QSizePolicy policy = page->sizePolicy();
            policy.setVerticalPolicy(i == stack->currentIndex()
                                         ? static_cast<QSizePolicy::Policy>(page->property("pluginFitStackV").toInt())
                                         : QSizePolicy::Ignored);
            page->setSizePolicy(policy);
        }
        stack->updateGeometry();
    };
    QObject::connect(stack, &QStackedWidget::currentChanged, stack, apply);
    apply(stack->currentIndex());
}

inline void PluginUiFitStackToCurrent(QTabWidget* tabs)
{
    if(tabs)
    {
        PluginUiFitStackToCurrent(tabs->findChild<QStackedWidget*>(QString(), Qt::FindDirectChildrenOnly));
    }
}

inline void PluginUiApplyMutedSecondaryLabel(QWidget* w)
{
    if(!w)
    {
        return;
    }
    /* The effect card moves a muted paragraph at the top of a tile into that tile's (i) help. */
    w->setProperty("pluginMuted", true);
    const QPalette src  = w->palette();
    QColor fg           = src.color(QPalette::Disabled, QPalette::WindowText);
    if(!fg.isValid() || fg == src.color(QPalette::Active, QPalette::WindowText))
    {
        fg = src.color(QPalette::Active, QPalette::Mid);
    }
    QPalette pal = w->palette();
    pal.setColor(QPalette::Active, QPalette::WindowText, fg);
    pal.setColor(QPalette::Inactive, QPalette::WindowText, fg);
    pal.setColor(QPalette::Disabled, QPalette::WindowText, fg);
    w->setPalette(pal);
}

inline void PluginUiApplyItalicSecondaryLabel(QWidget* w)
{
    if(!w)
    {
        return;
    }
    PluginUiApplyMutedSecondaryLabel(w);
    QFont f = w->font();
    f.setItalic(true);
    w->setFont(f);
}

inline void PluginUiApplyBoldLabel(QWidget* w)
{
    if(!w)
    {
        return;
    }
    QFont f = w->font();
    f.setBold(true);
    w->setFont(f);
}

/** Collapsible section header: Setup-tab charcoal (Button/Window), not Mid/light checked chrome. */
inline void PluginUiApplyCollapsibleSectionHeader(QToolButton* btn)
{
    if(!btn)
    {
        return;
    }

    btn->setAutoRaise(false);
    btn->setAutoFillBackground(false);
    btn->setCursor(Qt::PointingHandCursor);

    const QWidget* palette_source = btn->window() ? btn->window() : btn;
    const QPalette pal            = palette_source->palette();
    const QColor window           = pal.color(QPalette::Window);
    const QColor base             = pal.color(QPalette::Base);
    QColor bg                     = pal.color(QPalette::Button);

    // Prefer the same dark surface family as the selected Setup tab (Button / Window).
    if(!bg.isValid() || bg.lightness() > 140)
    {
        bg = window.isValid() ? window : base;
    }
    if(bg.lightness() > 140)
    {
        bg = PluginUiBlendColors(base, QColor(0, 0, 0), 0.45f);
    }

    QColor fg = pal.color(QPalette::ButtonText);
    if(!fg.isValid() || fg == bg)
    {
        fg = pal.color(QPalette::WindowText);
    }
    if(fg.lightness() < 80 && bg.lightness() < 120)
    {
        fg = PluginUiBlendColors(fg, QColor(255, 255, 255), 0.85f);
    }

    QColor border = pal.color(QPalette::Dark);
    if(!border.isValid() || border == bg)
    {
        border = PluginUiBlendColors(bg, QColor(255, 255, 255), 0.12f);
    }
    const QColor hover = PluginUiBlendColors(bg, QColor(255, 255, 255), 0.08f);

    btn->setStyleSheet(QStringLiteral(
                           "QToolButton {"
                           "  background-color: %1;"
                           "  color: %2;"
                           "  border: 1px solid %3;"
                           "  border-radius: 3px;"
                           "  padding: 5px 8px;"
                           "  text-align: left;"
                           "}"
                           "QToolButton:hover {"
                           "  background-color: %4;"
                           "  color: %2;"
                           "}"
                           "QToolButton:checked,"
                           "QToolButton:pressed {"
                           "  background-color: %1;"
                           "  color: %2;"
                           "  border: 1px solid %3;"
                           "}")
                           .arg(PluginUiColorCss(bg),
                                PluginUiColorCss(fg),
                                PluginUiColorCss(border),
                                PluginUiColorCss(hover)));
}

inline void PluginUiApplyPrimaryButton(QPushButton* btn)
{
    if(!btn)
    {
        return;
    }
    btn->setDefault(true);
    btn->setAutoDefault(true);
}

inline void PluginUiSetRgbSwatchButton(QPushButton* btn, int r, int g, int b)
{
    if(!btn)
    {
        return;
    }
    // maximumWidth/Height default to QWIDGETSIZE_MAX — never treat that as a pixel size
    // (pack-editor color buttons used to explode the props column with huge icons).
    auto resolve = [](int max_v, int min_v, int fallback) -> int {
        if(max_v > 0 && max_v < QWIDGETSIZE_MAX)
        {
            return max_v;
        }
        if(min_v > 0)
        {
            return min_v;
        }
        return fallback;
    };
    int w = resolve(btn->maximumWidth(), btn->minimumWidth(), 40);
    int h = resolve(btn->maximumHeight(), btn->minimumHeight(), 30);
    w = std::max(4, w - 2);
    h = std::max(4, h - 2);
    QPixmap pm(w, h);
    pm.fill(QColor(r, g, b));
    btn->setIcon(QIcon(pm));
    btn->setIconSize(QSize(w, h));
    btn->setText(QString());
}

inline QFrame* PluginUiWrapInSettingsPanel(QWidget* inner, int inner_margin = 6)
{
    if(!inner)
    {
        return nullptr;
    }
    QFrame* panel = new QFrame();
    panel->setFrameShape(QFrame::StyledPanel);
    panel->setFrameShadow(QFrame::Sunken);
    panel->setAutoFillBackground(true);
    /* Shrink with the right detail scroll viewport — never force horizontal clip. */
    panel->setMinimumWidth(0);
    panel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
    if(inner)
    {
        inner->setMinimumWidth(0);
        inner->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
    }
    QVBoxLayout* panel_layout = new QVBoxLayout(panel);
    panel_layout->setContentsMargins(inner_margin, inner_margin, inner_margin, inner_margin);
    panel_layout->setSpacing(0);
    panel_layout->addWidget(inner);
    return panel;
}

/** Shared three-ways suffix for list delete buttons wired below. */
inline QString PluginUiDestructiveDeleteTooltip(const QString& action_summary,
                                                const QString& context_menu_label)
{
    return action_summary
        + QStringLiteral("\nAlso: Delete / Backspace when the list is focused, or right-click \u2192 ")
        + context_menu_label
        + QStringLiteral(".");
}

/** Delete/Backspace when the list is focused + right-click QMenu mirroring delete_button.
 *  Optional button_tip_lead sets the button tooltip with the shared three-ways suffix. */
inline void PluginUiWireListDestructiveDelete(QListWidget* list,
                                              QPushButton* delete_button,
                                              const QString& context_menu_label,
                                              const QString& accessible_name = QString(),
                                              const QString& button_tip_lead = QString())
{
    if(!list || !delete_button)
    {
        return;
    }

    if(!accessible_name.isEmpty())
    {
        delete_button->setAccessibleName(accessible_name);
    }
    if(!button_tip_lead.isEmpty())
    {
        delete_button->setToolTip(PluginUiDestructiveDeleteTooltip(button_tip_lead, context_menu_label));
    }

    list->setFocusPolicy(Qt::StrongFocus);
    list->setContextMenuPolicy(Qt::CustomContextMenu);

    const auto invoke_delete = [delete_button]() {
        if(delete_button->isEnabled())
        {
            delete_button->click();
        }
    };

    QObject::connect(list, &QWidget::customContextMenuRequested, list,
                     [list, delete_button, context_menu_label, invoke_delete](const QPoint& pos) {
                         QMenu menu(list);
                         QAction* act = menu.addAction(context_menu_label);
                         act->setEnabled(delete_button->isEnabled());
                         QAction* chosen = menu.exec(list->mapToGlobal(pos));
                         if(chosen == act)
                         {
                             invoke_delete();
                         }
                     });

    const auto add_delete_key = [list, invoke_delete](Qt::Key key) {
        QShortcut* shortcut = new QShortcut(QKeySequence(key), list);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        shortcut->setAutoRepeat(false);
        QObject::connect(shortcut, &QShortcut::activated, list, invoke_delete);
    };
    add_delete_key(Qt::Key_Delete);
    add_delete_key(Qt::Key_Backspace);
}

inline void PluginUiAddSectionBlock(QVBoxLayout* main_layout,
                                    const QString& title,
                                    const QString& tip,
                                    QWidget* body,
                                    QWidget** out_entire_section = nullptr,
                                    bool start_expanded = true)
{
    if(!main_layout || !body)
    {
        return;
    }

    EffectCollapsibleSection* section = new EffectCollapsibleSection(title, tip);
    section->setExpanded(start_expanded);
    section->setMinimumWidth(0);
    section->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
    section->bodyLayout()->addWidget(body);
    main_layout->addWidget(section);
    if(out_entire_section)
    {
        *out_entire_section = section;
    }
}

/** Puts a dialog over the OpenRGB window that holds its parent, on that window's screen, before
    it is shown. Without this a dialog from the plugin tab can open on another monitor: the tab's
    top window is not always the dialog's transient parent. anchor: a widget in that window, for a
    dialog made without a parent (default: the dialog's parent). */
inline void PluginUiCenterOverParent(QWidget* dialog, QWidget* anchor = nullptr)
{
    QWidget* parent = anchor ? anchor : (dialog ? dialog->parentWidget() : nullptr);
    if(!parent)
    {
        return;
    }
    QWidget* top = parent->window();
    dialog->winId();
    if(dialog->windowHandle() && top->windowHandle())
    {
        dialog->windowHandle()->setTransientParent(top->windowHandle());
    }
    if(!dialog->testAttribute(Qt::WA_Resized))
    {
        dialog->adjustSize();
    }
    QRect area(QPoint(0, 0), dialog->frameGeometry().size());
    area.moveCenter(top->frameGeometry().center());
    if(QScreen* screen = top->screen())
    {
        const QRect room = screen->availableGeometry();
        area.moveLeft(std::max(room.left(), std::min(area.left(), room.right() - area.width())));
        area.moveTop(std::max(room.top(), std::min(area.top(), room.bottom() - area.height())));
    }
    dialog->move(area.topLeft());
}

/* Wheel over a spin box, slider or combo that has no focus scrolls the page instead of changing
   the value (a stray wheel once removed whole layers). */
class PluginUiWheelGuard : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if(event->type() == QEvent::Wheel)
        {
            QWidget* w = qobject_cast<QWidget*>(watched);
            if(w && !w->hasFocus())
            {
                event->ignore();
                return true;
            }
        }
        return QObject::eventFilter(watched, event);
    }
};

inline void PluginUiGuardWheel(QWidget* widget)
{
    static PluginUiWheelGuard* guard = new PluginUiWheelGuard();
    if(widget->focusPolicy() == Qt::WheelFocus)
    {
        widget->setFocusPolicy(Qt::StrongFocus);
    }
    widget->removeEventFilter(guard);
    widget->installEventFilter(guard);
}

/* Guards every spin box, slider and combo under root (call again after adding more). Scroll bars
   are left alone: a scroll area hands them the wheel, and that is how it scrolls. */
inline void PluginUiGuardWheelIn(QWidget* root)
{
    for(QWidget* w : root->findChildren<QWidget*>())
    {
        if(qobject_cast<QScrollBar*>(w))
        {
            continue;
        }
        if(qobject_cast<QAbstractSpinBox*>(w) || qobject_cast<QAbstractSlider*>(w) || qobject_cast<QComboBox*>(w))
        {
            PluginUiGuardWheel(w);
        }
    }
}

/* base, or "base 2", "base 3"... the first one taken() says is free. */
template<typename Taken> std::string PluginUiUniqueName(const std::string& base, Taken taken)
{
    std::string name = base;
    for(int n = 2; taken(name); n++)
    {
        name = base + " " + std::to_string(n);
    }
    return name;
}

#endif
