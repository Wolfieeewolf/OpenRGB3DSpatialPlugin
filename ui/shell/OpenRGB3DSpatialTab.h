// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef OPENRGB3DSPATIALTAB_H
#define OPENRGB3DSPATIALTAB_H

#include <QWidget>
#include <QElapsedTimer>
#include <QPointer>
#include <QString>
#include <utility>
#include <vector>
#include <string>
#include <memory>
#include <functional>
#include <unordered_set>
#include <nlohmann/json.hpp>
#include "filesystem.h"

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
#include "SpatialControllerListBacking.h"
#include "gpu/EffectGpu.h"

class QCheckBox;
class QComboBox;
class QDialog;
class QDoubleSpinBox;
class QGroupBox;
class QHideEvent;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QShowEvent;
class QTabBar;
class QTimer;
class QVBoxLayout;
class ControllerListPanel;
class EffectGlobalSettingsPanel;
class EffectPlacementSection;
class EffectRoomOutputPanel;
class GridSettingsPanel;
class ObjectCreatorTabPanel;
class PluginCard;
class PluginCardSection;
class PluginChipButton;
class PositionAxisDragController;
class Screens;
class SceneObjectEditHostPanel;
class SceneTransformPanel;
class SetupWizardDialog;
class SpatialControllerCardList;
class SpatialControllerCardWidget;
class ViewportOverlay;
struct LampArrayLayout;
struct SetupWizardState;
struct SetupWizardStrip;
struct SetupWizardZone;

namespace Action
{
class Player;
struct Pack;
struct ApplySpatialContext;
}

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
    friend class SpatialControllerCardList;
    friend class SpatialControllerCardWidget;
    friend class DisplayPlaneDialog;

