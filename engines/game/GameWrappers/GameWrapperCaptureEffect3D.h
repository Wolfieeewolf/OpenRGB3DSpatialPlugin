// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GAMEWRAPPERCAPTUREEFFECT3D_H
#define GAMEWRAPPERCAPTUREEFFECT3D_H

#include "GameWrapperCapture.h"
#include "SpatialEffect3D.h"
#include "SpatialOverlayHandoff.h"
#include "EffectRegisterer3D.h"
#include "Game/GameLightingBridge.h"
#include "Game/GameLightingFormat.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QMenu>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

class ChromaGridPreview;
class ChannelColorSwatch;
class AmbxCompassPreview;
class AmbxFanMeter;
class AmbxRumbleMeter;
class AmbxSideMeter;
class GameWrapperBanner;
class GameWrapperSessionMonitor;
class GameWrapperStatusCard;
class EffectSliderRow;
class PluginCard;
class PluginStatusChip;
class QPushButton;
class GameWrapperLightPicker;
class QStackedWidget;
class QTabWidget;

namespace Ui {
class GameWrapperCapturePanel;
class GameWrapperMapControls;
}

class GameWrapperCaptureEffect3D : public SpatialEffect3D
{
    Q_OBJECT

public:
    explicit GameWrapperCaptureEffect3D(QWidget* parent = nullptr);
    ~GameWrapperCaptureEffect3D() override;

    EFFECT_REGISTERER_3D_GAME("GameWrapperCapture",
                              "Game wrapper capture",
                              "wrappers",
                              "Game Wrappers",
                              []() { return new GameWrapperCaptureEffect3D; })

    EffectInfo3D GetEffectInfo() const override;
    void ApplyControlVisibility() override;
    void SetupCustomUI(QWidget* parent) override;
    nlohmann::json SaveSettings() const override;
    void LoadSettings(const nlohmann::json& settings) override;
    RGBColor CalculateColorGrid(float gx, float gy, float gz, float time, const GridContext3D& grid) override;
    bool TryFillGpuRoomGridOverlayLayer(struct GpuRoomGridOverlayLayer& out,
                                        const GridContext3D& grid,
                                        float time_sec) override;
    bool IsPointOnActiveSurface(float x, float y, float z, const GridContext3D& grid) const override;
    QString CardStatusText(int& level) const override;

private:
    /** One Logi/Razer channel: PluginCard with enable + live look + destinations. */
    struct ChannelRow
    {
        PluginCard* row = nullptr;
        QCheckBox* enable = nullptr;
        ChannelColorSwatch* swatch = nullptr;
        QLabel* text = nullptr;
        ChromaGridPreview* matrix = nullptr;
        /** Light dropdowns (+ adds one). Chroma Link has one list per link colour instead. */
        GameWrapperLightPicker* picker = nullptr;
        std::array<GameWrapperLightPicker*, GameWrapperCapture::kChromaLinkSlots> link_pickers{};
        QString last_line;
    };

    void RefreshStatusLabel();
    void BuildChannelRows(QWidget* channels_host, QVBoxLayout* body);
    void MountAmbxLane(QWidget* host);
    void MountFeelTab(QWidget* host);
    void ShowFeelPlaces();
    void RefreshFeelTab(const GameLightingBridge::LightingSnapshot& snap, bool ambx_live);
    void MountSetupTab(QWidget* host);
    void MountSemanticWashLane(QWidget* host);
    void ApplySemanticWashCopy(GameWrapperCapture::FeedMode mode);
    void ApplyFeedMode(GameWrapperCapture::FeedMode mode);
    /** Lights tab: which system's map is shown (picker, or the live game's system). */
    void ApplyLightsMode(GameWrapperCapture::FeedMode mode);
    void MountSetupPicker(QVBoxLayout* lights_layout);
    /** Channel cards sit on Live or Lights, whichever tab is showing. */
    void PlaceChannelCards(int tab_index);
    void RebuildTemplateMenu();
    /** Refills a channel's light dropdowns from the room and its saved picks. */
    void RebuildDestMenu(std::uint8_t channel);
    /** The lights a channel plays on; slot >= 0 is one Chroma Link colour. */
    GameWrapperCapture::LightPick& PickFor(std::uint8_t channel, int slot);
    /** Wires one dropdown list to a channel (slot -1) or a Chroma Link colour. */
    void ConnectPicker(GameWrapperLightPicker* picker, std::uint8_t channel, int slot);
    void RefreshDestButtonFor(std::uint8_t channel);
    void RefreshProfileGamesCombo();
    void RefreshCopyButton();
    void RefreshPreferredSystemCombo();
    void ApplyPreferredSystemId(const QString& system_id);
    void MountPreferredSystemTile(QWidget* host);
    void RefreshMapRowWidgets();
    void RebuildAmbxPinRows();

