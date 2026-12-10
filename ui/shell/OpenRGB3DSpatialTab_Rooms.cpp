// SPDX-License-Identifier: GPL-2.0-or-later

/* Rooms: named scene layouts shared by OpenRGB profiles (see Documentation/setup-wizard-plan.md,
   "Layouts and OpenRGB profiles"). One file per room: rooms/<file name>.json holding
   {"name": "...", "layout": {...}}, where layout is BuildLayoutJson(). */

#include "OpenRGB3DSpatialTab.h"
#include "PluginLog.h"
#include "PluginSettingsPaths.h"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace
{
/* File name for a room: letters, digits, space, '-', '_' kept; anything else becomes '_'. */
std::string RoomFileStem(const std::string& name)
{
    std::string stem;
    for(const char c : name)
    {
        const unsigned char u = static_cast<unsigned char>(c);
        stem += (std::isalnum(u) || c == ' ' || c == '-' || c == '_') ? c : '_';
    }
    while(!stem.empty() && (stem.back() == ' ' || stem.back() == '.'))
    {
        stem.pop_back();
    }
    while(!stem.empty() && stem.front() == ' ')
    {
        stem.erase(stem.begin());
    }
    return stem.empty() ? std::string("room") : stem;
}

bool ReadJsonFile(const filesystem::path& path, nlohmann::json& out)
{
    try
    {
        std::ifstream file(path.string());
        if(!file.is_open())
        {
            return false;
        }
        out = nlohmann::json::parse(file);
        return out.is_object();
    }
    catch(const std::exception& e)
    {
        LOG_WARNING("[OpenRGB3DSpatialPlugin] Could not read room file %s: %s", path.string().c_str(), e.what());
        return false;
    }
}
}

