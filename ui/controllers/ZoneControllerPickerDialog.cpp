// SPDX-License-Identifier: GPL-2.0-or-later

#include "ZoneControllerPickerDialog.h"
#include "ui_ZoneControllerPickerDialog.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

ZoneControllerPickerDialog::ZoneControllerPickerDialog(QWidget* parent)
    : QDialog(parent)
    , ui(new Ui::ZoneControllerPickerDialog)
{
    ui->setupUi(this);
    connect(ui->okButton, &QPushButton::clicked, this, &QDialog::accept);
    connect(ui->cancelButton, &QPushButton::clicked, this, &QDialog::reject);
}

ZoneControllerPickerDialog::~ZoneControllerPickerDialog()
{
    delete ui;
}

void ZoneControllerPickerDialog::setPromptText(const QString& text)
{
    ui->promptLabel->setText(text);
}

void ZoneControllerPickerDialog::setWindowTitleText(const QString& title)
{
    setWindowTitle(title);
}

void ZoneControllerPickerDialog::setEntries(const std::vector<Entry>& entries)
{
    checkboxes_.clear();
    QVBoxLayout* list_layout = ui->controllerListLayout;
    while(QLayoutItem* item = list_layout->takeAt(0))
    {
        if(QWidget* w = item->widget())
        {
            w->deleteLater();
        }
        delete item;
    }

    checkboxes_.reserve(entries.size());
    for(const Entry& entry : entries)
    {
        QCheckBox* checkbox = new QCheckBox(entry.label, ui->controllerListHost);
        checkbox->setChecked(entry.checked);
        list_layout->addWidget(checkbox);
        checkboxes_.push_back(checkbox);
    }
    list_layout->addStretch();
}

std::vector<bool> ZoneControllerPickerDialog::checkedStates() const
{
    std::vector<bool> out;
    out.reserve(checkboxes_.size());
    for(const QCheckBox* checkbox : checkboxes_)
    {
        out.push_back(checkbox && checkbox->isChecked());
    }
    return out;
}

void ZoneControllerPickerDialog::addNameField(const QString& initial, std::function<QString(const QString&)> check)
{
    if(name_edit_)
    {
        return;
    }
    QWidget* row = new QWidget(this);
    QFormLayout* form = new QFormLayout(row);
    form->setContentsMargins(0, 0, 0, 0);
    name_edit_ = new QLineEdit(initial, row);
    name_edit_->setPlaceholderText(tr("e.g. Gaming desk"));
    form->addRow(tr("Name:"), name_edit_);
    name_error_ = new QLabel(row);
    name_error_->setWordWrap(true);
    name_error_->hide();
    form->addRow(QString(), name_error_);
    ui->mainLayout->insertWidget(0, row);

    disconnect(ui->okButton, nullptr, this, nullptr);
    connect(ui->okButton, &QPushButton::clicked, this, [this, check]() {
        const QString error = check ? check(name()) : QString();
        if(!error.isEmpty())
        {
            name_error_->setText(error);
            name_error_->show();
            name_edit_->setFocus();
            return;
        }
        accept();
    });
    ui->okButton->setDefault(true);
}

QString ZoneControllerPickerDialog::name() const
{
    return name_edit_ ? name_edit_->text().trimmed() : QString();
}
