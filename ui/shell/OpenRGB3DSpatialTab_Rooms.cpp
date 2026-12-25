// SPDX-License-Identifier: GPL-2.0-or-later

/* Rooms: named scene layouts shared by OpenRGB profiles (see the setup wizard plan,
   "Layouts and OpenRGB profiles"). One file per room: rooms/<file name>.json holding
   {"name": "...", "layout": {...}}, where layout is BuildLayoutJson(). */

#include "OpenRGB3DSpatialTab.h"
#include "PluginLog.h"
#include "PluginSettingsPaths.h"
#include "SetupWizardDialog.h"

#include <algorithm>
#include <cctype>
#include <fstream>

/* File name for a room: letters, digits, space, '-', '_' kept; anything else becomes '_'. */
static std::string RoomFileStem(const std::string& name)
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

/* The room's file, or an empty path when its name can't make a safe file name. */
static filesystem::path RoomFile(OpenRGBPluginAPIInterface* rm, const std::string& name)
{
    const std::string leaf = RoomFileStem(name) + ".json";
    if(!rm || name.empty() || !PluginSettingsPaths::IsSafePathLeaf(leaf))
    {
        return filesystem::path();
    }
    return PluginSettingsPaths::RoomsDir(rm) / leaf;
}

static bool ReadJsonFile(const filesystem::path& path, nlohmann::json& out)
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

std::vector<std::string> OpenRGB3DSpatialTab::ListRooms() const
{
    if(room_names_valid_ || !resource_manager)
    {
        return room_names_;
    }
    room_names_.clear();
    room_names_valid_ = true;
    const filesystem::path dir = PluginSettingsPaths::RoomsDir(resource_manager);
    std::error_code ec;
    if(!filesystem::is_directory(dir, ec))
    {
        return room_names_;
    }
    for(const filesystem::directory_entry& entry : filesystem::directory_iterator(dir, ec))
    {
        nlohmann::json room;
        if(entry.is_regular_file() && entry.path().extension() == ".json" && ReadJsonFile(entry.path(), room)
           && room.contains("name") && room["name"].is_string() && room.contains("layout") && room["layout"].is_object())
        {
            room_names_.push_back(room["name"].get<std::string>());
        }
    }
    std::sort(room_names_.begin(), room_names_.end());
    room_names_.erase(std::unique(room_names_.begin(), room_names_.end()), room_names_.end());
    return room_names_;
}

bool OpenRGB3DSpatialTab::RoomNameTaken(const std::string& name) const
{
    const std::string stem = RoomFileStem(name);
    for(const std::string& room : ListRooms())
    {
        if(RoomFileStem(room) == stem)
        {
            return true;
        }
    }
    return false;
}

bool OpenRGB3DSpatialTab::ReadRoom(const std::string& name, nlohmann::json& layout_out) const
{
    const filesystem::path path = RoomFile(resource_manager, name);
    nlohmann::json room;
    if(path.empty() || !ReadJsonFile(path, room) || !room.contains("layout") || !room["layout"].is_object())
    {
        return false;
    }
    const std::string error = ValidateLayoutDocument(room["layout"]);
    if(!error.empty())
    {
        LOG_WARNING("[OpenRGB3DSpatialPlugin] Room \"%s\" can't be opened: %s", name.c_str(), error.c_str());
        return false;
    }
    layout_out = room["layout"];
    return true;
}

bool OpenRGB3DSpatialTab::WriteRoom(const std::string& name, const nlohmann::json& layout) const
{
    const filesystem::path path = RoomFile(resource_manager, name);
    if(path.empty() || !layout.is_object())
    {
        return false;
    }
    std::error_code ec;
    filesystem::create_directories(path.parent_path(), ec);
    filesystem::path temp = path;
    temp += ".tmp";
    room_names_valid_ = false;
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
    const filesystem::path path = RoomFile(resource_manager, name);
    std::error_code ec;
    room_names_valid_ = false;
    return !path.empty() && filesystem::remove(path, ec) && !ec;
}

void OpenRGB3DSpatialTab::DeleteCurrentRoom()
{
    if(current_room_.empty())
    {
        return;
    }
    DeleteRoom(current_room_);
    current_room_.clear();
    SetLayoutDirty();
    emit roomsChanged();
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
    current_room_.clear(); /* a layout that fails to load must never be saved over a room */
    try
    {
        LoadLayoutFromJSON(layout);
    }
    catch(const std::exception& e)
    {
        LOG_ERROR("[OpenRGB3DSpatialPlugin] Room \"%s\" is damaged: %s", name.c_str(), e.what());
        SetLayoutDirty();
        return false;
    }
    current_room_ = name;
    /* The profile now points at another room: save the profile to keep that. */
    SetLayoutDirty();
    emit roomsChanged();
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
        layout["room"]["width"] = kRoomDefaultWidthMm;
        layout["room"]["depth"] = kRoomDefaultDepthMm;
        layout["room"]["height"] = kRoomDefaultHeightMm;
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
