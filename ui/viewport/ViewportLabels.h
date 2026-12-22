// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QColor>
#include <QFont>
#include <QRectF>
#include <QString>
#include <QWidget>

#include <vector>

/** Says on a 3D widget why it stays empty when GpuSupport::QtMatches() is false; otherwise does nothing. */
void AddQtMismatchNote(QWidget* view);

/** Text over the 3D view (wall names, turn readout, tool name). Lies see-through over the whole view
    and under its buttons, lets the mouse through, and only repaints when a label changes or moves. */
class ViewportLabels : public QWidget
{
public:
    struct Label
    {
        QString text;
        QRectF  box;
        QColor  color;
        bool    on_panel = false; /* centred on a dark rounded panel */

        bool operator==(const Label& other) const
        {
            return text == other.text && box == other.box && color == other.color && on_panel == other.on_panel;
        }
    };

    explicit ViewportLabels(QWidget* view);

    static QFont LabelFont();
    void SetLabels(std::vector<Label> labels);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    std::vector<Label> labels_;
};
