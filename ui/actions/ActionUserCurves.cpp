// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionUserCurves.h"
#include "ActionCatalog.h"
#include "JsonFile.h"
#include "PluginLog.h"

namespace ActionUserCurves
{

static std::vector<Action::CurvePoint> BuiltinPoints(const char* id)
{
    Action::Clip clip;
    Action::ApplyBuiltinIntensityCurve(&clip, id);
    return clip.intensity_curve;
}

static std::vector<Entry> Defaults()
{
    std::vector<Entry> entries;
    for(const ActionCatalog::PresetEntry& curve : ActionCatalog::CurveEntries())
    {
        Entry entry;
        entry.id = QString::fromUtf8(curve.id);
        entry.label = QString::fromUtf8(curve.label);
        entry.points = BuiltinPoints(curve.id);
        entries.push_back(std::move(entry));
    }
    return entries;
}

static nlohmann::json PointsToJson(const std::vector<Action::CurvePoint>& points)
{
    nlohmann::json out = nlohmann::json::array();
    for(const Action::CurvePoint& point : points)
    {
        out.push_back({{"pos", point.pos}, {"value", point.value}});
    }
    return out;
}

static std::vector<Action::CurvePoint> PointsFromJson(const nlohmann::json& in)
{
    std::vector<Action::CurvePoint> points;
    for(const nlohmann::json& item : in)
    {
        points.push_back({item.at("pos").get<float>(), item.at("value").get<float>()});
    }
    return points;
}

static bool Write(const filesystem::path& path, const std::vector<Entry>& entries)
{
    nlohmann::json curves = nlohmann::json::array();
    for(const Entry& entry : entries)
    {
        curves.push_back({{"id", entry.id.toStdString()},
                          {"label", entry.label.toStdString()},
                          {"points", PointsToJson(entry.points)}});
    }
    return JsonFile::Write(path, {{"curves", curves}});
}

/** The user's curves; the built-in ones until some are saved. */
std::vector<Entry> Load(const filesystem::path& path)
{
    nlohmann::json root;
    if(!JsonFile::Read(path, &root))
    {
        return Defaults();
    }
    std::vector<Entry> entries;
    try
    {
        for(const nlohmann::json& item : root.at("curves"))
        {
            Entry entry;
            entry.id = QString::fromStdString(item.at("id").get<std::string>());
            entry.label = QString::fromStdString(item.value("label", item.at("id").get<std::string>()));
            entry.points = PointsFromJson(item.at("points"));
            if(!entry.id.isEmpty())
            {
                entries.push_back(std::move(entry));
            }
        }
    }
    catch(const nlohmann::json::exception& e)
    {
        LOG_WARNING("[3DSpatial] The saved curves are damaged: %s", e.what());
        return Defaults();
    }
    return entries.empty() ? Defaults() : entries;
}

bool Apply(Action::Clip* clip, const QString& preset_id, const filesystem::path& path)
{
    if(preset_id.isEmpty())
    {
        return false;
    }
    if(preset_id == QStringLiteral("flat"))
    {
        clip->intensity_curve.clear();
        return true;
    }
    for(const Entry& entry : Load(path))
    {
        if(entry.id != preset_id)
        {
            continue;
        }
        clip->intensity_curve = entry.points;
        return true;
    }
    return false;
}

bool Upsert(const filesystem::path& path, const Entry& entry)
{
    if(entry.id.isEmpty() || entry.points.size() < 2)
    {
        return false;
    }
    std::vector<Entry> entries = Load(path);
    bool found = false;
    for(Entry& existing : entries)
    {
        if(existing.id != entry.id)
        {
            continue;
        }
        existing = entry;
        found = true;
        break;
    }
    if(!found)
    {
        entries.push_back(entry);
    }
    return Write(path, entries);
}

} // namespace ActionUserCurves
