// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef OPENRGB3DSPATIALTAB_H
#define OPENRGB3DSPATIALTAB_H

#include <QWidget>
#include <QPushButton>
#include <QComboBox>
#include <QSlider>
#include <QLabel>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QListWidget>
#include <QCheckBox>
#include <QTimer>
#include <QElapsedTimer>
#include <QScrollArea>
#include <QTabWidget>
#include <QLineEdit>
#include <QProgressBar>
#include <QHash>
#include <QVector3D>
#include <utility>
#include <vector>
#include <string>
#include <memory>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <nlohmann/json.hpp>
#include "filesystem.h"

class PluginCard;
class PluginChipButton;
class EffectPlacementSection;
class QTabBar;
class QHideEvent;
class QShowEvent;
struct LampArrayLayout;

namespace Action
{
struct Pack;
struct ApplySpatialContext;
}

#include "OpenRGBPluginInterface.h"
#include "LEDPosition3D.h"
#include "LEDViewport3D.h"
#include "VirtualController3D.h"
#include "VirtualReferencePoint3D.h"
#include "DisplayPlane3D.h"
#include "SceneProp3D.h"
#include "SpatialEffectTypes.h"
#include "SpatialEffect3D.h"
#include "EffectListManager3D.h"
#include "EffectInstance3D.h"
#include "StackPreset3D.h"
#include "ZoneManager3D.h"
#include "SpatialControllerEntryKey.h"
#include "gpu/EffectGpu.h"
#include "SpatialControllerListBacking.h"

class SpatialControllerCardList;
class SpatialControllerCardWidget;
class GridSettingsPanel;
class ViewportOverlay;
class SceneTransformPanel;
class SceneObjectEditHostPanel;
class ObjectCreatorTabPanel;
class ControllerListPanel;
class PositionAxisDragController;
class EffectGlobalSettingsPanel;

namespace Ui
{
class OpenRGB3DSpatialTab;
}

/* The biggest room the Setup tab offers, in mm (10 m). */
constexpr double kRoomMaxMm = 10000.0;
/* What a saved layout may hold: a damaged file must not make a room nothing can draw. */
constexpr float kSavedRoomMinMm = 100.0f;
constexpr float kSavedRoomMaxMm = 1000000.0f;

class OpenRGB3DSpatialTab : public QWidget
{
    Q_OBJECT

    friend class GridSettingsPanel;
    friend class SceneTransformPanel;
    friend class ObjectCreatorTabPanel;
    friend class ControllerListPanel;
    friend class EffectLibraryPanel;
    friend class EffectStackPanel;
    friend class ActionsPanel;
    friend class TriggersPanel;
    friend class ActionEditorDialog;
    friend class ZonesPanel;
    friend class EffectGlobalSettingsPanel;
    friend class AudioInputPanel;
    friend class SceneObjectEditHostPanel;
    friend class SceneObjectSpacingPanel;
    friend class PositionAxisDragController;
    friend class DisplayPlaneDialog;

public:
    explicit OpenRGB3DSpatialTab(OpenRGBPluginAPIInterface* rm, QWidget *parent = nullptr);
    ~OpenRGB3DSpatialTab();

    void SavePluginUiSettings();

    void OnProfileAboutToLoad();
    void OnProfileLoad(const nlohmann::json& profile_data);
    nlohmann::json OnProfileSave();

    /* Turning the plugin off and on: OpenRGB does not send the profile again, so the plugin hands
       the scene, effects and unsaved changes to the next tab itself. */
    nlohmann::json SessionState() const;
    void RestoreSessionLater(nlohmann::json state) { pending_session_ = std::move(state); }

