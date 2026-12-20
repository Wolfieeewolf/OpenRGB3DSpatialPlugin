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
class Cs2GsiListener;
class GameWrapperBanner;
class GameWrapperSessionMonitor;
class GameWrapperStatusCard;
class PluginCard;
class PluginStatusChip;
class QPushButton;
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
        QToolButton* dest_btn = nullptr;
        QString last_line;
        bool anim_latch = false;
    };

    void RefreshStatusLabel();
    void BuildChannelRows(QWidget* channels_host, QVBoxLayout* body);
    void MountAmbxLane(QWidget* host);
    void MountFeelTab(QWidget* host);
    void RefreshFeelTab(const GameLightingBridge::LightingSnapshot& snap, bool ambx_live);
    void MountSetupTab(QWidget* host);
    void MountSemanticWashLane(QWidget* host);
    void ApplySemanticWashCopy(GameWrapperCapture::FeedMode mode);
    void RefreshCs2GsiStatus();
    void InstallCs2GsiCfg();
    void UninstallCs2GsiCfg();
    void RefreshSetupStatus(bool force_probe = false);
    void ApplyFeedMode(GameWrapperCapture::FeedMode mode);
    /** Lights tab: which system's map is shown (picker, or the live game's system). */
    void ApplyLightsMode(GameWrapperCapture::FeedMode mode);
    void MountSetupPicker(QVBoxLayout* lights_layout);
    /** Channel cards sit on Live or Lights, whichever tab is showing. */
    void PlaceChannelCards(int tab_index);
    void RebuildTemplateMenu();
    void RebuildDestMenu(std::uint8_t channel);
    void RefreshDestButtonFor(std::uint8_t channel);
    void RefreshProfileGamesCombo();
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
    PluginCard* ambx_lights_card_ = nullptr;
    /* Feel tab */
    QWidget* feel_amb_ = nullptr;
    QLabel* feel_none_ = nullptr;
    AmbxSideMeter* feel_wind_ = nullptr;
    AmbxSideMeter* feel_rumble_ = nullptr;
    PluginCard* feel_kit_card_ = nullptr;
    QLabel* feel_kit_hint_ = nullptr;
    /* Setup tab: "Your games", one row per system */
    PluginStatusChip* setup_cs2_chip_ = nullptr;
    QLabel* setup_cs2_detail_ = nullptr;
    long long setup_probe_ms_ = 0;
    PluginCard* wash_live_card_ = nullptr;
    QLabel* wash_status_ = nullptr;
    ChromaGridPreview* wash_swatch_ = nullptr;
    Cs2GsiListener* cs2_gsi_ = nullptr;
    GameWrapperSessionMonitor* session_monitor_ = nullptr;
    QPushButton* cs2_install_btn_ = nullptr;
    QPushButton* cs2_uninstall_btn_ = nullptr;
    std::array<ChannelRow, GameLightingFormat::kDeviceCount> channel_rows_{};
    GameWrapperCapture::FeedMode last_feed_mode_ = GameWrapperCapture::FeedMode::Hub;
    /** System the Lights tab is set up for: follows the live game, else the picker. */
    GameWrapperCapture::FeedMode lights_mode_ = GameWrapperCapture::FeedMode::Ambx;
    QComboBox* setup_picker_ = nullptr;
    bool feed_mode_ready_ = false;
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
