// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionUserGradients.h"
#include "JsonFile.h"
#include "ActionCatalog.h"
#include "PluginLog.h"

#include <QLinearGradient>
#include <QPainter>
#include <algorithm>

namespace ActionUserGradients
{

static nlohmann::json StopsToJson(const std::vector<Action::GradientStop>& stops)
{
    nlohmann::json out = nlohmann::json::array();
    for(const Action::GradientStop& stop : stops)
    {
        out.push_back({
            {"pos", stop.pos},
            {"r", RGBGetRValue(stop.color)},
            {"g", RGBGetGValue(stop.color)},
            {"b", RGBGetBValue(stop.color)},
        });
    }
    return out;
}

static std::vector<Action::GradientStop> StopsFromJson(const nlohmann::json& in)
{
    std::vector<Action::GradientStop> stops;
    for(const nlohmann::json& item : in)
    {
        stops.push_back({item.at("pos").get<float>(),
                         ToRGBColor(item.at("r").get<int>(), item.at("g").get<int>(), item.at("b").get<int>())});
    }
    return stops;
}

namespace
{
/* As saved: the user's own gradients, changed built-in ones, and built-in ones the user removed. */
struct RawEntry
{
    QString id;
    QString label;
    std::vector<Action::GradientStop> stops;
    bool hidden = false;
};
} // namespace

static std::vector<RawEntry> ReadAll(const filesystem::path& path)
{
    nlohmann::json root;
    if(!JsonFile::Read(path, &root))
    {
        return {};
    }
    std::vector<RawEntry> entries;
    try
    {
        for(const nlohmann::json& item : root.at("gradients"))
        {
            entries.push_back({QString::fromStdString(item.at("id").get<std::string>()),
                               QString::fromStdString(item.value("label", std::string())),
                               StopsFromJson(item.value("stops", nlohmann::json::array())),
                               item.value("hidden", false)});
        }
    }
    catch(const nlohmann::json::exception& e)
    {
        LOG_WARNING("[3DSpatial] The saved gradients are damaged: %s", e.what());
        return {};
    }
    return entries;
}

static bool WriteAll(const filesystem::path& path, const std::vector<RawEntry>& entries)
{
    nlohmann::json root;
    root["gradients"] = nlohmann::json::array();
    for(const RawEntry& entry : entries)
    {
        nlohmann::json item = {
            {"id", entry.id.toStdString()},
            {"label", entry.label.toStdString()},
            {"stops", StopsToJson(entry.stops)},
        };
        if(entry.hidden)
        {
            item["hidden"] = true;
        }
        root["gradients"].push_back(std::move(item));
    }
    return JsonFile::Write(path, root);
}

QString MakeId(const QString& label)
{
    QString id = QStringLiteral("user_");
    for(const QChar ch : label.trimmed().toLower())
    {
        if(ch.isLetterOrNumber())
        {
            id.append(ch);
        }
        else if(ch.isSpace() || ch == QLatin1Char('-') || ch == QLatin1Char('_'))
        {
            id.append(QLatin1Char('_'));
        }
    }
    while(id.endsWith(QLatin1Char('_')))
    {
        id.chop(1);
    }
    if(id == QStringLiteral("user"))
    {
        id = QStringLiteral("user_gradient");
    }
    return id;
}

bool IsBuiltin(const QString& id)
{
    for(const ActionCatalog::PresetEntry& entry : ActionCatalog::GradientEntries())
    {
        if(id == QString::fromUtf8(entry.id))
        {
            return true;
        }
    }
    return false;
}

static std::vector<Entry> BuiltinDefaults()
{
    std::vector<Entry> entries;
    for(const ActionCatalog::PresetEntry& preset : ActionCatalog::GradientEntries())
    {
        Action::Clip clip;
        if(Action::ApplyGradientPresetId(&clip, preset.id))
        {
            entries.push_back({QString::fromUtf8(preset.id), QString::fromUtf8(preset.label), clip.gradient});
        }
    }
    return entries;
}

std::vector<Entry> Visible(const filesystem::path& path)
{
    std::vector<Entry> entries = BuiltinDefaults();
    for(const RawEntry& raw : ReadAll(path))
    {
        if(raw.hidden)
        {
            entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const Entry& entry) {
                return entry.id == raw.id;
            }), entries.end());
            continue;
        }
        if(raw.stops.empty())
        {
            continue;
        }
        std::vector<Entry>::iterator found = std::find_if(entries.begin(), entries.end(), [&](const Entry& entry) {
            return entry.id == raw.id;
        });
        if(found != entries.end())
        {
            if(!raw.label.isEmpty())
            {
                found->label = raw.label;
            }
            found->stops = raw.stops;
            found->customized = true;
            continue;
        }
        entries.push_back({raw.id, raw.label.isEmpty() ? raw.id : raw.label, raw.stops, true});
    }
    return entries;
}