    /* Rooms: named scene layouts (room, devices, screens, points, props, zones) saved by the
       plugin and shared by OpenRGB profiles. A profile stores which room it uses plus a copy
       of the layout as a fallback. Empty current room = the profile's own copy. */
    static const char* DefaultRoomName() { return "My room"; }
    std::vector<std::string> ListRooms() const;
    bool ReadRoom(const std::string& name, nlohmann::json& layout_out) const;
    bool WriteRoom(const std::string& name, const nlohmann::json& layout) const;
    bool DeleteRoom(const std::string& name) const;
    /** True when a saved room would use the same file as name (names that differ only in
        characters a file name can't hold share one file). */
    bool RoomNameTaken(const std::string& name) const;
    /** Index of the custom controller with this name, other than skip_idx (-1: none); -1 if none. */
    int  FindCustomController(const std::string& name, int skip_idx = -1) const;
    /** Adds a new custom controller, saves it to its own file, and returns its index. */
    int  AddNewCustomController(std::unique_ptr<VirtualController3D> controller);
    bool CustomControllerNameTaken(const std::string& name, int skip_idx = -1) const
    {
        return FindCustomController(name, skip_idx) >= 0;
    }
    const std::string& CurrentRoom() const { return current_room_; }
    /** Deletes the current room's file; the scene stays, as the profile's own copy. */
    void DeleteCurrentRoom();
    bool LayoutDirty() const { return layout_dirty; }
    /** Loads a saved room into the scene and links the current profile to it. */
    bool SwitchToRoom(const std::string& name);
    /** Creates an empty room (default 3 x 3 m room, same grid, nothing placed) and switches to it. */
    bool StartEmptyRoom(const std::string& name);
    /** What CopyRoom takes from the source room; anything left out starts empty. */
    enum RoomCopyPart
    {
        ROOM_COPY_SIZE    = 1,   /* room size and grid */
        ROOM_COPY_MARKERS = 2,   /* where you sit and other reference points */
        ROOM_COPY_SCREENS = 4,
        ROOM_COPY_DEVICES = 8,   /* devices, strips, custom controllers and zones */
        ROOM_COPY_PROPS   = 16,
        ROOM_COPY_ALL     = 31,
    };
    /** Saves a copy of a room (empty source = this scene) under a new name and switches to it. */
    bool CopyRoom(const std::string& source, const std::string& name, int parts);
    /** True when the scene has anything placed (the New room window offers to copy it). */
    bool LayoutHasItems() const;

    double EffectiveGridScaleMm() const;
    void SetScenePositionControlsMm(double x_mm, double y_mm, double z_mm);
    void ApplyScenePositionAbsoluteMm(int axis, double value_mm);
    void ScenePositionAxisLimitsMm(int axis, double& min_mm, double& max_mm) const;

    /** Pause spatial stack, then drive hardware + viewport from an Actions. */
    void PrepareActionPreview();
    void ApplyActionPreviewFrame(const Action::Pack& pack, int local_ms, bool force_hw_update = false);
    /** Apply pack using a stack layer's zone / Spatial Anchor / bounds (Movie Sync). */
    void ApplyActionPreviewFrame(const Action::Pack& pack,
                                     int local_ms,
                                     bool force_hw_update,
                                     SpatialEffect3D* layer_effect);
    /** Black out Action preview LEDs (once packs finished / stop). */
    void ClearActionPreview(bool force_hw_update = true, SpatialEffect3D* layer_effect = nullptr);
    const std::vector<std::unique_ptr<ControllerTransform>>& GetControllerTransforms() const
    {
        return controller_transforms;
    }
    std::vector<std::unique_ptr<ControllerTransform>>* GetControllerTransformsMutable()
    {
        return &controller_transforms;
    }
    ZoneManager3D* GetZoneManager() { return zone_manager.get(); }
    const ZoneManager3D* GetZoneManager() const { return zone_manager.get(); }
    /** Full room AABB for Action Room/field sampling (never LED cluster). */
    bool GetActionRoomWorldBounds(Action::ApplySpatialContext* out) const;

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

signals:
    /** The room list or the current room changed (for the room picker). */
    void roomsChanged();
    void GridLayoutChanged();

private slots:
    void startEffectClicked();
    void stopEffectClicked();

    void controllerSelected(int index);
    void viewportControllerSelected(int transform_index);
    void viewportDisplayPlaneSelected(int plane_index);
    void viewportScenePropSelected(int prop_index);
    void controllerPositionChanged(int index, float x, float y, float z);
    void controllerRotationChanged(int index, float x, float y, float z);

    void availableCardAdd(SpatialControllerEntryKey key,
                             int                            granularity,
                             int                            item_index,
                             float                          spacing_x_mm,
                             float                          spacing_y_mm,
                             float                          spacing_z_mm);
    void sceneCardRemove(int scene_list_row);
    void removeControllerClicked();
    void removeControllerFromViewport(int index);
    void clearAllClicked();
    void sceneControllerCardsSelectionChanged(int scene_list_row);
    void sceneCardEdit(int scene_list_row);

    void ShowSceneObjectEditPanel(int scene_list_row, bool sync_scene_selection = true);
    void HideSceneObjectEditPanel();
    void SyncSceneObjectSpacingPanel();
    void EditCustomControllerForCurrentSceneSelection();
    void EditReferencePointForCurrentSceneSelection();
    void EditDisplayPlaneForCurrentSceneSelection();
    void EditScenePropForCurrentSceneSelection();
    void FocusObjectCreatorTab();
    /** Opens an edit form in the Object Creator's edit tile (no pop-up). show_section picks the page. */
    void OpenObjectEditor(QDialog* dialog, const std::function<void()>& show_section,
                          std::function<void(QDialog*)> on_accept);

