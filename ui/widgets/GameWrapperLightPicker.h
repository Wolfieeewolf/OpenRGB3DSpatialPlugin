// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QComboBox;
class QToolButton;
class QVBoxLayout;

/** One choice in a light dropdown: a placed light or a part of the room. */
struct GameWrapperLightOption
{
    QString id;    /**< stable id the caller maps back (empty = none) */
    QString label; /**< shown in the dropdown */
};

/** A list of light dropdowns: one row per light, + adds a row, × removes it.
 *  Used for every game wrapper channel card and each Chroma Link colour. */
class GameWrapperLightPicker : public QWidget
{
    Q_OBJECT

public:
    explicit GameWrapperLightPicker(QWidget* parent = nullptr);

    /** Lights first, then parts of the room under a separator. Keeps the current picks. */
    void SetOptions(const QVector<GameWrapperLightOption>& lights, const QVector<GameWrapperLightOption>& room);
    /** Rebuilds the rows from ids (unknown ids are kept so a light that is offline is not lost). */
    void SetSelection(const QStringList& ids);
    /** Picked ids, in row order, no blanks or repeats. */
    QStringList Selection() const;

signals:
    void SelectionChanged();

private:
    void AddRow(const QString& id);
    void FillCombo(QComboBox* combo, const QString& id) const;
    void RemoveRow(QWidget* row);
    QString LabelFor(const QString& id) const;

    QVBoxLayout* rows_layout_ = nullptr;
    QToolButton* add_btn_ = nullptr;
    QVector<QComboBox*> combos_;
    QVector<GameWrapperLightOption> lights_;
    QVector<GameWrapperLightOption> room_;
};