std::vector<Entry> Hidden(const filesystem::path& path)
{
    const std::vector<RawEntry> saved = ReadAll(path);
    std::vector<Entry> entries;
    for(const Entry& builtin : BuiltinDefaults())
    {
        if(std::any_of(saved.begin(), saved.end(),
                       [&builtin](const RawEntry& raw) { return raw.hidden && raw.id == builtin.id; }))
        {
            entries.push_back(builtin);
        }
    }
    return entries;
}

bool Replace(const filesystem::path& path, const QString& id, const QString& label, const std::vector<Action::GradientStop>& stops)
{
    if(id.isEmpty() || stops.empty())
    {
        return false;
    }
    std::vector<RawEntry> raw = ReadAll(path);
    bool found = false;
    for(RawEntry& entry : raw)
    {
        if(entry.id != id)
        {
            continue;
        }
        entry.label = label;
        entry.stops = stops;
        entry.hidden = false;
        found = true;
        break;
    }
    if(!found)
    {
        raw.push_back({id, label, stops, false});
    }
    return WriteAll(path, raw);
}

bool Remove(const filesystem::path& path, const QString& id)
{
    if(id.isEmpty())
    {
        return false;
    }
    std::vector<RawEntry> raw = ReadAll(path);
    if(IsBuiltin(id))
    {
        bool found = false;
        for(RawEntry& entry : raw)
        {
            if(entry.id != id)
            {
                continue;
            }
            entry.hidden = true;
            entry.stops.clear();
            found = true;
            break;
        }
        if(!found)
        {
            raw.push_back({id, QString(), {}, true});
        }
    }
    else
    {
        raw.erase(std::remove_if(raw.begin(), raw.end(), [&](const RawEntry& entry) {
            return entry.id == id;
        }), raw.end());
    }
    return WriteAll(path, raw);
}

bool Reset(const filesystem::path& path, const QString& id)
{
    if(!IsBuiltin(id))
    {
        return false;
    }
    std::vector<RawEntry> raw = ReadAll(path);
    raw.erase(std::remove_if(raw.begin(), raw.end(), [&](const RawEntry& entry) {
        return entry.id == id;
    }), raw.end());
    return WriteAll(path, raw);
}

bool Apply(Action::Clip* clip, const QString& preset_id, const filesystem::path& path)
{
    for(const Entry& entry : Visible(path))
    {
        if(entry.id == preset_id && entry.customized)
        {
            clip->gradient = entry.stops;
            clip->color = entry.stops.front().color;
            clip->color_from = entry.stops.front().color;
            clip->color_to = entry.stops.back().color;
            return true;
        }
    }
    return false;
}

QPixmap Preview(const std::vector<Action::GradientStop>& stops, int w, int h)
{
    QPixmap pm(w, h);
    QPainter painter(&pm);
    QLinearGradient grad(0, 0, w, 0);
    for(const Action::GradientStop& stop : stops)
    {
        grad.setColorAt(std::clamp(stop.pos, 0.0f, 1.0f),
                        QColor(RGBGetRValue(stop.color), RGBGetGValue(stop.color), RGBGetBValue(stop.color)));
    }
    painter.fillRect(pm.rect(), grad);
    return pm;
}

} // namespace ActionUserGradients
