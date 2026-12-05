// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QWidget>

class QGroupBox;
class QToolButton;
class QVBoxLayout;

/** A folding section inside a PluginCard (Documentation/UI-Cards.md). The header shows a chevron,
    the title, a summary of the current settings (so it rarely needs opening), a dot when anything
    differs from the default, and Reset. Starts folded. Click, Space or Enter on the header toggles. */
class PluginCardSection : public QWidget
{
    Q_OBJECT

public:
    explicit PluginCardSection(const QString& title, QWidget* parent = nullptr);

    /** Puts an existing titled group box (from a .ui form) inside a section with that title,
        in the same place in its layout; the box becomes flat and untitled. */
    static PluginCardSection* WrapGroupBox(QGroupBox* box, const QString& title, bool expanded);

    QVBoxLayout* body() const { return body_; }

    void setTitle(const QString& title);
    void setHeaderToolTip(const QString& tip);
    /** No header: the body is always shown, without the indent. For a wrapper whose
        content brings its own sections. */
    void setFlat(bool flat);
    /** One line, shown dimmed beside the title; elided when there's no room. */
    void setSummary(const QString& summary);
    /** Shows the changed dot and the Reset button. */
    void setChanged(bool changed);
    void setExpanded(bool expanded);
    bool isExpanded() const { return expanded_; }

signals:
    void expandedChanged(bool expanded);
    void resetRequested();

private:
    friend class PluginCardSectionHeader;

    QWidget* header_ = nullptr;
    QToolButton* reset_ = nullptr;
    QWidget* body_host_ = nullptr;
    QVBoxLayout* body_ = nullptr;
    QString title_;
    QString summary_;
    bool changed_ = false;
    bool expanded_ = false;
};
