// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "Action.h"
#include "ActionEditorHistory.h"
#include "ActionPlayer.h"
#include "ActionTimelineWidget.h"
#include "filesystem.h"
#include <QDialog>
#include <QElapsedTimer>

class QAction;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPropertyAnimation;
class QPushButton;
class QScrollArea;
class QSlider;
class QSpinBox;
class QTableWidget;
class QTimer;
class QToolButton;
class QWidget;
class ActionCurveBar;
class ActionGradientBar;
class ActionToolBar;
class PluginCardSection;
class OpenRGB3DSpatialTab;
struct ControllerTransform;

class ActionEditorDialog : public QDialog
{
    Q_OBJECT

public:
    explicit ActionEditorDialog(OpenRGB3DSpatialTab* tab, QWidget* parent = nullptr);
    ~ActionEditorDialog() override;

    void NewPack(const filesystem::path& save_dir);
    void EditPack(const filesystem::path& path);

signals:
    void packSaved(const QString& path);
    void previewStarted();

public slots:
    void stopPreview();

    void undo();
    void redo();

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void reject() override;

private:
    void buildUi();
    QWidget* buildTopBar();
    QWidget* buildTransportBar();

    /* The pack */
    bool readyForAnotherPack();
    void loadIntoUi();
    void showPack(int track_index, int clip_index);
    void showSaveFolder();
    void showWindow();
    void applyMetaToPack();
    filesystem::path newPackFolder() const;
    static QString sanitizeId(const QString& name);
    void onSave();
    void onDurationChanged(int value);
    void syncTimeSliderRanges();

    /* Its controllers */
    std::vector<int> sceneDevices() const;
    std::vector<int> packDevicesInOrder(const std::vector<int>& devices) const;
    std::string deviceKey(int device) const;
    std::vector<std::string> packDeviceNames() const;
    bool deviceSelectedForPack(const std::string& key) const;
    bool promptSelectControllers(std::vector<std::string>* devices);
    void mapController(const std::vector<Action::Track>& before, const std::string& from, int to, std::vector<bool>* drop);
    void onPickControllers();
    void onMapControllers();
    void onSceneZoneControllersReordered(const QString& scene_zone_name, const QVector<int>& controller_indices);

    /* The timeline and its clips */
    ActionTimelineWidget::Node buildControllerNode(const ControllerTransform& transform) const;
    void onRebuildTimelineModel();
    int ensureTrackForTarget(const Action::Target& target, const QString& label);
    void addClipAt(int row_index, int ms, const QString& effect_id = QString());
    Action::Clip* selectedClip();
    Action::Clip* pickClip(int track_index, int clip_index);
    bool hasClips() const;
    void onClipSelected(int track_index, int clip_index);
    void onRemoveClip();
    void onPlayheadChanged(int ms);
    void updateSelectionActions();
    /** Something about the pack changed: undo and a running preview take it in. */
    void packEdited();
    /** The same, for something the timeline draws. */
    void clipEdited();
    /** Draws the clips again soon: for sliders and dragged points, which change them many times a second. */
    void scheduleTimelineRefresh();

    /* Toolbar and drops */
    void onToolbarEffectClicked(const QString& effect_id);
    void onToolbarColorClicked(unsigned int rgb);
    void onToolbarGradientClicked(const QString& preset_id);
    void onToolbarCurveClicked(const QString& preset_id);
    void onColorApplied(int track_index, int clip_index, unsigned int rgb);
    void onColorDropped(int row_index, int ms, unsigned int rgb);
    void onGradientDropped(int row_index, int ms, const QString& preset_id);
    void onGradientPresetApplied(int track_index, int clip_index, const QString& preset_id);
    void onCurvePresetApplied(int track_index, int clip_index, const QString& preset_id);

    /* The selected clip's form */
    static void showData(QComboBox* combo, int data);
    void applyClipToForm();
    void showEffectSliders(const Action::Clip& clip);
    void applyFormToSelectedClip();
    void updatePropVisibility();
    void onClipFieldChanged();
    void onTypeChanged();
    void onFlipDirection();
    void onBrowseMediaPath();
    void updateCentreReadout();