    /** Setup wizard (room, where you sit, screens, devices, strips) for the current room. */
    void OpenSetupWizard();
    /** The wizard for a room that does not exist yet: it is made, empty, when Finish is pressed. */
    void OpenSetupWizardForNewRoom(const std::string& name);
    /** "Add with wizard" on an Available Controllers card: the Devices page for one device. */
    void OpenSetupWizardForDevice(int ctrl_idx);
    void createCustomControllerClicked();
    void importCustomControllerClicked();
    /** Find layout: make a device's layout yourself, build it from the layout the device reports
        (HID LampArray), or save its info to ask for help. */
    void deviceInfoClicked();
    void exportCustomControllerClicked();
    void editCustomControllerClicked();
    void deleteCustomControllerClicked();
    void customControllerSelectionChanged(int row);
    void addRefPointClicked();
    void editReferencePointClicked();
    void removeRefPointClicked();
    void referencePointsListSelectionChanged(int row);
    void refPointSelected(int index, bool from_scene_controller_list = false);
    void refPointPositionChanged(int index, float x, float y, float z);

    void createZoneClicked();
    void editZoneClicked();
    void deleteZoneClicked();
    void zoneSelected(int index);

    void effectTimerTimeout();
    /** Apply stack max FPS (or current UI effect) to effect_timer while playing. */
    void SyncEffectPlaybackTimer();
    void RenderEffectStack();
    /** Emitter + relay: light every relay layer's receivers from what its emitters show
        right now (effect stack, Action Editor, triggers, Movie Sync). Controllers it changes
        are added to touched when given. */
    void ApplyRoomRelayReceivers(std::unordered_set<RGBControllerInterface*>* touched);
    void gridSnapToggled(bool enabled);
    void rotateSnapToggled(bool enabled);
    void roomGuideLabelsToggled(bool enabled);
    void effectOriginChanged(int index);
    void effectBoundsChanged(int index);
    void effectVolumeShapeChanged(int index);
    void effectZoneChanged(int index);
    void UpdateSelectionInfo();
    void UpdateEffectOriginCombo();

    void effectLibraryCategoryChanged(int index);
    void effectLibraryGameChanged(int index);
    void effectLibrarySearchChanged(const QString& text);
    void effectLibraryAddItem(QListWidgetItem* item);
    /** New layers start as a box in the room instead of filling it. */
    bool effectLibraryAddsBox() const;
    void setEffectLibraryAddsBox(bool checked);
    void stackLayerVolumeToolsUnlockedToggled(int stack_index, bool unlocked);

    void startAllEffectsClicked();
    void stopAllEffectsClicked();
    void UpdateStartStopAllButtons();
    void removeEffectFromStackClicked();
    void effectStackToggleClicked(int row);
    void effectStackBlendClicked(int row, const QPoint& global_pos);
    void effectStackContextMenu(const QPoint& pos);
    void effectStackRowsMoved(int from, int to);
    void effectStackSelectionChanged(int index);
    void viewportEffectVolumeChanged(int stack_index);

    void saveStackPresetClicked();
    void loadStackPresetClicked();
    void deleteStackPresetClicked();

private:
    void UpdateDeviceList();
    void TryAttachMissingLayoutControllers();

    void PopulateAvailableItemCombo(const SpatialControllerEntryKey& key, int granularity, QComboBox* combo);
    QList<SpatialControllerEntryKey> GetAvailableControllerKeys() const;
    QList<QString>                   GetAvailableControllerTitles() const;
    QList<QString>                   GetAvailableControllerSubtitles() const;
    QList<bool>                      GetAvailableControllerGranularityFlags() const;
    bool                             ShowUndetectedAvailableControllers() const;
    void GetSuggestedSpacingForAvailableRgb(int controller_index, float& x_mm, float& y_mm, float& z_mm) const;
    void RememberAvailableRgbSpacingDraft(int controller_index, float x_mm, float y_mm, float z_mm);
    bool GetTransformLedSpacing(int transform_index, float& x_mm, float& y_mm, float& z_mm) const;
    void ApplyLedSpacingToTransform(int transform_index, float x_mm, float y_mm, float z_mm);
    /** Placed device's light output at full white, lumens (0 = Auto). Saved with the layout. */
    float GetTransformLightOutputLm(int transform_index) const;
    void SetTransformLightOutputLm(int transform_index, float lm);
    int  ControllerListRowToTransformIndex(int row) const;

    void ApplyPositionComponent(int axis, double value);
    void ApplyRotationComponent(int axis, double value);

private:
    /** First member, so it goes last: effects still free their GPU resources. */
    EffectGpu::Lifetime effect_gpu_;

