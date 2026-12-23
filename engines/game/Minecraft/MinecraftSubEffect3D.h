// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef MINECRAFTSUBEFFECT3D_H
#define MINECRAFTSUBEFFECT3D_H

#include "SpatialEffect3D.h"
#include "MinecraftGameSettings.h"

class MinecraftSubEffect3D : public SpatialEffect3D
{
protected:
    explicit MinecraftSubEffect3D(std::uint32_t channels, const char* effect_title, QWidget* parent = nullptr);

    EffectInfo3D BaseMinecraftEffectInfo() const;

    std::uint32_t channels_ = 0;
    const char* effect_title_ = "";
    MinecraftGame::Settings mc_settings_{};

    nlohmann::json SaveMinecraftJson() const;
    void LoadMinecraftJson(const nlohmann::json& settings);

public:
    void SetupCustomUI(QWidget* parent) override;
    bool TryFillGpuRoomGridOverlayLayer(struct GpuRoomGridOverlayLayer& out,
                                        const GridContext3D& grid,
                                        float time_sec) override;
    bool IsPointOnActiveSurface(float x, float y, float z, const GridContext3D& grid) const override;
    bool RequiresWorldSpaceCoordinates() const override;
    void ApplyControlVisibility() override;
    QString CardStatusText(int& level) const override;
    nlohmann::json SaveSettings() const override;
    void LoadSettings(const nlohmann::json& settings) override;

protected:
    bool FillLightsLayer(struct GpuRoomGridOverlayLayer& out, const GridContext3D& grid, float time_sec) override;
    std::vector<float> DescribeLights(const LightSet& set, const GridContext3D& grid, float time_sec) override;

private:
    void FillLayer(struct GpuRoomGridOverlayLayer& out, const GridContext3D& grid, bool for_lights);
};

#endif