    /* Colours */
    static void setColorButton(QPushButton* button, RGBColor color);
    static RGBColor colorFromButton(const QPushButton* button);
    void pickColor(QPushButton* button, const QString& title);
    void showClipColors(const Action::Clip& clip);
    void changeColorCount(bool add);
    void onGradientStopsChanged();
    void applyGradientPreset(Action::Clip* clip, const QString& preset_id) const;
    void onGradientPreset();
    void reloadGradients(const QString& show_id = QString());
    QString gradientLabel(const QString& id) const;
    void saveGradientPreset(const QString& id, const QString& label);
    void onSaveUserGradient();
    void onOverwriteGradientPreset(const QString& preset_id);
    void onDeleteGradientPreset(const QString& preset_id);
    void onResetGradientPreset(const QString& preset_id);

    /* Curves */
    void refillCurvePresets();
    void onCurvePointsChanged();
    void onCurvePresetChanged();
    void onSaveUserCurve();
    void onPeriodCurvePointsChanged();
    void onPeriodCurvePresetChanged();

    /* Motion keys: the clip's centre, size and axis animated over its length. */
    Action::MotionKey motionKeyFromForm(float at) const;
    static void placeClip(Action::Clip* clip, const Action::MotionKey& at);
    void showPlacement(const Action::MotionKey& at);
    void showMotionAtPlayhead();
    void refreshMotionTable();
    void motionChanged();
    void onMotionKeyAtPlayhead();
    void onMotionRemoveKey();
    void onMotionClear();
    void onMotionTableEdited(int row, int column);

    /* Preview */
    bool readyToPreview();
    void startPreview(std::vector<Action::Target> targets, int start_ms, const QString& status);
    void endPreview(const QString& status);
    Action::Pack previewPack() const;
    void setPlayingUi(bool playing);
    void onPreviewPack(int start_ms);
    void onPreviewRow(int row_index, int start_ms);
    void onPreviewTrack(int track_index, int start_ms);
    void playSelectedTrack();
    void togglePlayFromPlayhead();
    void goToStart();
    void onTick();
    void updateTimeReadout();
    /** Keeps the playhead in view while playing, turning the page with a short slide. */
    void followPlayhead();
    void syncZoomSlider(double pixels_per_second);
    void zoomToFit();

    /* Undo history: edits close a step after a short pause, or when a drag ends. */
    void scheduleHistoryCommit();
    void commitHistoryNow();
    void restoreSnapshot(const ActionEditorHistory::Snapshot& snapshot);
    void updateHistoryUi();
    bool hasUnsavedChanges() const;
    /** Asks to save, discard or cancel when there are unsaved changes; true = go ahead. */
    bool confirmLeaveUnsaved();
    void updateWindowTitle();

    OpenRGB3DSpatialTab* tab_ = nullptr;
    const filesystem::path toolbox_dir_;
    const filesystem::path gradients_file_;
    const filesystem::path curves_file_;
    filesystem::path save_dir_;
    filesystem::path pack_path_;
    Action::Pack pack_;
    bool suppress_ui_ = false;

    QLineEdit* name_edit_ = nullptr;
    QSpinBox* duration_spin_ = nullptr;
    QComboBox* loop_combo_ = nullptr;
    QComboBox* save_dest_combo_ = nullptr;
    QComboBox* movie_category_combo_ = nullptr;
    ActionToolBar* effect_toolbar_ = nullptr;
    ActionTimelineWidget* timeline_ = nullptr;
    QLabel* status_label_ = nullptr;

