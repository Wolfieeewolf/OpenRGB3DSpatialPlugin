// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GAMEWRAPPERCAPTUREEFFECT3D_H
#define GAMEWRAPPERCAPTUREEFFECT3D_H

#include "GameWrapperCapture.h"
#include "SpatialEffect3D.h"
#include "SpatialOverlayHandoff.h"
#include "EffectRegisterer3D.h"
#include "Game/GameLightingFormat.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QMenu>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class ChromaGridPreview;
class ChannelColorSwatch;
class AmbxCompassPreview;
class AmbxFanMeter;
class AmbxRumbleMeter;
class Cs2GsiListener;
class GameWrapperBanner;
class GameWrapperSessionMonitor;
class GameWrapperStatusCard;
class PluginCard;
class PluginCardSection;
class PluginStatusChip;
class QPlainTextEdit;
class QPushButton;

namespace Ui {
class GameWrapperCapturePanel;
class GameWrapperMapControls;
class GameWrapperAmbxBridgeCard;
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
    void MountAmbxSetup(QWidget* host);
    void MountSemanticWashLane(QWidget* host);
    void ApplySemanticWashCopy(GameWrapperCapture::FeedMode mode);
    void MountCs2GsiCard(QWidget* host);
    void RefreshCs2GsiStatus();
    void InstallCs2GsiCfg();
    void UninstallCs2GsiCfg();
    void RefreshAmbxSetupStatus(bool force_probe = false);
    void ApplyFeedMode(GameWrapperCapture::FeedMode mode);
    void PlaceMapControlsOn(QWidget* page);
    void RebuildTemplateMenu();
    void RebuildDestMenu(std::uint8_t channel);
    void RefreshDestButtonFor(std::uint8_t channel);
    void RefreshProfileGamesCombo();
    void RefreshPreferredSystemCombo();
    void ApplyPreferredSystemId(const QString& system_id);
    void MountPreferredSystemRow(QWidget* root);
    void RefreshMapRowWidgets();
    void RebuildAmbxPinRows();

    GameWrapperCapture::Settings capture_settings_;
    std::unique_ptr<Ui::GameWrapperCapturePanel> panel_ui_;
    std::unique_ptr<Ui::GameWrapperMapControls> map_ui_;
    std::unique_ptr<Ui::GameWrapperAmbxBridgeCard> ambx_bridge_ui_;
    GameWrapperBanner* banner_ = nullptr;
    std::string banner_last_source_;
    QStackedWidget* mode_stack_ = nullptr;
    QWidget* logitech_page_ = nullptr;
    QWidget* razer_page_ = nullptr;
    /** Shared LightFX / iCUE / GameSense page (destination map). */
    QWidget* wash_page_ = nullptr;
    /** Channels + profile — reparented onto the active Logi/Razer/wash page. */
    QWidget* map_controls_ = nullptr;
    QCheckBox* max_blend_check_ = nullptr;
    QWidget* ambx_pins_host_ = nullptr;
    QVBoxLayout* ambx_pins_layout_ = nullptr;
    QString ambx_pins_sig_;
    GameWrapperStatusCard* status_card_ = nullptr;
    QLabel* active_game_label_ = nullptr;
    QComboBox* profile_games_combo_ = nullptr;
    QWidget* preferred_system_row_ = nullptr;
    QLabel* preferred_system_label_ = nullptr;
    QComboBox* preferred_system_combo_ = nullptr;
    QTimer* status_timer_ = nullptr;
    QToolButton* template_btn_ = nullptr;
    QMenu* template_menu_ = nullptr;
    PluginCard* ambx_live_card_ = nullptr;
    QLabel* ambx_status_ = nullptr;
    /** Top / Mid / Bottom of the amBX 9×3 cube — one radar each. */
    AmbxCompassPreview* ambx_compass_[3] = {};
    AmbxFanMeter* ambx_fan_meter_ = nullptr;
    AmbxRumbleMeter* ambx_rumble_meter_ = nullptr;
    QPlainTextEdit* ambx_console_ = nullptr;
    QString ambx_console_sig_;
    PluginCardSection* ambx_lights_section_ = nullptr;
    PluginCard* ambx_bridge_card_ = nullptr;
    QWidget* ambx_setup_detail_ = nullptr;
    PluginStatusChip* ambx_chip_com_ = nullptr;
    PluginStatusChip* ambx_chip_soft_ = nullptr;
    PluginStatusChip* ambx_chip_watch_ = nullptr;
    PluginCard* wash_live_card_ = nullptr;
    QLabel* wash_status_ = nullptr;
    ChromaGridPreview* wash_swatch_ = nullptr;
    Cs2GsiListener* cs2_gsi_ = nullptr;
    GameWrapperSessionMonitor* session_monitor_ = nullptr;
    PluginCard* cs2_gsi_card_ = nullptr;
    QLabel* cs2_gsi_status_ = nullptr;
    QPushButton* cs2_install_btn_ = nullptr;
    QPushButton* cs2_uninstall_btn_ = nullptr;
    std::array<ChannelRow, GameLightingFormat::kDeviceCount> channel_rows_{};
    GameWrapperCapture::FeedMode last_feed_mode_ = GameWrapperCapture::FeedMode::Hub;
    bool feed_mode_ready_ = false;
    /** Cube RGB fingerprint — dirty the overlay when the feed moves. */
    std::vector<std::uint8_t> last_feed_rgb_;
    mutable SpatialOverlayHandoff room_overlay_handoff_;
};

#endif
