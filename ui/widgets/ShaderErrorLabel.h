// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SHADERERRORLABEL_H
#define SHADERERRORLABEL_H

#include <QLabel>
#include <QString>

/** Under an effect's settings: says why a look stays dark. Hidden while its shader works. */
class ShaderErrorLabel : public QLabel
{
public:
    explicit ShaderErrorLabel(QWidget* parent = nullptr) : QLabel(parent)
    {
        setObjectName(QStringLiteral("shaderErrorLabel"));
        setTextFormat(Qt::PlainText);
        setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        setWordWrap(true);
        setVisible(false);
    }

    /** `error` is what GpuField::Error() gives. */
    void ShowError(const QString& error)
    {
        if(error == error_)
        {
            return;
        }
        error_ = error;
        setText(QStringLiteral("This look can't run, so it stays dark. Its file may be older than the plugin: "
                               "get the newest looks and restart OpenRGB.\n\n")
                + error.left(280));
        setVisible(!error.isEmpty());
    }

private:
    QString error_;
};

#endif
