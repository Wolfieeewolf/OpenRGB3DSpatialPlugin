// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperLightPicker.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

GameWrapperLightPicker::GameWrapperLightPicker(QWidget* parent) : QWidget(parent)
{
    QVBoxLayout* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(4);

    rows_layout_ = new QVBoxLayout();
    rows_layout_->setContentsMargins(0, 0, 0, 0);
    rows_layout_->setSpacing(4);
    outer->addLayout(rows_layout_);

    add_btn_ = new QToolButton(this);
    add_btn_->setText(QStringLiteral("+"));
    add_btn_->setAutoRaise(true);
    add_btn_->setToolTip(QStringLiteral("Add another light"));
    add_btn_->setAccessibleName(QStringLiteral("Add another light"));
    QHBoxLayout* add_row = new QHBoxLayout();
    add_row->setContentsMargins(0, 0, 0, 0);
    add_row->addStretch(1);
    add_row->addWidget(add_btn_);
    outer->addLayout(add_row);

    connect(add_btn_, &QToolButton::clicked, this, [this]() {
        /* Start the new row on the first light not picked yet. */
        const QStringList picked = Selection();
        QString next;
        for(const GameWrapperLightOption& o : lights_)
        {
            if(!picked.contains(o.id))
            {
                next = o.id;
                break;
            }
        }
        AddRow(next);
        emit SelectionChanged();
    });

    AddRow(QString());
}

QString GameWrapperLightPicker::LabelFor(const QString& id) const
{
    for(const GameWrapperLightOption& o : lights_)
        if(o.id == id)
            return o.label;
    for(const GameWrapperLightOption& o : room_)
        if(o.id == id)
            return o.label;
    return QString();
}

void GameWrapperLightPicker::FillCombo(QComboBox* combo, const QString& id) const
{
    QSignalBlocker block(combo);
    combo->clear();
    combo->addItem(QStringLiteral("No light"), QString());
    for(const GameWrapperLightOption& o : lights_)
    {
        combo->addItem(o.label, o.id);
        combo->setItemData(combo->count() - 1, o.label, Qt::ToolTipRole);
    }
    if(!room_.isEmpty())
    {
        combo->insertSeparator(combo->count());
        for(const GameWrapperLightOption& o : room_)
            combo->addItem(o.label, o.id);
    }
    int idx = combo->findData(id);
    if(idx < 0 && !id.isEmpty())
    {
        /* A saved light that is not in the room right now: keep it, marked. */
        combo->addItem(QStringLiteral("%1 (not in the room)").arg(id), id);
        idx = combo->count() - 1;
    }
    combo->setCurrentIndex(idx < 0 ? 0 : idx);
    combo->setToolTip(combo->currentText());
}

void GameWrapperLightPicker::AddRow(const QString& id)
{
    QWidget* row = new QWidget(this);
    QHBoxLayout* l = new QHBoxLayout(row);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(4);

    QComboBox* combo = new QComboBox(row);
    combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(12);
    combo->setAccessibleName(QStringLiteral("Light"));
    FillCombo(combo, id);
    l->addWidget(combo, 1);

    QToolButton* remove = new QToolButton(row);
    remove->setText(QStringLiteral("\u00D7"));
    remove->setAutoRaise(true);
    remove->setToolTip(QStringLiteral("Remove this light"));
    remove->setAccessibleName(QStringLiteral("Remove this light"));
    l->addWidget(remove);

    rows_layout_->addWidget(row);
    combos_.push_back(combo);

    connect(combo, QOverload<int>::of(&QComboBox::activated), this, [this, combo](int) {
        combo->setToolTip(combo->currentText());
        emit SelectionChanged();
    });
    connect(remove, &QToolButton::clicked, this, [this, row]() { RemoveRow(row); });
}

void GameWrapperLightPicker::RemoveRow(QWidget* row)
{
    QComboBox* combo = row->findChild<QComboBox*>();
    if(combos_.size() <= 1)
    {
        /* Always keep one dropdown: removing the last one just clears it. */
        if(combo)
            FillCombo(combo, QString());
    }
    else
    {
        combos_.removeAll(combo);
        rows_layout_->removeWidget(row);
        row->deleteLater();
    }
    emit SelectionChanged();
}

void GameWrapperLightPicker::SetOptions(const QVector<GameWrapperLightOption>& lights,
                                        const QVector<GameWrapperLightOption>& room)
{
    const QStringList keep = Selection();
    lights_ = lights;
    room_ = room;
    SetSelection(keep);
}

void GameWrapperLightPicker::SetSelection(const QStringList& ids)
{
    for(QComboBox* combo : combos_)
    {
        QWidget* row = combo->parentWidget();
        rows_layout_->removeWidget(row);
        row->deleteLater();
    }
    combos_.clear();
    if(ids.isEmpty())
        AddRow(QString());
    for(const QString& id : ids)
        AddRow(id);
}

QStringList GameWrapperLightPicker::Selection() const
{
    QStringList out;
    for(const QComboBox* combo : combos_)
    {
        const QString id = combo->currentData().toString();
        if(!id.isEmpty() && !out.contains(id))
            out << id;
    }
    return out;
}
