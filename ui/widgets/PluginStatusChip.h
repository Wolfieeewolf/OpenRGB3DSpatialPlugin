// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "PluginTheme.h"

#include <QWidget>

/** Short state text ("Mod linked", "Listening") in a pill tinted with the status colour.
    Painted from the host palette (Documentation/UI-Cards.md). Hidden while the text is empty. */
class PluginStatusChip : public QWidget
{
    Q_OBJECT

public:
    explicit PluginStatusChip(QWidget* parent = nullptr);

    void setStatus(const QString& text, PluginTheme::Status status);
    QString text() const { return text_; }
    PluginTheme::Status status() const { return status_; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(class QPaintEvent* event) override;
    void changeEvent(class QEvent* event) override;

private:
    QString text_;
    PluginTheme::Status status_ = PluginTheme::Status::Off;
};