public:
    explicit OpenRGB3DSpatialTab(OpenRGBPluginAPIInterface* rm, QWidget *parent = nullptr);
    ~OpenRGB3DSpatialTab();

    void SavePluginUiSettings();

    /** OpenRGB found, lost or hid devices: hook the scene up to the ones there are now. */
    void OnDeviceListChanged();
    /** Starts the playback a loaded profile asks for, once its devices are there. */
    void TryResumeProfilePlayback();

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
    };
    /** Saves a copy of a room (empty source = this scene) under a new name and switches to it. */
    bool CopyRoom(const std::string& source, const std::string& name, int parts);
    /** True when the scene has anything placed (the New room window offers to copy it). */
    bool LayoutHasItems() const;

    void ApplyScenePositionAbsoluteMm(int axis, double value_mm);
    void ApplyRotationComponent(int axis, double degrees);
    void ScenePositionAxisLimitsMm(int axis, double& min_mm, double& max_mm) const;

    /** Pause spatial stack, then drive hardware + viewport from an action. */
    void PrepareActionPreview();
    /** `layer_effect`: play it as that stack layer, with its zone, Spatial Anchor and bounds (Movie Sync). */
    void ApplyActionPreviewFrame(const Action::Pack& pack, int local_ms, SpatialEffect3D* layer_effect = nullptr);
    /** The frame a player is at. */
    void ApplyActionPreviewFrame(const Action::Player& player);
    /** Lights off once an action is over or stopped. */
    void ClearActionPreview(SpatialEffect3D* layer_effect = nullptr);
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
    /** The room as actions play in it, around its middle or `anchor`. */
    Action::ApplySpatialContext ActionRoomContext() const;
    Action::ApplySpatialContext ActionRoomContext(const GridContext3D& grid, const Vector3D& anchor) const;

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

    void viewportObjectSelected();
    void viewportObjectDragged();
    void viewportObjectMoved();

    void availableCardAdd(SpatialControllerEntryKey key, int granularity, int item_index);
    void sceneCardSelected(int scene_list_row);
    void sceneCardRemove(int scene_list_row);
    void clearAllClicked();
    void sceneCardEdit(int scene_list_row);

    /** The Scene object page for what is selected; Hide goes back to the page before it. */
    void ShowSceneObjectEditPanel();
    void HideSceneObjectEditPanel();
    /** Its form in the Object Creator (for a custom controller: its layout). */
    void EditSelectedSceneObject();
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
    void removeRefPointClicked();
    void referencePointsListSelectionChanged(int row);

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
    void UpdateEffectOriginCombo();

    void effectLibraryCategoryChanged(int index);
    void effectLibraryGameChanged(int index);
    void effectLibrarySearchChanged(const QString& text);
    void effectLibraryAddItem(QListWidgetItem* item);
    /** New layers start as a box in the room instead of filling it. */
    bool effectLibraryAddsBox() const;
    void setEffectLibraryAddsBox(bool checked);
    void stackLayerVolumeToolsUnlockedToggled(int stack_index, bool unlocked);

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
    void PopulateAvailableItemCombo(const SpatialControllerEntryKey& key, int granularity, QComboBox* combo);
    bool                             ShowUndetectedAvailableControllers() const;
    void GetSuggestedSpacingForAvailableRgb(int controller_index, float& x_mm, float& y_mm, float& z_mm) const;
    void ApplyLedSpacingToTransform(int transform_index, float x_mm, float y_mm, float z_mm);
    void SetTransformLightOutputLm(int transform_index, float lm);

    /** The selected thing in the room; what the position and rotation controls change. */
    SceneObject SelectedSceneObject() const { return selected_object_; }
    const ControllerTransform* SelectedDevice() const;
    DisplayPlane3D* SelectedDisplayPlane() const;
    /** Select it everywhere: 3D view, scene cards, Object Creator lists, controls. A reference
        point that belongs to a device, screen or prop selects that. {} selects nothing. */
    void SelectSceneObject(SceneObject object);
    /** Show selected_object_ in the lists and controls again, after a change. */
    void RefreshSceneObjectControls();
    void UpdateSelectionInfo();

    /** Null when there is no such object. The functions under it need one that exists. */
    Transform3D* TransformOf(const SceneObject& object);
    bool IsInView(const SceneObject& object) const;
    /** Shows or hides it with its reference point. Devices are always shown. */
    void SetInView(const SceneObject& object, bool visible);
    /** The reference point that follows it, or -1. */
    int  ReferencePointOf(const SceneObject& object) const;
    SceneObject OwnerOfReferencePoint(int ref_index) const;
    void SyncReferencePointOf(const SceneObject& object);
    /** Its card in Controllers in Scene. A device has no key, only a row. */
    SpatialControllerEntryKey SceneEntryKey(const SceneObject& object) const;
    QString SceneEntryText(const SceneObject& object) const;
    int  SceneRowOf(const SceneObject& object) const;
    SceneObject SceneObjectOfRow(int row) const;

    /** Its transform changed: lights, reference point, view and saved layout follow. */
    void SceneObjectMoved(const SceneObject& object);
    /** A reference point, screen or prop from the lists goes into the room. */
    void ShowInScene(const SceneObject& object);
    void RemoveFromScene(const SceneObject& object);
    int  AddReferencePoint(const std::string& name, ReferencePointType type, RGBColor color);
    /** These two only take it out of the lists and mend every index; call SceneListChanged after. */
    void EraseReferencePoint(int ref_index);
    void SelectedObjectErased(SceneObjectKind kind, int index);
    void EraseDevice(int transform_index);
    void RemoveVirtualControllerFromScene(const VirtualController3D* controller);
    /** Something came into the scene or left it: cards, view, lights and selection follow. */
    void SceneListChanged();

    /** First member, so it goes last: effects still free their GPU resources. */
    EffectGpu::Lifetime effect_gpu_;

    void bindUiPanels();
    void RunDeferredStartupTasks();
    /** The wizard while it is open: a new device list goes to it too. */
    SetupWizardDialog* open_wizard_ = nullptr;
    void RunSetupWizard(int only_ctrl_idx, const std::string& new_room = std::string());
    SetupWizardState SetupWizardStart(int only_ctrl_idx, bool from_scene);
    std::vector<ControllerTransform*> ApplySetupWizard(const SetupWizardState& result);
    ControllerTransform* AddWizardStrip(const SetupWizardStrip& strip, const SetupWizardZone& zone_info,
                        const std::vector<RGBControllerInterface*>& controllers);
    /** Once, on the first show of an empty layout: offer the setup wizard. */
    void MaybeOfferSetupWizard();
    bool setup_wizard_offer_checked_ = false;
    /** The Wizard tab in the Setup tab's settings: how-to pages on/off and units. */
    void BuildWizardSettingsTab();
    void RefreshWizardSettingsTab();
    QCheckBox* wizard_howto_box_ = nullptr;
    QComboBox* wizard_units_combo_ = nullptr;
    void LoadDevices();
    nlohmann::json BuildLayoutJson() const;
    void LoadLayoutFromJSON(const nlohmann::json& layout_json);
    /** Why this layout can't be opened; empty when it can. */
    static std::string ValidateLayoutDocument(const nlohmann::json& j);
    /** Scene entries whose device OpenRGB has deleted go on waiting for it. */
    void LetGoOfLostDevices();
    void ConnectWaitingDevices();
    void PlaceDevice(std::unique_ptr<ControllerTransform> device);

    void SetLayoutDirty(bool dirty = true);
    void ClearLayoutDirty();
    void UpdateProfileDirtyBanner();
    /** Bake Mapped lights hub from current controller layout (fixed ref like room box). */
    void RefreshMappedLightsAnchor();
    /** The Spatial Anchor list: a reference point, or one of these. */
    static constexpr int kAnchorRoom = -1;
    static constexpr int kAnchorLayerLights = -2;
    static constexpr int kAnchorCorner = -3;
    static constexpr int kAnchorLights = -4;
    static constexpr int kAnchorAutomatic = -5;
    /** What the list says for this effect. */
    struct StackOrigin
    {
        ReferenceMode mode = REF_MODE_BOX_CENTER;
        Vector3D      point{0.0f, 0.0f, 0.0f}; /* REF_MODE_CUSTOM_POINT */
    };
    StackOrigin ChosenStackOrigin(const SpatialEffect3D& effect) const;
    void ApplyStackOriginComboToEffect(SpatialEffect3D* effect);
    GridContext3D RoomGrid() const;
    /** The room, with where the Spatial Anchor "Mapped lights" is. */
    GridContext3D MakeRoomGridWithMappedLightsAnchor();
    bool SaveCustomController(unsigned int index);
    int  IndexOfVirtualController(const VirtualController3D* controller) const;
    void LoadCustomControllers();
    void RebindCustomControllerDeviceMappings();
    bool LoadControllerFromJsonFile(const filesystem::path& json_path, bool replace_if_same_filename);
    /** Its file goes too. */
    void RemoveVirtualControllerFromLibrary(int index);
    void DeleteCustomControllerFile(const std::string& relative_key);
    /** A new version of one: wherever it is in the scene shows the new one, and it is saved. */
    void ReplaceCustomController(int index, std::unique_ptr<VirtualController3D> controller);
    /** Asks to replace another one with this name. False: the user said no. */
    bool FreeCustomControllerName(const std::string& name, const VirtualController3D* keep);
    VirtualController3D* SelectedCustomController() const;

    const SpatialControllerListBacking& availableControllers() const { return available_controllers_; }
    int                       sceneControllerRowCount() const { return scene_controllers_.count(); }
    int                       sceneControllerCurrentRow() const { return SceneRowOf(selected_object_); }
    QString                   sceneControllerRowText(int row) const { return scene_controllers_.textAt(row); }
    SpatialControllerEntryKey sceneControllerRowKey(int row) const;
    void AddControllerEntryToScene(int  ctrl_idx,
                                   int  granularity,
                                   int  item_row,
                                   float spacing_x_mm,
                                   float spacing_y_mm,
                                   float spacing_z_mm);
    void LoadDefaultLedSpacingFromSettings();
    void EnsureControllerLinkedReferencePoint(int transform_index, const QString& base_name);
    void SyncControllerLinkedReferencePoint(int transform_index);
    void UpdateAvailableControllersList();
    void UpdateCustomControllersList();
    int  FindDisplayPlaneIndexById(int plane_id) const;
    int  FindScenePropIndexById(int prop_id) const;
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
    void setStackLayerGlobalChromeVisible(bool visible);
    void setStackLayerVolumeToolsChromeVisible(bool unlocked);
    /** The lights of its part of the device, or of its custom controller; none while it waits. */
    void RegenerateLEDPositions(ControllerTransform& device);

    void UpdateEffectStackList();
    QString BlendModeName(BlendMode mode) const;
    QString BlendModeHelp(BlendMode mode) const;
    /** Header of the selected layer's card: icon, name, source, blend and status chip. */
    void RefreshLayerCard();
    /** The card's Start / Stop: Start also turns the layer on if it is off. */
    void LayerPlayClicked();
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
    /** The layer whose card is open, or null. */
    EffectInstance3D* SelectedLayer() const;
    /** Fills the layer list and opens the card of this row (-1: none). */
    void ShowLayers(int row);
    /** Its effect was changed here, not in its own controls: those, the lights and the saved state follow. */
    void LayerSettingsChanged(EffectInstance3D& layer);
    /** False when every layer is off. */
    bool PrepareStackForPlayback();
    /** Start the stack; `interactive` shows warnings, otherwise failures are silent. */
    bool StartEffectPlayback(bool interactive);
    void RestorePendingSession();
    bool ApplyLayoutAndEffects(const std::string& room, const nlohmann::json& layout, const nlohmann::json& effects);
    /** Press Play for the user when a game starts sending its lighting. */
    void PlayWhenGameStarts();
    /** False when the scene has no device to light. */
    bool SetControllersToCustomMode();

    void LoadStackPresets();
    void SaveStackPresets();
    void UpdateStackPresetsList();

    nlohmann::json GetPluginSettings() const;
    void SetPluginSettings(const nlohmann::json& settings);
    void MergePluginUiIntoSettings(nlohmann::json& settings) const;
    /** Bake/show GPU room-grid overlay from enabled stack layers (works while stopped). */
    void RefreshRoomGridOverlayPreview();
    bool overlay_preview_again_ = false; /* a shader was still compiling: it will be drawn again */
    void RefreshEffectDisplay();
    void SyncSpatialLightingSceneForUi();
    void SetupStackRoomOutputPanel();
    void SyncStackRoomOutputPanel();
    QString sceneLabelForTransformIndex(int transform_index) const;

    void RebuildEffectStackFromJson(const nlohmann::json& effects_array);

    nlohmann::json BuildEffectProfileJson() const;
    bool ApplyEffectProfileJson(const nlohmann::json& profile_json);

    void BindSettingsPanels();
    int  settingsStackIndex() const;
    bool IsSceneObjectEditTabActive() const;
    void InitLedViewport();
    /** The screens a layer that is switched on shows; null for none. */
    static const Screens* ShownScreens(const EffectInstance3D& layer);
    void SyncScreenCaptureSession();
    void SyncReactiveInputSession();
    void UpdateAudioPanelVisibility();
    void PopulateEffectLibraryCategories();
    void PopulateEffectLibraryGames();
    void UpdateEffectLibraryGameFilterVisibility();
    void PopulateEffectLibrary();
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
    QDoubleSpinBox* roomWidthSpin() const;
    QDoubleSpinBox* roomDepthSpin() const;
    QDoubleSpinBox* roomHeightSpin() const;

    QWidget*     effectControlsWidget() const;
    QVBoxLayout* effectControlsLayout() const;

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

    SpatialControllerListBacking available_controllers_;
    SpatialControllerListBacking scene_controllers_;

    SpatialEffect3D*            current_effect_ui = nullptr;
    EffectRoomOutputPanel* stack_room_output_panel_ = nullptr;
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

    float                       grid_line_mm = 10.0f;    /* Grid spacing: floor grid lines and move snap */
    static constexpr float      kWorldUnitMm = DEFAULT_GRID_SCALE_MM; /* positions are kept in units of this size */

    float                       manual_room_width = 1000.0f;
    float                       manual_room_depth = 1000.0f;
    float                       manual_room_height = 1000.0f;

    /** Default LED spacing (mm) applied when a physical device is first added; edit per object after. */
    float                       default_led_spacing_x_ = 10.0f;
    float                       default_led_spacing_y_ = 10.0f;
    float                       default_led_spacing_z_ = 10.0f;

    std::vector<std::unique_ptr<VirtualController3D>> virtual_controllers;
    std::vector<std::string>                          virtual_controller_json_files;
    std::vector<std::unique_ptr<VirtualReferencePoint3D>> reference_points;
    std::unique_ptr<ZoneManager3D> zone_manager;

    /** Fixed Spatial Anchor for Mapped lights — centre of controllers when last baked. */
    Vector3D mapped_lights_anchor_{};
    bool     mapped_lights_anchor_valid_ = false;

    PluginCard*                 layer_card_ = nullptr;
    PluginChipButton*           layer_play_ = nullptr;
    EffectPlacementSection*     placement_ = nullptr;
    QPointer<QWidget>           layer_quick_controls_;
    QTabBar*                    layer_tabs_ = nullptr;
    bool                  layer_has_placement_ = true; /* the Placement tab has something on it */
    PluginCardSection*    anchor_tile_ = nullptr;     /* zone / anchor / bounds rows */
    QWidget*                    layer_content_ = nullptr;   /* effect controls + audio input */
    QString                     layer_tab_choice_;
    QTimer*                     card_style_timer_ = nullptr;

    std::vector<std::unique_ptr<EffectInstance3D>> effect_stack;

    std::vector<std::unique_ptr<StackPreset3D>> stack_presets;

