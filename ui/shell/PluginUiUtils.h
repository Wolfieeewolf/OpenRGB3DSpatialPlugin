// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef PLUGIN_UI_UTILS_H
#define PLUGIN_UI_UTILS_H

#include "EffectCollapsibleSection.h"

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
#include <QSizePolicy>
#include <QToolButton>
#include <QWidget>
#include <QVBoxLayout>
#include <QColor>
#include <QFont>
#include <QIcon>
#include <QPalette>
#include <QPixmap>
#include <QString>
#include <QWidget>
#include <algorithm>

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
inline void PluginUiApplyControllerCardChrome(QFrame* frame, bool selected = false)
{
    if(!frame)
    {
        return;
    }

    frame->setFrameShape(QFrame::NoFrame);
    frame->setFrameShadow(QFrame::Plain);
    frame->setAutoFillBackground(false);

    // Prefer the host window palette so cards match once parented into OpenRGB.
    const QWidget* palette_source = frame->window() ? frame->window() : frame;
    const QPalette pal            = palette_source->palette();
    const QColor window           = pal.color(QPalette::Window);
    const QColor base             = pal.color(QPalette::Base);
    QColor card_bg                = pal.color(QPalette::Button);

    // Some host themes make Button identical to Window/Base; lift AlternateBase instead.
    if(!card_bg.isValid() || card_bg == window || card_bg == base)
    {
        card_bg = PluginUiBlendColors(base, pal.color(QPalette::AlternateBase), 0.65f);
    }
    if(selected)
    {
        card_bg = PluginUiBlendColors(card_bg, pal.color(QPalette::Highlight), 0.35f);
    }

    QColor border = pal.color(QPalette::Dark);
    if(!border.isValid() || border == card_bg)
    {
        border = PluginUiBlendColors(card_bg, QColor(0, 0, 0), 0.35f);
    }

    QColor btn_bg = pal.color(QPalette::Light);
    if(!btn_bg.isValid() || btn_bg == card_bg || btn_bg == window)
    {
        btn_bg = PluginUiBlendColors(card_bg, QColor(255, 255, 255), 0.14f);
    }
    QColor btn_border = pal.color(QPalette::Mid);
    if(!btn_border.isValid() || btn_border == btn_bg)
    {
        btn_border = PluginUiBlendColors(btn_bg, QColor(0, 0, 0), 0.28f);
    }
    const QColor btn_hover   = PluginUiBlendColors(btn_bg, QColor(255, 255, 255), 0.10f);
    const QColor btn_pressed = PluginUiBlendColors(btn_bg, pal.color(QPalette::Highlight), 0.22f);

    // Stylesheet is set on the card frame itself (no shared objectName) so Available,
    // In-Scene, and room-output cards all get the same chrome reliably.
    frame->setStyleSheet(QStringLiteral(
        "QFrame {"
        "  background-color: %1;"
        "  border: 1px solid %2;"
        "  border-radius: 5px;"
        "}"
        "QToolButton {"
        "  background-color: %3;"
        "  border: 1px solid %4;"
        "  border-radius: 4px;"
        "  padding: 2px 4px;"
        "}"
        "QToolButton:hover {"
        "  background-color: %5;"
        "}"
        "QToolButton:pressed,"
        "QToolButton:checked {"
        "  background-color: %6;"
        "}"
        "QToolButton:disabled {"
        "  background-color: %1;"
        "  border-color: %2;"
        "}")
                             .arg(PluginUiColorCss(card_bg),
                                  PluginUiColorCss(border),
                                  PluginUiColorCss(btn_bg),
                                  PluginUiColorCss(btn_border),
                                  PluginUiColorCss(btn_hover),
                                  PluginUiColorCss(btn_pressed)));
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

#endif
