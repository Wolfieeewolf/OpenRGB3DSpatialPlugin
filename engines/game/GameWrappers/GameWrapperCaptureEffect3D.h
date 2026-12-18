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
#include <string>
#include <vector>

class ChromaGridPreview;
class ChannelColorSwatch;
class AmbxCompassPreview;
class GameWrapperBanner;
class EffectCollapsibleSection;

class GameWrapperCaptureEffect3D : public SpatialEffect3D
{
    Q_OBJECT

public:
    explicit GameWrapperCaptureEffect3D(QWidget* parent = nullptr);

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
    /** One Logi/Razer channel: enable + live look + destinations. */
    struct ChannelRow
    {
        QWidget* row = nullptr;
        QCheckBox* enable = nullptr;
        ChannelColorSwatch* swatch = nullptr;
        QLabel* text = nullptr;
        ChromaGridPreview* matrix = nullptr;
        QToolButton* dest_btn = nullptr;
        QString last_line;
        bool anim_latch = false;
    };

    void RefreshStatusLabel();
    void BuildChannelRows(QWidget* root, QVBoxLayout* body);
    void EnsureAmbxLane(QWidget* root, QVBoxLayout* body);
    void EnsureAmbxSetup(QWidget* root, QVBoxLayout* body);
    void EnsureLightFxLane(QWidget* root, QVBoxLayout* body);
    void RefreshAmbxSetupStatus();
    void ApplyFeedMode(GameWrapperCapture::FeedMode mode);
    void PlaceMapControlsOn(QWidget* page);
    void RebuildTemplateMenu();
    void RebuildDestMenu(std::uint8_t channel);
    void RefreshDestButtonFor(std::uint8_t channel);
    void RefreshProfileGamesCombo();
    void RefreshMapRowWidgets();
    void RebuildAmbxPinRows();

    GameWrapperCapture::Settings capture_settings_;
    GameWrapperBanner* banner_ = nullptr;
    std::string banner_last_source_;
    QStackedWidget* mode_stack_ = nullptr;
    QWidget* logitech_page_ = nullptr;
    QWidget* razer_page_ = nullptr;
    QWidget* lightfx_page_ = nullptr;
    /** Channels + profile — reparented onto the active Logitech/Razer page only. */
    QWidget* map_controls_ = nullptr;
    QCheckBox* max_blend_check_ = nullptr;
    QWidget* ambx_pins_host_ = nullptr;
    QVBoxLayout* ambx_pins_layout_ = nullptr;
    QString ambx_pins_sig_;
    QLabel* status_label_ = nullptr;
    QLabel* active_game_label_ = nullptr;
    QComboBox* profile_games_combo_ = nullptr;
    QTimer* status_timer_ = nullptr;
    QToolButton* template_btn_ = nullptr;
    QMenu* template_menu_ = nullptr;
    QWidget* ambx_setup_ = nullptr;
    QLabel* ambx_setup_status_ = nullptr;
    QWidget* ambx_lane_ = nullptr;
    QLabel* ambx_status_ = nullptr;
    AmbxCompassPreview* ambx_compass_ = nullptr;
    ChromaGridPreview* ambx_cube_grid_ = nullptr;
    QWidget* lightfx_lane_ = nullptr;
    QLabel* lightfx_status_ = nullptr;
    ChromaGridPreview* lightfx_grid_ = nullptr;
    std::array<ChannelRow, GameLightingFormat::kDeviceCount> channel_rows_{};
    GameWrapperCapture::FeedMode last_feed_mode_ = GameWrapperCapture::FeedMode::Hub;
    bool feed_mode_ready_ = false;
    /** Cube RGB fingerprint — dirty the overlay when the feed moves. */
    std::vector<std::uint8_t> last_feed_rgb_;
    mutable SpatialOverlayHandoff room_overlay_handoff_;
};

#endif
