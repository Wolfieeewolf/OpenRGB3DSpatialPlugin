// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SETUPWIZARDSTEPBAR_H
#define SETUPWIZARDSTEPBAR_H

#include <QStringList>
#include <QWidget>
#include <vector>

/* The wizard's steps across the top: numbered circles joined by a line, a tick on the steps
   done, the current one filled. Steps already reached can be clicked to go back to them.
   Colours come from the palette only. */
class SetupWizardStepBar : public QWidget
{
    Q_OBJECT

public:
    explicit SetupWizardStepBar(const QStringList& names, QWidget* parent = nullptr);

    void SetHidden(int step, bool hidden);
    bool IsHidden(int step) const;
    void SetCurrent(int step, int reached);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void StepClicked(int step);

protected:
    void paintEvent(class QPaintEvent* event) override;
    void mousePressEvent(class QMouseEvent* event) override;
    void mouseMoveEvent(class QMouseEvent* event) override;

private:
    std::vector<int> Visible() const;
    QPointF          Centre(int slot, int slot_count) const;
    int              StepAt(QPointF pixel) const;

    QStringList       names_;
    std::vector<bool> hidden_;
    int current_ = 0;
    int reached_ = 0;
};

#endif
