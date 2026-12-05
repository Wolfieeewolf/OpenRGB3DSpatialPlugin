// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef EFFECTCUSTOMHOST_H
#define EFFECTCUSTOMHOST_H

#include <QWidget>
#include <QVBoxLayout>

/** Empty QWidget host with a tight vertical layout for effect custom panels. */
class EffectCustomHost : public QWidget
{
public:
    explicit EffectCustomHost(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        QVBoxLayout* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(2);
    }
};

#endif