    QWidget* clip_props_ = nullptr;
    QComboBox* type_combo_ = nullptr;
    QSpinBox* start_spin_ = nullptr;
    QSpinBox* end_spin_ = nullptr;
    QSlider* start_slider_ = nullptr;
    QSlider* end_slider_ = nullptr;
    QSpinBox* period_spin_ = nullptr;
    QSpinBox* intensity_spin_ = nullptr;
    QSpinBox* min_intensity_spin_ = nullptr;
    QSpinBox* max_intensity_spin_ = nullptr;
    QComboBox* blend_combo_ = nullptr;
    QSpinBox* trail_spin_ = nullptr;
    QDoubleSpinBox* speed_spin_ = nullptr;
    QSpinBox* pulse_length_spin_ = nullptr;
    QComboBox* origin_ref_combo_ = nullptr;
    QSpinBox* origin_offset_x_spin_ = nullptr;
    QSpinBox* origin_offset_y_spin_ = nullptr;
    QSpinBox* origin_offset_z_spin_ = nullptr;
    QSpinBox* effect_size_spin_ = nullptr;
    QComboBox* direction_combo_ = nullptr;
    QComboBox* axis_space_combo_ = nullptr;
    QComboBox* play_bounds_combo_ = nullptr;
    QComboBox* axis_mode_combo_ = nullptr;
    QDoubleSpinBox* axis_yaw_spin_ = nullptr;
    QDoubleSpinBox* axis_pitch_spin_ = nullptr;
    QWidget* axis_yaw_row_ = nullptr;
    QWidget* axis_pitch_row_ = nullptr;
    QComboBox* curve_combo_ = nullptr;
    ActionCurveBar* curve_bar_ = nullptr;
    QComboBox* period_curve_combo_ = nullptr;
    ActionCurveBar* period_curve_bar_ = nullptr;
    QCheckBox* reverse_check_ = nullptr;
    QCheckBox* flip_h_check_ = nullptr;
    QCheckBox* flip_v_check_ = nullptr;
    QComboBox* rotate_combo_ = nullptr;
    QPushButton* flip_direction_button_ = nullptr;
    QPushButton* color_button_ = nullptr;
    QPushButton* color_to_button_ = nullptr;
    QPushButton* remove_clip_button_ = nullptr;
    QComboBox* gradient_preset_ = nullptr;
    QPushButton* delete_gradient_button_ = nullptr;
    QPushButton* remove_color_button_ = nullptr;
    QLabel* props_hint_ = nullptr;
    ActionGradientBar* gradient_bar_ = nullptr;
    PluginCardSection* direction_section_ = nullptr;
    QFormLayout* direction_form_ = nullptr;
    PluginCardSection* pulse_section_ = nullptr;
    /* The effect's own sliders, made again for each effect. */
    PluginCardSection* effect_section_ = nullptr;
    QWidget* effect_sliders_ = nullptr;
    std::vector<std::pair<std::string, QSpinBox*>> effect_spins_;
    std::string effect_spins_of_;
    PluginCardSection* placement_section_ = nullptr;
    QLabel* placement_centre_label_ = nullptr;
    QTableWidget* motion_table_ = nullptr;
    QPushButton* motion_remove_button_ = nullptr;
    QPushButton* motion_clear_button_ = nullptr;
    QCheckBox* motion_linear_check_ = nullptr;
    QLabel* motion_hint_ = nullptr;
    QWidget* color_to_row_ = nullptr;
    PluginCardSection* media_section_ = nullptr;
    QFormLayout* media_form_ = nullptr;
    QLineEdit* media_path_edit_ = nullptr;
    QLineEdit* media_text_edit_ = nullptr;
    QCheckBox* media_scroll_check_ = nullptr;

    /* Transport bar: play/stop from the playhead, go to start, follow, time, zoom. */
    QToolButton* preview_button_ = nullptr;
    QToolButton* preview_menu_button_ = nullptr;
    QToolButton* follow_button_ = nullptr;
    QLabel* time_label_ = nullptr;
    QSlider* zoom_slider_ = nullptr;
    QScrollArea* timeline_scroll_ = nullptr;
    QPropertyAnimation* follow_anim_ = nullptr;
    QPushButton* save_button_ = nullptr;

    QTimer* timer_ = nullptr;
    QTimer* timeline_refresh_timer_ = nullptr;
    Action::Player player_;
    /** The tracks a preview plays; empty = the whole pack. */
    std::vector<Action::Target> preview_targets_;
    /** Edited while it plays: the next tick takes it in. */
    bool preview_pack_dirty_ = false;
    QElapsedTimer wall_;
    int last_elapsed_ms_ = 0;
    int selected_track_ = -1;
    int selected_clip_ = -1;

    ActionEditorHistory history_;
    QTimer* history_timer_ = nullptr;
    bool restoring_history_ = false;
    QAction* undo_action_ = nullptr;
    QAction* redo_action_ = nullptr;
};