    friend class SpatialControllerCardList;
    friend class SpatialControllerCardWidget;

    void bindUiPanels();
    void RunDeferredStartupTasks();
    void RunSetupWizard(int only_ctrl_idx, const std::string& new_room = std::string());
    struct SetupWizardState SetupWizardStart(int only_ctrl_idx, bool from_scene);
    std::vector<ControllerTransform*> ApplySetupWizard(const struct SetupWizardState& result);
    ControllerTransform* AddWizardStrip(const struct SetupWizardStrip& strip, const struct SetupWizardZone& zone_info,
                        const std::vector<RGBControllerInterface*>& controllers);
    /** Once, on the first show of an empty layout: offer the setup wizard. */
    void MaybeOfferSetupWizard();
    bool setup_wizard_offer_checked_ = false;
    /** The Wizard tab in the Setup tab's settings: how-to pages on/off and units. */
    void BuildWizardSettingsTab();
    void RefreshWizardSettingsTab();
    class QCheckBox* wizard_howto_box_ = nullptr;
    class QComboBox* wizard_units_combo_ = nullptr;
    void LoadDevices();
    nlohmann::json BuildLayoutJson() const;
    void LoadLayoutFromJSON(const nlohmann::json& layout_json);
    bool AppendLayoutControllerEntry(const nlohmann::json& controller_json,
                                     std::unordered_set<RGBControllerInterface*>& assigned_physical,
                                     std::unordered_map<RGBControllerInterface*, Vector3D>& physical_spacing_by_controller);
    bool LayoutControllerEntryIsInScene(const nlohmann::json& controller_json) const;

    void SetLayoutDirty(bool dirty = true);
    void ClearLayoutDirty();
    void UpdateProfileDirtyBanner();
    /** Bake Mapped lights hub from current controller layout (fixed ref like room box). */
    void RefreshMappedLightsAnchor();
    /** Refresh hub if needed and copy it onto a grid (no-op when bake fails). */
    void ApplyMappedLightsAnchorToGrid(GridContext3D& grid);
    /** Drive an effect's reference mode from the stack Spatial Anchor combo. */
    /** What the Spatial Anchor list says: the effects' centre. */
    struct StackOrigin
    {
        ReferenceMode mode = REF_MODE_ROOM_CENTER;
        Vector3D      point{0.0f, 0.0f, 0.0f}; /* REF_MODE_CUSTOM_POINT */
    };
    StackOrigin ChosenStackOrigin() const;
    void ApplyStackOriginComboToEffect(SpatialEffect3D* effect);
    /** Build the standard room grid with Mapped lights hub applied when valid. */
    GridContext3D MakeRoomGridWithMappedLightsAnchor();
    bool SaveCustomController(unsigned int index);
    int  IndexOfVirtualController(const VirtualController3D* controller) const;
    void LoadCustomControllers();
    void RebindCustomControllerDeviceMappings();
    bool LoadControllerFromJsonFile(const filesystem::path& json_path, bool replace_if_same_filename);
    void RemoveVirtualControllerFromLibrary(int index);
    void UpdateAvailableItemCombo();
    void RebuildAvailableControllerCards();
    void RebuildSceneControllerCards();

