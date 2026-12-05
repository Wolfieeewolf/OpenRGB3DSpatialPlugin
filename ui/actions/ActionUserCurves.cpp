// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionUserCurves.h"
#include "ActionCatalog.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <system_error>

namespace ActionUserCurves
{

static QString PathToQString(const filesystem::path& path)
{
#ifdef _WIN32
    return QString::fromStdWString(path.wstring());
#else
    return QString::fromStdString(path.string());
#endif
}

static std::vector<Action::CurvePoint> BuiltinPoints(const char* id)
{
    Action::Clip clip;
    Action::ApplyBuiltinIntensityCurve(&clip, id);
    return clip.intensity_curve;
}

static std::vector<Entry> Defaults()
{
    std::vector<Entry> entries;
    for(const ActionCatalog::CurveEntry& curve : ActionCatalog::CurveEntries())
    {
        Entry entry;
        entry.id = QString::fromUtf8(curve.id ? curve.id : "");
        entry.label = QString::fromUtf8(curve.label ? curve.label : curve.id);
        entry.points = BuiltinPoints(curve.id);
        entries.push_back(std::move(entry));
    }
    return entries;
}

static QJsonArray PointsToJson(const std::vector<Action::CurvePoint>& points)
{
    QJsonArray arr;
    for(const Action::CurvePoint& point : points)
    {
        arr.push_back(QJsonObject{
            {QStringLiteral("pos"), point.pos},
            {QStringLiteral("value"), point.value},
        });
    }
    return arr;
}

static std::vector<Action::CurvePoint> PointsFromJson(const QJsonArray& arr)
{
    std::vector<Action::CurvePoint> points;
    for(const QJsonValue& item : arr)
    {
        const QJsonObject obj = item.toObject();
        if(!obj.contains(QStringLiteral("pos")) || !obj.contains(QStringLiteral("value")))
        {
            continue;
        }
        points.push_back({(float)obj.value(QStringLiteral("pos")).toDouble(),
                          (float)obj.value(QStringLiteral("value")).toDouble()});
    }
    return points;
}

static bool Write(const filesystem::path& path, const std::vector<Entry>& entries)
{
    std::error_code ec;
    filesystem::create_directories(path.parent_path(), ec);
    QJsonArray arr;
    for(const Entry& entry : entries)
    {
        arr.push_back(QJsonObject{
            {QStringLiteral("id"), entry.id},
            {QStringLiteral("label"), entry.label},
            {QStringLiteral("points"), PointsToJson(entry.points)},
        });
    }
    QFile file(PathToQString(path));
    if(!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        return false;
    }
    file.write(QJsonDocument(QJsonObject{{QStringLiteral("curves"), arr}}).toJson());
    return true;
}


std::vector<Entry> Load(const filesystem::path& path)
{
    QFile file(PathToQString(path));
    if(!file.open(QIODevice::ReadOnly))
    {
        /* Builtins only — do not create curves.json until Upsert/Save. */
        return Defaults();
    }
    if(file.size() > (qint64)Action::kMaxPackJsonBytes)
    {
        return Defaults();
    }
    const QJsonArray arr = QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("curves")).toArray();
    std::vector<Entry> entries;
    for(const QJsonValue& item : arr)
    {
        const QJsonObject obj = item.toObject();
        Entry entry;
        entry.id = obj.value(QStringLiteral("id")).toString();
        entry.label = obj.value(QStringLiteral("label")).toString(entry.id);
        entry.points = PointsFromJson(obj.value(QStringLiteral("points")).toArray());
        if(entry.id.isEmpty())
        {
            continue;
        }
        entries.push_back(std::move(entry));
    }
    if(entries.empty())
    {
        return Defaults();
    }
    return entries;
}

bool Apply(Action::Clip* clip, const QString& preset_id, const filesystem::path& path)
{
    if(!clip || preset_id.isEmpty())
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
