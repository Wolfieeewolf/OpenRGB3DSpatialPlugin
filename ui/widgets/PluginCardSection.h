// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QWidget>

class QGroupBox;
class QToolButton;
class QVBoxLayout;

/** A tile inside a PluginCard (Documentation/UI-Cards.md): a small framed group that is always
    open. Its header shows the title, a short summary, a dot when anything differs from the default,
    and Reset (on hover). A section inside another tile draws as a plain sub-heading instead.
    The card shows one tab at a time; setTab() says which tab the tile belongs on. */
class PluginCardSection : public QWidget
{
    Q_OBJECT

public:
    explicit PluginCardSection(const QString& title, QWidget* parent = nullptr);

    /** Puts an existing titled group box (from a .ui form) inside a section with that title,
        in the same place in its layout; the box becomes flat and untitled. */
    static PluginCardSection* WrapGroupBox(QGroupBox* box, const QString& title);
    /** Every titled, non-checkable group box under root becomes a tile (WrapGroupBox). Safe to
        run again: wrapped boxes have no title left. Set property "pluginNoTile" to keep a box. */
    static void TileGroupBoxes(QWidget* root);
    /** Stops a group box painting its own frame and title (a flat box still draws a top line
        in some themes). Its children paint as usual. For boxes a tile already frames. */
    static void HideGroupBoxFrame(QGroupBox* box);
    /** Card rules for panels from .ui forms: captions on the left without a colon, and a
        muted paragraph at the top of a tile becomes that tile's (i) help. Safe to run again. */
    static void TidyPanel(QWidget* root);
    /** For a dialog: when it is first shown, its tab widgets get the flat tabs, its titled boxes
        become tiles and TidyPanel runs. */
    static void ApplyCardStyleOnShow(QWidget* dialog);

    QVBoxLayout* body() const { return body_; }

    void setTitle(const QString& title);
    void setHeaderToolTip(const QString& tip);
    /** Adds a paragraph of help: shown as an (i) after the title, read by hovering it. */
    void addHelp(const QString& text);
    /** No header: the body is always shown, without the indent. For a wrapper whose
        content brings its own sections. */
    void setFlat(bool flat);
    /** One line, shown dimmed beside the title; elided when there's no room. */
    void setSummary(const QString& summary);
    /** Shows the changed dot and the Reset button. */
    void setChanged(bool changed);

    /** The card tab this tile shows on (empty = the card's first tab). */
    void setTab(const QString& tab) { tab_ = tab; }
    /** setTab() on the section that holds this widget (or is it). */
    static void SetTabFor(QWidget* inside, const QString& tab);
    QString tab() const { return tab_; }
    /** For a tile above the ones of several tabs, as one that picks what they are about: it shows on all
        of the effect's tabs. */
    void setOnEveryTab(bool on) { every_tab_ = on; }
    bool isOnEveryTab() const { return every_tab_; }
    bool isFlat() const { return flat_; }
    /** Hidden because another card tab is showing; separate from the tile's own show/hide. */
    void setTabHidden(bool hidden);
    /** Whether the tile wants to be shown (ignores the tab). */
    bool isWanted() const { return wanted_; }
    void setVisible(bool visible) override;

signals:
    void resetRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(class QPaintEvent* event) override;
    bool event(QEvent* event) override;

private:
    friend class PluginCardSectionHeader;

    /** A framed tile (true) or a sub-heading inside another tile (false). */
    bool isTile() const;
    void updateMargins();

    QWidget* header_ = nullptr;
    QToolButton* reset_ = nullptr;
    QWidget* body_host_ = nullptr;
    QVBoxLayout* body_ = nullptr;
    QString title_;
    QString summary_;
    bool changed_ = false;
    QString tab_;
    bool every_tab_ = false;
    QString help_;
    bool flat_ = false;
    bool wanted_ = true;
    bool tab_hidden_ = false;
};
