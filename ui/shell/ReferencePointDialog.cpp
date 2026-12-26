// SPDX-License-Identifier: GPL-2.0-or-later

#include "ReferencePointDialog.h"
#include "EffectSliderPromote.h"
#include "PluginUiUtils.h"
#include "RGBController.h"
#include "VirtualReferencePoint3D.h"
#include "ui_ReferencePointDialog.h"

#include <QColorDialog>

ReferencePointDialog::ReferencePointDialog(QWidget* parent)
    : QDialog(parent)
    , ui(new Ui::ReferencePointDialog)
{
    ui->setupUi(this);

    PluginUiApplyMutedSecondaryLabel(ui->helpLabel->label());
    AlignHBoxRowCaptions({ui->nameRow, ui->typeRow, ui->colorRow}, 72);

    const std::vector<std::string> type_names = VirtualReferencePoint3D::GetTypeNames();
    for(const std::string& type_name : type_names)
    {
        ui->typeCombo->addItem(QString::fromStdString(type_name));
    }

    ui->typeCombo->setAccessibleName(tr("Type"));
    ui->colorButton->setAccessibleName(tr("Pick a colour"));
    connect(ui->colorButton, &QPushButton::clicked, this, &ReferencePointDialog::onColorButtonClicked);
}

ReferencePointDialog::~ReferencePointDialog()
{
    delete ui;
}

void ReferencePointDialog::setCreateMode()
{
    setWindowTitle(tr("Create Reference Point"));
}

void ReferencePointDialog::setEditMode()
{
    setWindowTitle(tr("Edit Reference Point"));
}

void ReferencePointDialog::setDefaultColor(unsigned int rgb)
{
    color_rgb_ = rgb;
    PluginUiSetRgbSwatchButton(ui->colorButton,
                               (int)(rgb & 0xFF),
                               (int)((rgb >> 8) & 0xFF),
                               (int)((rgb >> 16) & 0xFF));
}

void ReferencePointDialog::loadFrom(const VirtualReferencePoint3D& point)
{
    ui->nameEdit->setText(QString::fromStdString(point.GetName()));
    const int type_index = static_cast<int>(point.GetType());
    ui->typeCombo->setCurrentIndex(type_index);
    setDefaultColor(point.GetDisplayColor());
}

QString ReferencePointDialog::name() const
{
    return ui->nameEdit->text().trimmed();
}

ReferencePointType ReferencePointDialog::type() const
{
    return static_cast<ReferencePointType>(ui->typeCombo->currentIndex());
}

unsigned int ReferencePointDialog::displayColorRgb() const
{
    return color_rgb_;
}

void ReferencePointDialog::onColorButtonClicked()
{
    const QColor current((color_rgb_ & 0xFF),
                         (color_rgb_ >> 8) & 0xFF,
                         (color_rgb_ >> 16) & 0xFF);
    const QColor chosen = QColorDialog::getColor(current, this, tr("Reference Point Colour"));
    if(!chosen.isValid())
    {
        return;
    }

    setDefaultColor(ToRGBColor(chosen.red(), chosen.green(), chosen.blue()));
}