std::vector<std::string> OpenRGB3DSpatialTab::ListRooms() const
{
    std::vector<std::string> names;
    if(!resource_manager)
    {
        return names;
    }
    const filesystem::path dir = PluginSettingsPaths::RoomsDir(resource_manager);
    std::error_code ec;
    if(!filesystem::is_directory(dir, ec))
    {
        return names;
    }
    for(const filesystem::directory_entry& entry : filesystem::directory_iterator(dir, ec))
    {
        if(!entry.is_regular_file() || entry.path().extension() != ".json")
        {
            continue;
        }
        nlohmann::json room;
        if(ReadJsonFile(entry.path(), room) && room.contains("name") && room["name"].is_string()
           && room.contains("layout") && room["layout"].is_object())
        {
            names.push_back(room["name"].get<std::string>());
        }
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}

bool OpenRGB3DSpatialTab::ReadRoom(const std::string& name, nlohmann::json& layout_out) const
{
    if(!resource_manager || name.empty())
    {
        return false;
    }
    const filesystem::path path = PluginSettingsPaths::RoomsDir(resource_manager) / (RoomFileStem(name) + ".json");
    nlohmann::json room;
    if(!ReadJsonFile(path, room) || !room.contains("layout") || !room["layout"].is_object())
    {
        return false;
    }
    layout_out = room["layout"];
    return true;
}

bool OpenRGB3DSpatialTab::WriteRoom(const std::string& name, const nlohmann::json& layout) const
{
    if(!resource_manager || name.empty() || !layout.is_object())
    {
        return false;
    }
    const filesystem::path dir = PluginSettingsPaths::RoomsDir(resource_manager);
    std::error_code ec;
    filesystem::create_directories(dir, ec);
    const std::string stem = RoomFileStem(name);
    if(!PluginSettingsPaths::IsSafePathLeaf(stem + ".json"))
    {
        return false;
    }
    const filesystem::path path = dir / (stem + ".json");
    const filesystem::path temp = dir / (stem + ".json.tmp");
    try
    {
        nlohmann::json room;
        room["name"] = name;
        room["layout"] = layout;
        {
            std::ofstream file(temp.string(), std::ios::trunc);
            if(!file.is_open())
            {
                return false;
            }
            file << room.dump(2);
            if(!file.good())
            {
                return false;
            }
        }
        /* Write then rename, so a crash never leaves half a room file. */
        filesystem::rename(temp, path, ec);
        if(ec)
        {
            filesystem::remove(path, ec);
            ec.clear();
            filesystem::rename(temp, path, ec);
        }
        return !ec;
    }
    catch(const std::exception& e)
    {
        LOG_ERROR("[OpenRGB3DSpatialPlugin] Could not save room %s: %s", name.c_str(), e.what());
        return false;
    }
}

bool OpenRGB3DSpatialTab::DeleteRoom(const std::string& name) const
{
    if(!resource_manager || name.empty())
    {
        return false;
    }
    std::error_code ec;
    const bool removed = filesystem::remove(PluginSettingsPaths::RoomsDir(resource_manager) / (RoomFileStem(name) + ".json"), ec);
    return removed && !ec;
}

bool OpenRGB3DSpatialTab::SwitchToRoom(const std::string& name)
{
    if(name == current_room_)
    {
        return true;
    }
    nlohmann::json layout;
    if(!ReadRoom(name, layout))
    {
        return false;
    }
    if(effect_running)
    {
        stopEffectClicked();
    }
    LoadCustomControllers();
    cached_profile_layout_ = layout;
    LoadLayoutFromJSON(layout);
    current_room_ = name;
    /* The profile now points at another room: save the profile to keep that. */
    SetLayoutDirty();
    NotifyRoomsChanged();
    return true;
}

bool OpenRGB3DSpatialTab::SaveSceneAsRoom(const std::string& name)
{
    if(name.empty() || !WriteRoom(name, BuildLayoutJson()))
    {
        return false;
    }
    current_room_ = name;
    SetLayoutDirty();
    NotifyRoomsChanged();
    return true;
}

bool OpenRGB3DSpatialTab::StartEmptyRoom(const std::string& name)
{
    return CopyRoom(std::string(), name, 0);
}

bool OpenRGB3DSpatialTab::LayoutHasItems() const
{
    return !controller_transforms.empty() || !reference_points.empty() || !display_planes.empty()
        || !scene_props_.empty();
}

/* Reference points are shared by index: devices, screens and props can each be tied to one.
   Keep the ones a kept item uses (plus the rest when markers are copied) and renumber. */
bool OpenRGB3DSpatialTab::CopyRoom(const std::string& source, const std::string& name, int parts)
{
    if(name.empty())
    {
        return false;
    }
    nlohmann::json layout;
    if(source.empty() || source == current_room_)
    {
        layout = BuildLayoutJson();
    }
    else if(!ReadRoom(source, layout))
    {
        return false;
    }
    auto list = [&layout](const char* key) -> nlohmann::json& {
        if(!layout.contains(key) || !layout[key].is_array())
        {
            layout[key] = nlohmann::json::array();
        }
        return layout[key];
    };
    if(!(parts & ROOM_COPY_SIZE))
    {
        layout["room"]["width"] = 3000.0f;
        layout["room"]["depth"] = 3000.0f;
        layout["room"]["height"] = 2500.0f;
    }

    struct Linked { const char* list; const char* key; int part; };
    const Linked linked[] = {
        {"controllers", "linked_reference_point_index", ROOM_COPY_DEVICES},
        {"display_planes", "reference_point_index", ROOM_COPY_SCREENS},
        {"scene_props", "reference_point_index", ROOM_COPY_PROPS},
    };
    nlohmann::json& points = list("reference_points");
    std::vector<int> used_by_kept(points.size(), 0);
    std::vector<int> used_by_dropped(points.size(), 0);
    for(const Linked& l : linked)
    {
        for(const nlohmann::json& item : list(l.list))
        {
            const int ref = item.value(l.key, -1);
            if(ref >= 0 && ref < (int)points.size())
            {
                ((parts & l.part) ? used_by_kept : used_by_dropped)[ref] = 1;
            }
        }
        if(!(parts & l.part))
        {
            list(l.list) = nlohmann::json::array();
        }
    }
    std::vector<int> new_index(points.size(), -1);
    nlohmann::json kept_points = nlohmann::json::array();
    for(size_t i = 0; i < points.size(); i++)
    {
        if(used_by_kept[i] || ((parts & ROOM_COPY_MARKERS) && !used_by_dropped[i]))
        {
            new_index[i] = (int)kept_points.size();
            kept_points.push_back(points[i]);
        }
    }
    points = kept_points;
    for(const Linked& l : linked)
    {
        for(nlohmann::json& item : list(l.list))
        {
            const int ref = item.value(l.key, -1);
            if(item.contains(l.key))
            {
                item[l.key] = (ref >= 0 && ref < (int)new_index.size()) ? new_index[ref] : -1;
            }
        }
    }
    if(!(parts & ROOM_COPY_DEVICES))
    {
        layout["zones"] = nlohmann::json::object();
    }

    if(!WriteRoom(name, layout))
    {
        return false;
    }
    return SwitchToRoom(name);
}

void OpenRGB3DSpatialTab::NotifyRoomsChanged()
{
    if(on_rooms_changed)
    {
        on_rooms_changed();
    }
}