    int                       sceneControllerRowCount() const { return scene_controllers_.count(); }
    int                       sceneControllerCurrentRow() const { return scene_controllers_.currentRow(); }
    QString                   sceneControllerRowText(int row) const { return scene_controllers_.textAt(row); }
    bool                      sceneControllerRowHasUserRole(int row) const { return scene_controllers_.hasUserRole(row); }
    SpatialControllerEntryKey sceneControllerRowKey(int row) const;
    void AddControllerEntryToScene(int  ctrl_idx,
                                   int  granularity,
                                   int  item_row,
                                   float spacing_x_mm,
                                   float spacing_y_mm,
                                   float spacing_z_mm,
                                   bool  show_messages = true);
    void LoadDefaultLedSpacingFromSettings();
    int  CreateControllerLinkedReferencePoint(int transform_index, const QString& base_name);
    void EnsureControllerLinkedReferencePoint(int transform_index, const QString& base_name);
    void SyncControllerLinkedReferencePoint(int transform_index);
    void RemoveControllerLinkedReferencePoint(int transform_index);
    bool IsDeviceLinkedReferencePoint(int ref_index) const;
    int  ReferencePointIndexFromListRow(int list_row) const;
    int  FindReferencePointListRow(int ref_index) const;
    void UpdateAvailableControllersList();
    void UpdateCustomControllersList();
    int  FindDisplayPlaneIndexById(int plane_id) const;
    int  FindScenePropIndexById(int prop_id) const;
    int  FindSceneRowForReferencePoint(int ref_index) const;
    int  FindSceneRowForDisplayPlane(int plane_index) const;
    int  FindSceneRowForSceneProp(int prop_index) const;
    void RemoveDisplayPlaneControllerEntries(int plane_id);
    void RemoveScenePropControllerEntries(int prop_id);
    void RemoveReferencePointControllerEntries(int removed_index);
    int  TransformIndexToControllerListRow(int transform_index) const;
    void SetObjectCreatorStatus(const QString& message, bool is_error = false);
    void UpdateReferencePointsList();
    void UpdateZonesList();
    void UpdateEffectZoneCombo();
    void PopulateZoneTargetCombo(QComboBox* combo, int saved_value);
    /** A layer target's plain name: "All controllers", the zone's name, or the controller's. */
    QString ZoneTargetLabel(int value) const;
    void RefreshHiddenControllerStates();
    int ResolveZoneTargetSelection(const QComboBox* combo) const;
    bool IsItemInScene(RGBControllerInterface* controller, int granularity, int item_idx) const;
    int GetUnassignedZoneCount(RGBControllerInterface* controller) const;
    int GetUnassignedLEDCount(RGBControllerInterface* controller) const;
    void MarkControllerLedsUsed(RGBControllerInterface* controller, std::vector<bool>& used_leds) const;
    bool CustomControllerHasUndetectedDevices(const VirtualController3D* virtual_ctrl) const;
    struct EffectSettingsUiMount
    {
        QWidget* container = nullptr;
        SpatialEffect3D* effect = nullptr;
    };
    SpatialEffectSettingsLayout settingsLayoutForClass(const std::string& class_name) const;
    EffectSettingsUiMount createEffectSettingsUi(QWidget* parent,
                                                 QBoxLayout* target_layout,
                                                 const std::string& class_name,
                                                 SpatialEffectSettingsLayout layout);
    void configureScreenMirrorEffectUi(SpatialEffect3D* effect);
    void setStackLayerGlobalChromeVisible(bool visible);
    void setStackLayerVolumeToolsChromeVisible(bool unlocked);
    void ClearCustomEffectUI();
    void RegenerateLEDPositions(ControllerTransform* transform);


    void UpdateEffectStackList();
    QString BlendModeName(BlendMode mode) const;
    QString BlendModeHelp(BlendMode mode) const;
    /** Header of the selected layer's card: icon, name, source, blend and status chip. */
    void RefreshLayerCard();
    /** The card's Start / Stop: Start also turns the layer on if it is off. */
    void LayerPlayClicked();
    /** False when the layer whose settings are open is turned off. */
    bool OpenLayerIsOn() const;
    /** The selected layer's box in the 3D view: shown while the layer is on and has one. */
    void SyncLayerBoxInView();
    /** Before a refresh, when a layer was turned off or removed. */
    void ClearLayersInView();
    /** Rebuilds the card's tabs from the tiles the effect shows (PluginCardSection::tab()),
        plus Placement, and shows the chosen tab's tiles. */
    void RefreshLayerTabs();
    void ApplyCardStyle();
    void ApplyLayerTab();
    /** Placement section <-> the selected layer's volume (room cm). */
    void RefreshPlacement();
    void PlacementBoxEdited();
    void PlacementFillRoom();
    void PlacementFitToZone();
    void PlacementPlaceBox();
    void LoadStackEffectControls(EffectInstance3D* instance);
    void DisplayEffectInstanceDetails(EffectInstance3D* instance);
    bool PrepareStackForPlayback();
    /** Start the stack; `interactive` shows warnings, otherwise failures are silent. */
    bool StartEffectPlayback(bool interactive);
    /** Resume playback saved in an OpenRGB profile once devices are in the scene. */
    void TryResumeProfilePlayback();
    void RestorePendingSession();
    bool ApplyLayoutAndEffects(const std::string& room, const nlohmann::json& layout, const nlohmann::json& effects);
    /** Press Play for the user when a game starts sending its lighting. */
    void PlayWhenGameStarts();
    void SetControllersToCustomMode(bool& has_valid_controller);

    void LoadStackPresets();
    void SaveStackPresets();
    void UpdateStackPresetsList();
    std::string GetStackPresetsPath();

    nlohmann::json GetPluginSettings() const;
    void SetPluginSettings(const nlohmann::json& settings);
    void PersistRoomGridOverlayToSettings();
    void MergePluginUiIntoSettings(nlohmann::json& settings) const;
    /** Bake/show GPU room-grid overlay from enabled stack layers (works while stopped). */
    void RefreshRoomGridOverlayPreview();
    bool overlay_preview_again_ = false; /* a shader was still compiling: it will be drawn again */
    void RefreshEffectDisplay();
    void SyncSpatialLightingSceneForUi();
    void SetupStackRoomOutputPanel();
    void SyncStackRoomOutputPanel();
    QString sceneLabelForTransformIndex(int transform_index) const;

