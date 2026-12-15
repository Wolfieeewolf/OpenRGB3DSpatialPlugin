// SPDX-License-Identifier: GPL-2.0-only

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
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>
#include <array>
#include <cstdint>
#include <string>

class ChromaGridPreview;
class AmbxCompassPreview;
class GameWrapperBanner;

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
    struct ChannelHud
    {
        QWidget* row = nullptr;
        QLabel* swatch = nullptr;
        QLabel* text = nullptr;
        ChromaGridPreview* matrix = nullptr;
        QString last_sig;
        QString last_line;
        QString last_swatch_css;
        bool anim_latch = false;
    };

    struct ChannelMapRow
    {
        QWidget* row = nullptr;
        QCheckBox* enable = nullptr;
        QToolButton* dest_btn = nullptr;
    };

    void RefreshStatusLabel();
    void EnsureChannelHud(QWidget* root, QVBoxLayout* body);
    void EnsureAmbxLane(QWidget* root, QVBoxLayout* body);
    void EnsureAmbxSetup(QWidget* root, QVBoxLayout* body);
    void RefreshAmbxSetupStatus();
    void ApplyLiveMode(bool ambx_live);
    void RebuildDestMenu(std::uint8_t channel);
    void RefreshDestButtonFor(std::uint8_t channel);
    void RefreshProfileGamesCombo();
    void RefreshMapRowWidgets();
    void ApplyAmbxWholeRoomMap();
    void RebuildAmbxPinRows();

    GameWrapperCapture::Settings capture_settings_;
    GameWrapperBanner* banner_ = nullptr;
    std::string banner_last_source_;
    QWidget* ambx_pins_host_ = nullptr;
    QVBoxLayout* ambx_pins_layout_ = nullptr;
    QString ambx_pins_sig_;
    QLabel* status_label_ = nullptr;
    QLabel* hint_label_ = nullptr;
    QLabel* active_game_label_ = nullptr;
    QComboBox* profile_games_combo_ = nullptr;
    QPlainTextEdit* activity_log_ = nullptr;
    QTimer* status_timer_ = nullptr;
    QWidget* ambx_setup_ = nullptr;
    QLabel* ambx_setup_status_ = nullptr;
    QPushButton* ambx_open_folder_btn_ = nullptr;
    QPushButton* ambx_copy_install_btn_ = nullptr;
    QPushButton* ambx_map_btn_ = nullptr;
    QWidget* ambx_lane_ = nullptr;
    QLabel* ambx_status_ = nullptr;
    AmbxCompassPreview* ambx_compass_ = nullptr;
    ChromaGridPreview* ambx_cube_grid_ = nullptr;
    std::array<ChannelHud, GameLightingFormat::kDeviceCount> channel_hud_{};
    std::array<ChannelMapRow, GameLightingFormat::kDeviceCount> channel_map_{};
    std::string last_activity_game_;
    bool last_ambx_live_ = false;
    /** Cube RGB fingerprint — emit ParametersChanged when the feed moves so the
     *  room-grid overlay rebakes without waiting for a settings tweak. */
    std::vector<std::uint8_t> last_feed_rgb_;
    mutable SpatialOverlayHandoff room_overlay_handoff_;
};

#endif
