// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "OpenRGBPluginInterface.h"
#include "FilePaths.h"
#include <string>

/* AppData layout — must match OpenRGB3DSpatialPresets folder names (copy-paste install):
 *
 *   …/OpenRGB3DSpatialPlugin/
 *     controllers/<category>/<brand>/      (presets-style; scanned recursively)
 *     effects/volume|audio|media|shader-field|patterns/
 *     action-editor/
 *       toolbox/<section>/<name>.fx
 *       gradients.json | colors.json | curves.json   (create-on-save)
 *     triggers/
 *       effects/<name>.action.json                   (root packs)
 *       effects/<category>/<name>.action.json        (optional folders; Actions Category filter)
 *       triggers.json                                (create-on-save)
 *     movie-sync/
 *       catalog.json
 *       effects/<category>/<name>.action.json
 *       vlc/
 *     meshes/                                        (plugin-only scene props)
 *     *.stack.json                                   (plugin-only effect-stack presets)
 */

namespace PluginSettingsPaths
{
inline filesystem::path ConfigRoot(OpenRGBPluginAPIInterface* rm)
{
    return rm ? rm->GetConfigurationDirectory() : filesystem::path();
}

/** The plugin's settings object; an empty object when none are saved yet (OpenRGB returns
    JSON null then, and value()/operator[] throw on null). */
inline nlohmann::json ReadSettings(OpenRGBPluginAPIInterface* rm)
{
    nlohmann::json settings = rm ? rm->GetSettings("3DSpatialPlugin") : nlohmann::json();
    return settings.is_object() ? settings : nlohmann::json::object();
}

/** Stores the plugin's settings object and writes OpenRGB's settings file. */
inline void WriteSettings(OpenRGBPluginAPIInterface* rm, const nlohmann::json& settings)
{
    if(rm)
    {
        rm->SetSettings("3DSpatialPlugin", settings);
        rm->SaveSettings();
    }
}

inline filesystem::path PluginRoot(OpenRGBPluginAPIInterface* rm)
{
    return ConfigRoot(rm) / "plugins" / "settings" / "OpenRGB3DSpatialPlugin";
}

inline filesystem::path ControllersDir(OpenRGBPluginAPIInterface* rm)
{
    return PluginRoot(rm) / "controllers";
}

/** Rooms: named scene layouts that OpenRGB profiles share (one JSON file per room). */
inline filesystem::path RoomsDir(OpenRGBPluginAPIInterface* rm)
{
    return PluginRoot(rm) / "rooms";
}

inline filesystem::path MeshesDir(OpenRGBPluginAPIInterface* rm)
{
    return PluginRoot(rm) / "meshes";
}

/* --- Effect Library (stack engines: Volume / Audio / Media / Shader Field / Patterns) --- */

inline filesystem::path EffectsDir(OpenRGBPluginAPIInterface* rm)
{
    return PluginRoot(rm) / "effects";
}

inline filesystem::path VolumeEffectsDir(OpenRGBPluginAPIInterface* rm)
{
    return EffectsDir(rm) / "volume";
}

inline filesystem::path AudioEffectsDir(OpenRGBPluginAPIInterface* rm)
{
    return EffectsDir(rm) / "audio";
}

inline filesystem::path MediaEffectsDir(OpenRGBPluginAPIInterface* rm)
{
    return EffectsDir(rm) / "media";
}

inline filesystem::path ReactiveEffectsDir(OpenRGBPluginAPIInterface* rm)
{
    return EffectsDir(rm) / "reactive";
}

inline filesystem::path AmbilightEffectsDir(OpenRGBPluginAPIInterface* rm)
{
    return EffectsDir(rm) / "ambilight";
}

inline filesystem::path ShaderFieldDir(OpenRGBPluginAPIInterface* rm)
{
    return EffectsDir(rm) / "shader-field";
}

inline filesystem::path PatternsDir(OpenRGBPluginAPIInterface* rm)
{
    return EffectsDir(rm) / "patterns";
}

/* --- Action Editor toolbox (tools / gradients / curves / colors only) --- */

inline filesystem::path ActionEditorDir(OpenRGBPluginAPIInterface* rm)
{
    return PluginRoot(rm) / "action-editor";
}

inline filesystem::path ActionToolboxDir(OpenRGBPluginAPIInterface* rm)
{
    return ActionEditorDir(rm) / "toolbox";
}

inline filesystem::path ActionEditorGradientsFile(OpenRGBPluginAPIInterface* rm)
{
    return ActionEditorDir(rm) / "gradients.json";
}

inline filesystem::path ActionEditorColorsFile(OpenRGBPluginAPIInterface* rm)
{
    return ActionEditorDir(rm) / "colors.json";
}

inline filesystem::path ActionEditorCurvesFile(OpenRGBPluginAPIInterface* rm)
{
    return ActionEditorDir(rm) / "curves.json";
}

/* --- Triggers (when → play action) --- */

inline filesystem::path TriggersDir(OpenRGBPluginAPIInterface* rm)
{
    return PluginRoot(rm) / "triggers";
}

inline filesystem::path TriggerEffectsDir(OpenRGBPluginAPIInterface* rm)
{
    return TriggersDir(rm) / "effects";
}

inline filesystem::path TriggersFile(OpenRGBPluginAPIInterface* rm)
{
    return TriggersDir(rm) / "triggers.json";
}

/* --- Movie Sync --- */

inline filesystem::path MovieSyncDir(OpenRGBPluginAPIInterface* rm)
{
    return PluginRoot(rm) / "movie-sync";
}

inline filesystem::path MovieSyncEffectsDir(OpenRGBPluginAPIInterface* rm)
{
    return MovieSyncDir(rm) / "effects";
}

inline filesystem::path StackPresetFile(OpenRGBPluginAPIInterface* rm, const std::string& preset_name)
{
    if(!rm || !FilePaths::IsLeaf(preset_name))
    {
        return {};
    }
    return PluginRoot(rm) / FilePaths::FromUtf8(preset_name + ".stack.json");
}

inline bool IsStackPresetFile(const filesystem::path& path)
{
    return path.extension() == ".json" && path.stem().extension() == ".stack";
}

constexpr const char* kControllerLayoutJsonFilter =
    "3D controller layout (*.json);;All Files (*)";

} // namespace PluginSettingsPaths