    bool RebuildEffectStackFromJson(const nlohmann::json& effects_array);
    void ApplyLoadedStackSelection(int desired_index);

    nlohmann::json BuildEffectProfileJson() const;
    bool ApplyEffectProfileJson(const nlohmann::json& profile_json);

    void BindSettingsPanels();
    void InitSceneObjectEditTab();
    bool IsSceneObjectEditTabActive() const;
    SceneTransformPanel* sceneTransformPanelWidget() const;
    void                   MaybeHideSceneObjectEditOnDeselect();
    bool                   HasSceneObjectEditTarget() const;
    bool ControllerTransformHasVirtualController(int transform_index) const;
    int  FindVirtualControllerLibraryIndex(const VirtualController3D* vc) const;
    void InitLedViewport();
    bool PlaybackUsesScreenMirror() const;
    void SyncScreenCaptureSession();
    void SyncReactiveInputSession();
    void UpdateAudioPanelVisibility();
    bool IsAudioEffectClass(const std::string& class_name) const;
    void PopulateEffectLibraryCategories();
    void PopulateEffectLibraryGames();
    void UpdateEffectLibraryGameFilterVisibility();
    void PopulateEffectLibrary();
    void AddEffectInstanceToStack(const QString& class_name,
                                  const QString& ui_name,
                                  int zone_index = -1,
                                  BlendMode blend_mode = BlendMode::NO_BLEND,
                                  const nlohmann::json* preset_settings = nullptr,
                                  bool enabled = true,
                                  bool volume_tools_unlocked = false);

    QListWidget* zonesList() const;
    QPushButton* editZoneButton() const;
    QPushButton* deleteZoneButton() const;
    QComboBox*   effectCategoryCombo() const;
    QComboBox*   effectLibraryGameCombo() const;
    QLineEdit*   effectLibrarySearch() const;
    QListWidget* effectLibraryList() const;
    QListWidget* effectStackList() const;
    QListWidget* stackPresetsList() const;
    QPushButton* startAllEffectsButton() const;
    QPushButton* stopAllEffectsButton() const;
    QGroupBox*   effectConfigGroup() const;
    EffectGlobalSettingsPanel* effectGlobalSettingsPanel() const;
    QLabel*      effectZoneLabel() const;
    QComboBox*   effectZoneCombo() const;
    QLabel*      originLabel() const;
    QComboBox*   effectOriginCombo() const;
    QLabel*      effectBoundsLabel() const;
    QComboBox*   effectBoundsCombo() const;
    QLabel*      effectVolumeShapeLabel() const;
    QComboBox*   effectVolumeShapeCombo() const;

    QCheckBox*   gridSnapCheckbox() const;
    QCheckBox*   rotateSnapCheckbox() const;
    QDoubleSpinBox* gridScaleSpin() const;
    QLabel*      selectionInfoLabel() const;
    QCheckBox*   roomGridOverlayCheckbox() const;
    QDoubleSpinBox* roomWidthSpin() const;
    QDoubleSpinBox* roomDepthSpin() const;
    QDoubleSpinBox* roomHeightSpin() const;

    QDoubleSpinBox* posXSpin() const;
    QDoubleSpinBox* posYSpin() const;
    QDoubleSpinBox* posZSpin() const;
    QSlider*     posXSlider() const;
    QSlider*     posYSlider() const;
    QSlider*     posZSlider() const;
    QDoubleSpinBox* rotXSpin() const;
    QDoubleSpinBox* rotYSpin() const;
    QDoubleSpinBox* rotZSpin() const;
    QSlider*     rotXSlider() const;
    QSlider*     rotYSlider() const;
    QSlider*     rotZSlider() const;

    QWidget*     effectControlsWidget() const;
    QVBoxLayout* effectControlsLayout() const;

    QComboBox*      audioDeviceCombo() const;
    QSlider*        audioGainSlider() const;
    QSlider*        audioDecaySlider() const;
    QProgressBar*   audioLevelBar() const;
    QPushButton*    audioStartButton() const;
    QPushButton*    audioStopButton() const;
    QLabel*         audioGainValueLabel() const;
    QLabel*         audioSpectrumLabel() const;
    QLabel*         audioEqCaption() const;
    QScrollArea*    audioEqScroll() const;

