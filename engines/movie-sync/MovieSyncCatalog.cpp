// SPDX-License-Identifier: GPL-2.0-or-later

#include "MovieSyncCatalog.h"
#include "FilePaths.h"
#include "JsonFile.h"

#include <algorithm>
#include <system_error>
#include <vector>

namespace MovieSync
{

filesystem::path CatalogFilePath(const filesystem::path& movie_effects_dir)
{
    if(movie_effects_dir.filename() == "effects")
    {
        return movie_effects_dir.parent_path() / "catalog.json";
    }
    return movie_effects_dir / "catalog.json";
}

/** A catalog's path to a show, from the effects folder. */
static bool ActionRelSafe(const std::string& action_rel)
{
    const filesystem::path rel = FilePaths::FromUtf8(action_rel);
    return !rel.empty() && !rel.is_absolute() && !FilePaths::HasDotDot(rel);
}

bool LoadCatalog(const filesystem::path& catalog_path, Catalog* out, std::string* error)
{
    out->effects.clear();
    nlohmann::json j;
    if(!JsonFile::Read(catalog_path, &j, error))
    {
        return false;
    }
    if(!j.contains("effects") || !j["effects"].is_array())
    {
        return true;
    }
    for(const nlohmann::json& ej : j["effects"])
    {
        if(!ej.is_object())
        {
            continue;
        }
        CatalogEffect e;
        e.id = ej.value("id", "");
        e.name = ej.value("name", e.id);
        e.category = ej.value("category", "");
        e.action_rel = ej.value("action", "");
        e.photosensitive = ej.value("photosensitive", false);
        if(!e.id.empty() && ActionRelSafe(e.action_rel))
        {
            out->effects.push_back(std::move(e));
        }
    }
    return true;
}

void ScanCategoryFolders(const filesystem::path& movie_effects_dir, Catalog* out)
{
    std::error_code ec;
    if(!filesystem::is_directory(movie_effects_dir, ec))
    {
        return;
    }
    /* Sorted: directory order is arbitrary on Linux. */
    auto sorted_entries = [](const filesystem::path& dir) {
        std::vector<filesystem::directory_entry> entries;
        std::error_code list_ec;
        for(const std::filesystem::directory_entry& entry : filesystem::directory_iterator(dir, list_ec))
        {
            if(list_ec)
            {
                break;
            }
            entries.push_back(entry);
        }
        std::sort(entries.begin(), entries.end());
        return entries;
    };
    for(const std::filesystem::directory_entry& cat_entry : sorted_entries(movie_effects_dir))
    {
        if(!cat_entry.is_directory())
        {
            continue;
        }
        const std::string category = cat_entry.path().filename().u8string();
        if(category.empty() || category[0] == '.' || category[0] == '_')
        {
            continue;
        }
        for(const std::filesystem::directory_entry& file_entry : sorted_entries(cat_entry.path()))
        {
            if(!file_entry.is_regular_file())
            {
                continue;
            }
            const filesystem::path path = file_entry.path();
            if(!Action::IsActionFileName(path.filename().u8string()))
            {
                continue;
            }
            Action::Pack pack;
            std::string err;
            if(!Action::LoadFromFile(path, &pack, &err) || pack.id.empty())
            {
                continue;
            }
            bool exists = false;
            for(const CatalogEffect& e : out->effects)
            {
                if(e.id == pack.id)
                {
                    exists = true;
                    break;
                }
            }
            if(exists)
            {
                continue;
            }
            CatalogEffect e;
            e.id = pack.id;
            e.name = pack.name.empty() ? pack.id : pack.name;
            e.category = category;
            e.action_rel = category + "/" + path.filename().u8string();
            e.photosensitive = false;
            out->effects.push_back(std::move(e));
        }
    }
}

const CatalogEffect* FindEffect(const Catalog& catalog, const std::string& effect_id)
{
    for(const CatalogEffect& e : catalog.effects)
    {
        if(e.id == effect_id)
        {
            return &e;
        }
    }
    return nullptr;
}

bool LoadActionForEffect(const Catalog& catalog,
                       const filesystem::path& movie_effects_dir,
                       const std::string& effect_id,
                       Action::Pack* out,
                       std::string* error)
{
    const CatalogEffect* e = FindEffect(catalog, effect_id);
    if(!e)
    {
        if(error)
        {
            *error = "unknown effect_id: " + effect_id;
        }
        return false;
    }
    if(!ActionRelSafe(e->action_rel))
    {
        if(error)
        {
            *error = "unsafe action path for effect_id: " + effect_id;
        }
        return false;
    }
    const filesystem::path path = movie_effects_dir / FilePaths::FromUtf8(e->action_rel);
    if(!FilePaths::StaysUnder(movie_effects_dir, path))
    {
        if(error)
        {
            *error = "action path escapes movie-sync effects dir";
        }
        return false;
    }
    return Action::LoadFromFile(path, out, error);
}

} // namespace MovieSync
