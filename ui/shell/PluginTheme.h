// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

/* Shared look for plugin tool bars, timelines and cards. Every colour comes from the widget's
   palette, so it follows whatever theme OpenRGB uses (light or dark); the accent is the
   palette's Highlight. Icons are drawn in code and recoloured to match. */

#include <QColor>
#include <QIcon>
#include <QPalette>
#include <QRectF>
#include <QString>

class QAbstractButton;
class QLabel;
class QPainter;
class QStyleOptionViewItem;
class QToolButton;
class QWidget;

class QAbstractSpinBox;

namespace PluginTheme
{

enum class Icon
{
    Undo,
    Redo,
    Play,
    Pause,
    Stop,
    ToStart,
    Snap,
    Follow,
    ZoomIn,
    ZoomOut,
    ZoomFit,
    Save,
    Marker,
    Tap,
    Loop,
    Add,
    Remove,
    Grip,
    Menu,
    /* 3D view tools */
    Move,
    Rotate,
    Scale,
    Skew,
    FreeMove,
    Frame,
    Home,
    Keyboard,
    Edit,
    /* Effect types (library rows, the layer card) */
    Volume,
    Audio,
    Shader,
    Reactive,
    Ambilight,
    MovieSync,
    Game,
    Layer,
};

/* Card layout sizes (Documentation/UI-Cards.md): one set, so every tab is equally compact. */
constexpr int kCardRadius = 10;
constexpr int kTileRadius = 8;
constexpr int kCardPadding = 10;
constexpr int kSectionHeaderHeight = 28;
constexpr int kLayerRowHeight = 32;
constexpr int kCardColumnWidth = 300;

enum class Status
{
    Off,     /* idle, not connected: muted text */
    Active,  /* running, linked, listening: the theme's highlight */
    Warning, /* needs attention */
    Error,   /* failed */
};

bool IsDark(const QPalette& palette);
/** Card background: the theme's Base, a step deeper in dark themes. */
QColor CardFill(const QPalette& palette);
/** Tile background inside a card: a step deeper than the card. */
QColor TileFill(const QPalette& palette);
/** A spin box that reads as a plain bold value: its box only shows on hover or while typing. */
void MakePlainValueBox(QAbstractSpinBox* spin);

/** Colour for a status chip or dot. Active and Off come from the palette; Warning and Error are a
    fixed amber and red (the same meaning in every theme), lightened on dark themes. */
QColor StatusColor(const QPalette& palette, Status status);

/** Muted text: the palette's text at reduced alpha (summaries, subtitles, hints). */
QColor MutedText(const QPalette& palette);
/** Give a label the muted text colour. */
void MuteLabel(QLabel* label);

/** Palette text colour at an alpha chosen for light or dark themes (lines, grids, hints). */
QColor Line(const QPalette& palette, int light_alpha, int dark_alpha);

QColor Accent(const QPalette& palette);

QColor WithAlpha(QColor color, int alpha);

/** Icon in the palette's text colour, with a dimmed disabled state. */
QIcon MakeIcon(Icon icon, const QPalette& palette, int size = 18);

/** Icon for an effect library category ("Volume", "Audio", "Game", ...); Layer when unknown. */
Icon IconForCategory(const QString& category);

/** Flat, rounded icon button: clear until hovered, accent tint when checked. */
QToolButton* MakeToolButton(Icon icon, const QString& tooltip, QWidget* parent, bool checkable = false);

/** Paint every QToolButton inside a bar the same flat way (call once on the bar, after its
    buttons exist). Painted from the palette; no style sheet. */
void ApplyFlatToolBar(QWidget* bar);

/** Rounded card outline: dark edge normally, accent edge when selected, dashed for ghosts. */
void PaintCardFrame(QPainter& painter, const QRectF& rect, const QColor& base, bool selected,
                    bool ghost, const QPalette& palette, qreal radius = 5.0);

/** Background of a one-line list row (library, layers): accent tint when selected, a light wash
    under the mouse, a hairline under it, and a dotted outline for keyboard focus. */
void PaintListRow(QPainter& painter, const QStyleOptionViewItem& option);

/** Thin vertical guide line, used for snap feedback and markers. */
void PaintGuideLine(QPainter& painter, qreal x, qreal top, qreal bottom, const QColor& color);

} // namespace PluginTheme