    QLabel*         objectCreatorStatusLabel() const;
    QListWidget*    customControllersList() const;
    QWidget*        customControllersEmptyLabel() const;
    QPushButton*    exportCustomControllerButton() const;
    QPushButton*    editCustomControllerButton() const;
    QPushButton*    deleteCustomControllerButton() const;
    QListWidget*    referencePointsList() const;
    QWidget*        refPointsEmptyLabel() const;
    QPushButton*    editReferencePointButton() const;
    QPushButton*    removeRefPointButton() const;
    QListWidget*    displayPlanesList() const;
    QWidget*        displayPlanesEmptyLabel() const;
    QPushButton*    editDisplayPlaneButton() const;
    QPushButton*    removeDisplayPlaneButton() const;
    QComboBox*      displayPlaneCaptureCombo() const;
    QPushButton*    displayPlaneCaptureRefreshButton() const;
    QListWidget*    scenePropsList() const;
    QWidget*        scenePropsEmptyLabel() const;
    QPushButton*    createScenePropButton() const;
    QPushButton*    editScenePropButton() const;
    QPushButton*    removeScenePropButton() const;

    void FillDisplayPlaneCaptureCombo(QComboBox* combo,
                                      const std::string& prefer_source_id,
                                      bool suggest_if_empty = false);
    void SyncDisplayPlaneCaptureCombos();

    SpatialControllerCardList* availableControllerCards() const;
    SpatialControllerCardList* sceneControllerCards() const;

    Ui::OpenRGB3DSpatialTab*    ui = nullptr;
    OpenRGBPluginAPIInterface*   resource_manager;

    LEDViewport3D*              viewport = nullptr;
    ViewportOverlay*            viewport_overlay_ = nullptr;   /* tool strip, view buttons, keys card */

    std::vector<std::unique_ptr<ControllerTransform>> controller_transforms;

    SpatialAvailableControllerBacking available_controllers_;
    SpatialSceneControllerBacking     scene_controllers_;

    SpatialEffect3D*            current_effect_ui = nullptr;
    class EffectRoomOutputPanel* stack_room_output_panel_ = nullptr;
    QTimer*                     effect_timer = nullptr;
    bool                        deferred_startup_done_ = false;
    bool                        effect_running = false;
    /** Loaded profile was playing when saved; cleared on start, Stop or the next load. */
    bool                        resume_playback_pending_ = false;
    bool                        game_played_ = false; /* Play was handled for the running game */
    /** Stack layers whose effect is not installed: kept verbatim (saved position + JSON)
        so saving a profile does not delete them. */
    std::vector<std::pair<size_t, nlohmann::json>> unavailable_stack_layers_;
    /** Last payload saved or loaded without error; returned if a later save fails. */
    nlohmann::json              last_good_profile_payload_;
    /** State from before the plugin was turned off, until startup is ready for it. */
    nlohmann::json              pending_session_;
    float                       effect_time = 0.0f;
    QElapsedTimer               effect_elapsed;
    /** Throttle LED re-eval while the volume gizmo is dragged (full refresh on release). */
    QElapsedTimer               volume_gizmo_led_refresh_;
    bool                        stack_settings_updating = false;

    /** Internal packing wrap when adding physical devices (not shown in Grid Settings). */
    int                         custom_grid_x = 10;
    int                         custom_grid_y = 10;
    int                         custom_grid_z = 10;
    float                       grid_scale_mm = 10.0f;   /* mm per world unit; always kWorldUnitMm once loaded */
    float                       grid_line_mm = 10.0f;    /* Grid spacing: floor grid lines and move snap */
    static constexpr float      kWorldUnitMm = 10.0f;
    /** Re-expresses every stored position in a new world unit, so nothing moves in the room. */
    void ConvertWorldUnits(float new_unit_mm);

    float                       manual_room_width = 1000.0f;
    float                       manual_room_depth = 1000.0f;
    float                       manual_room_height = 1000.0f;

    /** Default LED spacing (mm) applied when a physical device is first added; edit per object after. */
    float                       default_led_spacing_x_ = 10.0f;
    float                       default_led_spacing_y_ = 10.0f;
    float                       default_led_spacing_z_ = 10.0f;
    QHash<int, QVector3D>       available_rgb_spacing_draft_;

    std::vector<std::unique_ptr<VirtualController3D>> virtual_controllers;
    std::vector<std::string>                          virtual_controller_json_files;
    std::vector<std::unique_ptr<VirtualReferencePoint3D>> reference_points;
    std::unique_ptr<ZoneManager3D> zone_manager;

    /** Fixed Spatial Anchor for Mapped lights — centre of controllers when last baked. */
    Vector3D mapped_lights_anchor_{};
    bool     mapped_lights_anchor_valid_ = false;
    /** False until the user picks a Spatial Anchor or a profile restores one; until then
        the combo follows the default (the User reference point, else Room box). */
    bool     origin_explicit_ = false;

