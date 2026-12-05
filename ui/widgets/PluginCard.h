// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "PluginTheme.h"

#include <QIcon>
#include <QWidget>

class QHBoxLayout;
class QLabel;
class QVBoxLayout;
class PluginStatusChip;

/** A rounded card painted from the host palette (Documentation/UI-Cards.md): a header with an
    icon, title, one-line subtitle, status chip and an optional trailing widget, then a body.
    Children are normal Qt widgets; nothing is styled with a stylesheet. */
class PluginCard : public QWidget
{
    Q_OBJECT

public:
    explicit PluginCard(QWidget* parent = nullptr);

    void setIcon(const QIcon& icon);
    void setTitle(const QString& title);
    void setSubtitle(const QString& subtitle);
    /** Empty text hides the chip. */
    void setStatus(const QString& text, PluginTheme::Status status);
    /** A widget at the right end of the header (e.g. an eye toggle). The card takes ownership. */
    void setHeaderWidget(QWidget* widget);
    void setSelected(bool selected);

    /** Quick controls and sections go here, in order. */
    QVBoxLayout* body() const { return body_; }

protected:
    void paintEvent(class QPaintEvent* event) override;

private:
    QLabel* icon_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* subtitle_ = nullptr;
    PluginStatusChip* chip_ = nullptr;
    QHBoxLayout* header_ = nullptr;
    QWidget* header_widget_ = nullptr;
    QVBoxLayout* body_ = nullptr;
    bool selected_ = false;
};