    GameWrapperCapture::Settings capture_settings_;
    std::unique_ptr<Ui::GameWrapperCapturePanel> panel_ui_;
    std::unique_ptr<Ui::GameWrapperMapControls> map_ui_;
    GameWrapperBanner* banner_ = nullptr;
    std::string banner_last_source_;
    /** Live · Lights · Feel · Setup. */
    QTabWidget* tabs_ = nullptr;
    QStackedWidget* live_stack_ = nullptr;
    QStackedWidget* lights_stack_ = nullptr;
    QCheckBox* max_blend_check_ = nullptr;
    QWidget* ambx_pins_host_ = nullptr;
    QVBoxLayout* ambx_pins_layout_ = nullptr;
    QString ambx_pins_sig_;
    QString room_lights_sig_; /**< the placed lights the dropdowns were filled from */
    GameWrapperStatusCard* status_card_ = nullptr;
    QLabel* active_game_label_ = nullptr;
    QComboBox* profile_games_combo_ = nullptr;
    PluginCard* preferred_system_tile_ = nullptr;
    QComboBox* preferred_system_combo_ = nullptr;
    QTimer* status_timer_ = nullptr;
    QToolButton* template_btn_ = nullptr;
    QMenu* template_menu_ = nullptr;
    /** Top / Mid / Bottom of the amBX 9×3 cube — one radar each. */
    AmbxCompassPreview* ambx_compass_[3] = {};
    AmbxFanMeter* ambx_fan_meter_ = nullptr;
    AmbxRumbleMeter* ambx_rumble_meter_ = nullptr;
    /** Live card of each system that lights places: amBX by compass, LightFX by its SDK's positions. */
    PluginCard* ambx_live_card_ = nullptr;
    PluginCard* lightfx_live_card_ = nullptr;
    ChromaGridPreview* lightfx_view_[3] = {}; /* front, middle, rear */
    PluginCard* ambx_lights_card_ = nullptr;
    /* Feel tab */
    QWidget* feel_amb_ = nullptr;
    QLabel* feel_none_ = nullptr;
    AmbxSideMeter* feel_wind_ = nullptr;
    AmbxSideMeter* feel_rumble_ = nullptr;
    PluginCard* feel_kit_card_ = nullptr;
    QLabel* feel_kit_hint_ = nullptr;
    struct FeelOutputRow
    {
        QComboBox* spot = nullptr;
        EffectSliderRow* strength = nullptr;
    };
    std::vector<FeelOutputRow> feel_outputs_; /* one per AmbxHapticsOutput::Output */
    PluginCard* wash_live_card_ = nullptr;
    QLabel* wash_status_ = nullptr;
    ChromaGridPreview* wash_swatch_ = nullptr;
    GameWrapperSessionMonitor* session_monitor_ = nullptr;
    std::array<ChannelRow, GameLightingFormat::kDeviceCount> channel_rows_{};
    GameWrapperCapture::FeedMode last_feed_mode_ = GameWrapperCapture::FeedMode::Hub;
    /** System the Lights tab is set up for: follows the live game, else the picker. */
    GameWrapperCapture::FeedMode lights_mode_ = GameWrapperCapture::FeedMode::Ambx;
    QComboBox* setup_picker_ = nullptr;
    bool feed_mode_ready_ = false;
    unsigned int map_changes_shown_ = 0; /**< Settings::map_changes the light lists show */
    /** Lighting systems (FeedMode) each game has spoken this session, by PreferredGameKey. */
    std::map<std::string, std::set<int>> systems_seen_;
    /** Layer card chip (CardStatusText). */
    QString card_text_;
    int card_level_ = 0;
    /** Cube RGB fingerprint — dirty the overlay when the feed moves. */
    std::vector<std::uint8_t> last_feed_rgb_;
    mutable SpatialOverlayHandoff room_overlay_handoff_;
};

#endif