private slots:
    void displayPlanesListSelectionChanged(int row);
    void addDisplayPlaneClicked();
    void removeDisplayPlaneClicked();
    void displayPlaneCaptureComboChanged();
    void refreshDisplayPlaneCaptureComboClicked();

    void scenePropsListSelectionChanged(int row);
    void addScenePropClicked();
    void removeScenePropClicked();

private:
    bool layout_dirty = false;
    std::string current_room_;
    mutable std::vector<std::string> room_names_;   /* ListRooms cache; cleared when a room file changes */
    mutable bool room_names_valid_ = false;
    /* Builds a custom controller from the layout the device reports; line gets a one-line summary. */
    bool BuildLayoutFromLampArray(const LampArrayLayout& layout, RGBControllerInterface* device, QString& line);
    QLabel* profile_unsaved_banner_ = nullptr;

    int                       settings_tab_before_edit_  = 0;
    int                       right_stack_before_edit_   = -1;

    std::vector<std::unique_ptr<DisplayPlane3D>> display_planes;

    std::vector<std::unique_ptr<SceneProp3D>> scene_props_;

    SceneObject selected_object_;

    void UpdateDisplayPlanesList();
    void UpdateScenePropsList();
    void SyncDisplayPlaneManager();
    std::string FreeDisplayPlaneName(const std::string& name, const DisplayPlane3D* renamed = nullptr) const;
    void RenameShownDisplay(const std::string& from, const std::string& to);
    void NotifyDisplayPlaneChanged();
    void NotifyScenePropChanged();
    /** Our effects stopped: forget the colours they showed, so the 3D view shows each
        device's own colours (OpenRGB, other plugins). */
    void ShowDeviceColoursInView();
    void SyncScenePropManager();
    void EditReferencePoint(int ref_index);
    void EditDisplayPlane(int plane_index);
    void EditSceneProp(int prop_index);
    void SelectAvailableControllerEntry(int type_code, int object_index);
    bool AddCustomControllerToScene(int virtual_controller_index);
};

#endif
