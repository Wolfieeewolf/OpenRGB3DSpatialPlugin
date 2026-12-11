// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SETUPWIZARDHOWTO_H
#define SETUPWIZARDHOWTO_H

#include <QWidget>

class QCheckBox;
class QLabel;
class SetupWizardHowToPicture;

/* The page shown before a wizard step the first time it is reached: a simple, slow drawing of
   what to measure, a few plain sentences and a worked example. Nothing blinks or flashes; the
   drawing only moves smoothly. Colours come from the palette. */
class SetupWizardHowTo : public QWidget
{
public:
    enum Kind { ROOM = 0, SEAT, SCREENS, DEVICES, STRIPS };

    explicit SetupWizardHowTo(QWidget* parent = nullptr);

    void SetKind(int kind);
    /* "Don't show these again": the dialog saves it when it closes. */
    QCheckBox* HideBox() const { return hide_; }

private:
    QLabel*                  title_ = nullptr;
    SetupWizardHowToPicture* picture_ = nullptr;
    QLabel*                  text_ = nullptr;
    QLabel*                  example_ = nullptr;
    QLabel*                  needs_ = nullptr;
    QCheckBox*               hide_ = nullptr;
};

#endif
