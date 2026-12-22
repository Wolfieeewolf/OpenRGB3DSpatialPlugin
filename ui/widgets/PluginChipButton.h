// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "PluginTheme.h"

#include <QAbstractButton>

/** A button shaped like PluginStatusChip, to sit beside one in a card header: a small icon and a word.
    Painted from the host palette (Documentation/UI-Cards.md). */
class PluginChipButton : public QAbstractButton
{
    Q_OBJECT

public:
    explicit PluginChipButton(QWidget* parent = nullptr);

    void setAction(PluginTheme::Icon icon, const QString& text);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(class QPaintEvent* event) override;
    void changeEvent(class QEvent* event) override;

private:
    PluginTheme::Icon icon_ = PluginTheme::Icon::Play;
};
