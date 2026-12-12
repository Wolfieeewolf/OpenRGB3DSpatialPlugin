// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SETUPWIZARDSTRIPPATH_H
#define SETUPWIZARDSTRIPPATH_H

#include "SetupWizardDialog.h"
#include <QPointF>
#include <QWidget>

/* A strip drawn on a flat, to-scale grid of the room seen from one side: from above, or one
   wall seen from inside the room. The strip's corners are room points, so switching the view
   shows the same strip from another side; a strip can run along the floor, up a wall and over
   the ceiling. Click to add a corner (at the same depth as the last one), drag a corner to move
   it in this view's two directions, right-click a corner to remove it. Where you sit and the
   screens show faintly to trace against. Colours come from the palette only. */
class SetupWizardStripPath : public QWidget
{
    Q_OBJECT

public:
    enum View { TOP = 0, FRONT, BACK, LEFT, RIGHT };

    explicit SetupWizardStripPath(QWidget* parent = nullptr);

    void SetStrip(const SetupWizardStrip& strip);
    const SetupWizardStrip& Strip() const { return strip_; }
    void SetLedCount(int led_count);
    /* Room size, seat and screens, drawn behind the path. */
    void SetContext(const SetupWizardState& state);
    void SetView(int view);
    /* Snap to grid: a dragged or placed corner lands on the nearest grid line. */
    void SetSnap(bool on) { snap_ = on; }
    /* Each wall's own colour, the same on the grid's edge and on its view tab; floor and
       ceiling are muted. view is a View (TOP for the floor and ceiling). */
    static QColor WallColour(int view, const QPalette& palette);
    int  Selected() const { return selected_; }
    void SetSelected(int corner);

    QSize sizeHint() const override;
    bool  hasHeightForWidth() const override { return true; }
    int   heightForWidth(int width) const override;

signals:
    void Changed();              /* a corner moved */
    void SelectedChanged(int corner);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    float   ExtentU() const;
    float   ExtentV() const;
    void    ToView(float x, float y, float z, float& u, float& v) const;
    QPointF ToPixel(float x, float y, float z) const;
    QPointF CornerPixel(const SetupWizardStripCorner& corner) const;
    QPointF ViewToPixel(float u, float v) const;
    int     CornerAt(QPointF pixel) const;
    void    PlaceCorner(int corner, QPointF pixel);
    float   Scale() const;

    SetupWizardStrip strip_;
    /* The room, seat and screens it draws behind the strip; nothing else of the wizard. */
    struct Backdrop
    {
        float width_mm = 0.0f;
        float depth_mm = 0.0f;
        float height_mm = 0.0f;
        float seat_x_mm = 0.0f;
        float seat_y_mm = 0.0f;
        float seat_z_mm = 0.0f;
        std::vector<SetupWizardScreen> screens;
    };
    Backdrop context_;
    int  view_ = TOP;
    int  led_count_ = 0;
    int  selected_ = 0;
    int  dragging_ = -1;
    bool snap_ = true;
    float GridStep() const;
};

#endif
