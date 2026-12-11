// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SETUPWIZARDSTRIPPATH_H
#define SETUPWIZARDSTRIPPATH_H

#include "SetupWizardDialog.h"
#include <QPointF>
#include <QWidget>

/* A strip drawn on a flat, to-scale grid of the surface it is stuck to (desk or ceiling seen
   from above, or one wall seen from inside the room). Click to add a corner, drag a corner to
   move it, right-click a corner to remove it. Where you sit and the screens show faintly so
   the path can be traced against them. Colours come from the palette only. */
class SetupWizardStripPath : public QWidget
{
    Q_OBJECT

public:
    explicit SetupWizardStripPath(QWidget* parent = nullptr);

    void SetStrip(const SetupWizardStrip& strip);
    const SetupWizardStrip& Strip() const { return strip_; }
    void SetLedCount(int led_count);
    /* Room size, seat and screens, drawn behind the path. */
    void SetContext(const SetupWizardState& state);
    int  Selected() const { return selected_; }
    void SetSelected(int corner);

    /* Width and height of the surface in its own axes (mm). */
    float ExtentA() const;
    float ExtentB() const;

    QSize sizeHint() const override;
    bool  hasHeightForWidth() const override { return true; }
    int   heightForWidth(int width) const override;

signals:
    void Changed();              /* corners moved, added or removed */
    void SelectedChanged(int corner);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    QPointF ToPixel(float a, float b) const;
    void    FromPixel(QPointF pixel, float& a, float& b) const;
    QPointF Project(float x, float y, float z) const; /* a room point onto the surface, in pixels */
    int     CornerAt(QPointF pixel) const;
    void    PlaceCorner(int corner, QPointF pixel);
    float   Scale() const;

    SetupWizardStrip strip_;
    SetupWizardState context_;
    int  led_count_ = 0;
    int  selected_ = 0;
    int  dragging_ = -1;
};

#endif
