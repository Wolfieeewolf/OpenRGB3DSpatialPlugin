// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef VIRTUALCONTROLLER3D_H
#define VIRTUALCONTROLLER3D_H

#include <string>
#include <vector>
#include "RGBController.h"
#include "LEDPosition3D.h"
#include "ui/controllers/CustomControllerTypes.h"
#include <nlohmann/json.hpp>

using json = nlohmann::json;

class VirtualController3D
{
public:
    VirtualController3D(const std::string& name,
                        int width,
                        int height,
                        int depth,
                        const std::vector<GridLEDMapping>& mappings,
                        float spacing_x = 10.0f,
                        float spacing_y = 10.0f,
                        float spacing_z = 10.0f,
                        const std::vector<CustomControllerLightBlocker>& light_blockers = {},
                        std::vector<float> column_widths_mm = {},
                        std::vector<float> row_heights_mm = {},
                        std::vector<float> layer_depths_mm = {},
                        std::vector<std::string> layer_names = {},
                        int leds_per_cluster_in = 1);
    ~VirtualController3D();

    std::string GetName() const { return name; }
    void SetName(const std::string& n) { name = n; }

    /** Preset taxonomy (`keyboards`, `graphics_cards`, …) — see OpenRGB3DSpatialPresets. */
    std::string GetCategory() const { return category; }
    void SetCategory(const std::string& value) { category = value; }
    std::string GetBrand() const { return brand; }
    void SetBrand(const std::string& value) { brand = value; }
    std::string GetModel() const { return model; }
    void SetModel(const std::string& value) { model = value; }

    int GetWidth() const { return width; }
    int GetHeight() const { return height; }
    int GetDepth() const { return depth; }

    void SyncSpacingScalarsFromArrays();

    float GetSpacingX() const { return spacing_mm_x; }
    float GetSpacingY() const { return spacing_mm_y; }
    float GetSpacingZ() const { return spacing_mm_z; }
    void SetSpacing(float spacing_x, float spacing_y, float spacing_z)
    {
        spacing_mm_x = spacing_x;
        spacing_mm_y = spacing_y;
        spacing_mm_z = spacing_z;
    }

    const std::vector<float>& GetColumnWidthsMm() const { return column_widths_mm; }
    const std::vector<float>& GetRowHeightsMm() const { return row_heights_mm; }
    const std::vector<float>& GetLayerDepthsMm() const { return layer_depths_mm; }
    void SetColumnWidthsMm(std::vector<float> widths) { column_widths_mm = std::move(widths); EnsureGridSizeArrays(); }
    void SetRowHeightsMm(std::vector<float> heights) { row_heights_mm = std::move(heights); EnsureGridSizeArrays(); }

    const std::vector<std::string>& GetLayerNames() const { return layer_names; }

    float ColumnWidthMm(int column) const;
    float RowHeightMm(int row) const;
    float LayerDepthMm(int layer) const;
    Vector3D CellOriginMm(int x, int y, int z) const;
    Vector3D CellGridPointMm(int x, int y, int z) const;
    void CellLocalBoundsMm(int x, int y, int z, Vector3D* out_min, Vector3D* out_max) const;

    const std::vector<GridLEDMapping>& GetMappings() const { return led_mappings; }
    void SetMappings(std::vector<GridLEDMapping> mappings) { led_mappings = std::move(mappings); }
    const std::vector<CustomControllerLightBlocker>& GetLightBlockers() const { return light_blockers; }
    /** Whole device's light output at full white, in lumens (0 = not set: a default by device
        type is used). JSON "light_output_lm", optional. */
    float GetLightOutputLm() const { return light_output_lm; }
    void SetLightOutputLm(float lm) { light_output_lm = lm > 0.0f ? lm : 0.0f; }

    int GetLedsPerCluster() const { return leds_per_cluster; }

    /** Setup wizard strip drawing this controller was made from (room name and corners in room
        mm), so the wizard can reopen it. JSON "wizard_path", optional; null when the controller
        was not made by the wizard or was edited since. Left out of portable presets. */
    const json& GetWizardPath() const { return wizard_path; }
    void SetWizardPath(json path) { wizard_path = std::move(path); }
    /** Each zone's LEDs run the other way (first LED at the far end); the wizard path's corners
        follow, so the strip still draws from where it starts. */
    void ReverseLedOrder();

    std::vector<LEDPosition3D> GenerateLEDPositions(float grid_scale_mm = 10.0f);

    bool RebindControllerPointers(std::vector<RGBControllerInterface*>& controllers);

    json ToJson() const;
    json ToPortablePresetJson() const;
    static std::string PresetFilenameSlug(const std::string& layout_name);
    /** Map taxonomy category → presets repo folder (`graphics_cards` → `graphics-cards`). */
    static std::string PresetCategoryFolder(const std::string& category);
    /** Relative path under controllers/: `<folder>/<brand-slug>/<name-slug>.json`. */
    static std::string PresetLibraryRelativePath(const std::string& category,
                                                 const std::string& brand,
                                                 const std::string& layout_name);
    static std::string InferCategoryFromDevice(RGBControllerInterface* controller);
    static std::string InferBrandFromDevice(RGBControllerInterface* controller);
    static std::string InferModelFromDevice(RGBControllerInterface* controller);
    static std::unique_ptr<VirtualController3D> FromJson(const json& j, std::vector<RGBControllerInterface*>& controllers);

private:
    void EnsureGridSizeArrays();
    void EnsureLayerNamesArray();
    static std::string DefaultLayerName(int layer_index);
    static float GridPointOffsetAlongAxisMm(int index, const std::vector<float>& sizes);
    float GridPointAxisMm(int index, const std::vector<float>& sizes) const;
    std::vector<float> ColumnWidthsSnapshotMm() const;
    std::vector<float> RowHeightsSnapshotMm() const;
    std::vector<float> LayerDepthsSnapshotMm() const;

    std::string name;
    std::string category;
    std::string brand;
    std::string model;
    int width;
    int height;
    int depth;
    float spacing_mm_x;
    float spacing_mm_y;
    float spacing_mm_z;
    std::vector<float> column_widths_mm;
    std::vector<float> row_heights_mm;
    std::vector<float> layer_depths_mm;
    std::vector<std::string> layer_names;
    std::vector<GridLEDMapping> led_mappings;
    std::vector<CustomControllerLightBlocker> light_blockers;
    int leds_per_cluster = 1;
    float light_output_lm = 0.0f;
    json wizard_path;
};

#endif
