// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef ZONECONTROLLERPICKERDIALOG_H
#define ZONECONTROLLERPICKERDIALOG_H

#include <QDialog>
#include <QString>
#include <functional>
#include <vector>

class QCheckBox;
class QLabel;
class QLineEdit;

namespace Ui {
class ZoneControllerPickerDialog;
}

class ZoneControllerPickerDialog : public QDialog
{
    Q_OBJECT

public:
    struct Entry
    {
        QString label;
        bool    checked = false;
    };

    explicit ZoneControllerPickerDialog(QWidget* parent = nullptr);
    ~ZoneControllerPickerDialog() override;

    void setPromptText(const QString& text);
    void setWindowTitleText(const QString& title);
    void setEntries(const std::vector<Entry>& entries);

    std::vector<bool> checkedStates() const;

    /** Adds a name field above the list. check returns an error to show under it, or an empty
        string to let OK through. */
    void addNameField(const QString& initial, std::function<QString(const QString&)> check);
    QString name() const;

private:
    Ui::ZoneControllerPickerDialog* ui = nullptr;
    std::vector<QCheckBox*>         checkboxes_;
    QLineEdit*                      name_edit_ = nullptr;
    QLabel*                         name_error_ = nullptr;
};

#endif