    int                         last_stack_selection_index = -1;
    PluginCard*                 layer_card_ = nullptr;
    PluginChipButton*           layer_play_ = nullptr;
    EffectPlacementSection*     placement_ = nullptr;
    QPointer<QWidget>           layer_quick_controls_;
    QTabBar*                    layer_tabs_ = nullptr;
    class PluginCardSection*    anchor_tile_ = nullptr;     /* zone / anchor / bounds rows */
    QWidget*                    layer_content_ = nullptr;   /* effect controls + audio input */
    QString                     layer_tab_choice_;
    QTimer*                     card_style_timer_ = nullptr;

    std::vector<std::unique_ptr<EffectInstance3D>> effect_stack;
    int next_effect_instance_id = 1;

    std::vector<std::unique_ptr<StackPreset3D>> stack_presets;

    QWidget*        audio_eq_container = nullptr;
    QHBoxLayout*    audio_eq_row_layout = nullptr;
    std::vector<QSlider*> audio_eq_sliders;
    bool audio_eq_rebuilding = false;

    void rebuildAudioEqSliders(bool persist_settings = false);

private slots:
    void audioDeviceChanged(int index);
    void audioGainChanged(int value);
    void sync_audio_eq_sliders_from_manager();
    void audioStartClicked();
    void audioStopClicked();
    void audioLevelUpdated(float level);
    void audioRestoreDefaultsClicked();
    void audioEqChanged(int band_index);

    void displayPlaneSelected(int index);
    void displayPlanesListSelectionChanged(int row);
    void addDisplayPlaneClicked();
    void editDisplayPlaneClicked();
    void removeDisplayPlaneClicked();
    void displayPlaneCaptureComboChanged();
    void refreshDisplayPlaneCaptureComboClicked();
    void displayPlanePositionSignal(int index, float x, float y, float z);
    void displayPlaneRotationSignal(int index, float x, float y, float z);

    void scenePropsListSelectionChanged(int row);
    void scenePropSelected(int index);
    void addScenePropClicked();
    void editScenePropClicked();
    void removeScenePropClicked();
    void scenePropPositionSignal(int index, float x, float y, float z);
    void scenePropRotationSignal(int index, float x, float y, float z);

private:
    bool layout_dirty = false;
    nlohmann::json cached_profile_layout_;
    std::string current_room_;
    mutable std::vector<std::string> room_names_;   /* ListRooms cache; cleared when a room file changes */
    mutable bool room_names_valid_ = false;
    /* Builds a custom controller from the layout the device reports; line gets a one-line summary. */
    bool BuildLayoutFromLampArray(const LampArrayLayout& layout, RGBControllerInterface* device, QString& line);
    QLabel* profile_unsaved_banner_ = nullptr;

    int                       scene_object_edit_tab_index_ = -1;
    int                       settings_tab_before_edit_  = -1;
    int                       right_stack_before_edit_   = -1;

    int sceneObjectEditSceneRow() const;

    std::vector<std::unique_ptr<DisplayPlane3D>> display_planes;
    int             current_display_plane_index = -1;

    std::vector<std::unique_ptr<SceneProp3D>> scene_props_;
    int             current_scene_prop_index_ = -1;

    void UpdateDisplayPlanesList();
    void UpdateCurrentDisplayPlaneListItemLabel();
    void RefreshDisplayPlaneDetails();
    DisplayPlane3D* GetSelectedDisplayPlane();
    void UpdateScenePropsList();
    SceneProp3D* GetSelectedSceneProp();
    void SyncDisplayPlaneManager();
    void NotifyDisplayPlaneChanged();
    void NotifyScenePropChanged();
    void SyncDisplayPlaneControls(DisplayPlane3D* plane);
    void SyncScenePropControls(SceneProp3D* prop);
    /** Shows a transform in the Scene object position / rotation controls (no edits). */
    void SetSceneTransformControls(const Transform3D& transform);
    /** Refreshes the Scene object controls from whatever the 3D view has selected (live drags). */
    void SyncTransformControlsFromViewport();
    /** Our effects stopped: forget the colours they showed, so the 3D view shows each
        device's own colours (OpenRGB, other plugins). */
    void ShowDeviceColoursInView();
    void SyncScenePropManager();
    bool EditReferencePointAtIndex(int ref_index);
    bool EditDisplayPlaneAtIndex(int plane_index);
    int  FindAvailableControllerRow(int type_code, int object_index) const;
    void SelectAvailableControllerEntry(int type_code, int object_index);
    bool AddCustomControllerToScene(int virtual_controller_index);

public:
    static void OnOpenRgbDetectionEnded(void* context);
};

#endif

