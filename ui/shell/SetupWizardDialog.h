// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SETUPWIZARDDIALOG_H
#define SETUPWIZARDDIALOG_H

#include <QDialog>
#include <functional>
#include <string>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QPushButton;
class QStackedWidget;
class QVBoxLayout;
class QWidget;
class WallDistanceRow;
class RoomSketch;

/* Setup wizard, stage 1a (Documentation/setup-wizard-plan.md): room, where you sit, screens.
   Everything is in millimetres in the room frame (origin front-left floor corner, +X right,
   +Y up, +Z towards the back wall; the front wall is the one you face at your screen).
   Nothing changes until Finish; the caller applies the result. */

struct SetupWizardScreen
{
    bool        use = true;
    std::string name;
    std::string capture_id;
    std::string capture_label;
    float       width_mm = 527.0f;
    float       height_mm = 296.0f;
    float       x_mm = 0.0f;  /* centre of the screen */
    float       y_mm = 0.0f;
    float       z_mm = 0.0f;
    float       yaw_deg = 0.0f;
};

struct SetupWizardState
{
    std::string room_name;
    float width_mm = 3000.0f;   /* left wall to right wall */
    float depth_mm = 3000.0f;   /* front wall to back wall */
    float height_mm = 2500.0f;  /* floor to ceiling */
    float seat_x_mm = 1500.0f;  /* your head when sitting */
    float seat_y_mm = 1150.0f;
    float seat_z_mm = 900.0f;
    std::vector<SetupWizardScreen> screens;
};

class SetupWizardDialog : public QDialog
{
    Q_OBJECT

public:
    /* fill_capture(combo, preferred_source_id): fills a screen-capture combo (host's list). */
    SetupWizardDialog(const SetupWizardState& start,
                      std::function<void(QComboBox*, const std::string&)> fill_capture,
                      std::function<std::string(const QComboBox*)> capture_id_of,
                      std::function<std::string(const QComboBox*)> capture_label_of,
                      QWidget* parent = nullptr);

    SetupWizardState Result() const;

private:
    void GoTo(int page);
    void UpdateSketch();
    QWidget* BuildRoomPage();
    QWidget* BuildSeatPage();
    QWidget* BuildScreensPage();
    QWidget* BuildFinishPage();
    void RefreshSummary();

    SetupWizardState state_;
    std::function<void(QComboBox*, const std::string&)> fill_capture_;
    std::function<std::string(const QComboBox*)> capture_id_of_;
    std::function<std::string(const QComboBox*)> capture_label_of_;

    QListWidget*    steps_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QPushButton*    back_ = nullptr;
    QPushButton*    next_ = nullptr;
    RoomSketch*     sketch_ = nullptr;

    QDoubleSpinBox* room_w_ = nullptr;
    QDoubleSpinBox* room_d_ = nullptr;
    QDoubleSpinBox* room_h_ = nullptr;

    WallDistanceRow* seat_side_ = nullptr;
    WallDistanceRow* seat_depth_ = nullptr;
    WallDistanceRow* seat_height_ = nullptr;

    struct ScreenUi
    {
        class QCheckBox* use = nullptr;
        QComboBox*       capture = nullptr;
        QDoubleSpinBox*  width = nullptr;
        QDoubleSpinBox*  height = nullptr;
        WallDistanceRow* side = nullptr;
        WallDistanceRow* depth = nullptr;
        WallDistanceRow* up = nullptr;
        class QCheckBox* face_seat = nullptr;
        float            keep_yaw = 0.0f;
        std::string      name;
    };
    std::vector<ScreenUi> screen_ui_;
    QLabel* summary_ = nullptr;
};

#endif
