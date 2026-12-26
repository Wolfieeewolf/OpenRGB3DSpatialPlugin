// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef MINECRAFTSUBEFFECT3D_H
#define MINECRAFTSUBEFFECT3D_H

#include "SpatialEffect3D.h"
#include "MinecraftGameSettings.h"

/** One Minecraft effect (Health, Air, Room Ambilight, ...): the channel says which. */
class MinecraftSubEffect3D : public SpatialEffect3D
{
public:
    MinecraftSubEffect3D(std::uint32_t channels, const char* effect_title);

    EffectInfo3D GetEffectInfo() const override;
    void SetupCustomUI(QWidget* parent) override;
    bool TryFillGpuRoomGridOverlayLayer(struct GpuRoomGridOverlayLayer& out,
                                        const GridContext3D& grid,
                                        float time_sec) override;
    bool IsPointOnActiveSurface(float x, float y, float z, const GridContext3D& grid) const override;
    void ApplyControlVisibility() override;
    QString CardStatusText(int& level) const override;
    nlohmann::json SaveSettings() const override;
    void LoadSettings(const nlohmann::json& settings) override;

protected:
    bool FillLightsLayer(struct GpuRoomGridOverlayLayer& out, const GridContext3D& grid, float time_sec) override;
    std::vector<float> DescribeLights(const LightSet& set, const GridContext3D& grid, float time_sec) override;

private:
    void FillLayer(struct GpuRoomGridOverlayLayer& out, const GridContext3D& grid, bool for_lights);

    std::uint32_t channels_;
    const char* effect_title_;
    MinecraftGame::Settings mc_settings_{};
};

#endif
