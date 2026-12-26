// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionVolumeField.h"
#include "ActionScript.h"
#include "FilePaths.h"
#include "SpatialShaderCatalog.h"

#include <QString>

#include <string>
#include <unordered_map>

namespace Action
{

static QString FindInToolbox(const filesystem::path& toolbox, const std::string& shader_id)
{
    const std::string file_name = shader_id + ".fs";
    std::error_code ec;
    if(toolbox.empty() || !filesystem::is_directory(toolbox, ec))
    {
        return QString();
    }
    for(const filesystem::directory_entry& entry : filesystem::recursive_directory_iterator(toolbox, ec))
    {
        if(entry.path().filename().u8string() == file_name && entry.is_regular_file(ec))
        {
            return FilePaths::ToQString(entry.path());
        }
    }
    return QString();
}

class VolumeFieldImpl : public ActionField
{
public:
    bool Uses(const std::string& effect_id) const override
    {
        return script::UsesField(effect_id);
    }

    bool PrepareForClip(const Clip& clip, int local_ms) override
    {
        const std::string shader_id = script::FieldShader(script::FileId(clip));
        if(shader_id.empty())
        {
            return false;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        float params[6];
        const float time_sec = ClipParams(clip, local_ms, 0.01f, params);
        return Prepare(shader_id, Body(shader_id), time_sec, params, 6);
    }

    void Reset() override
    {
        ActionField::Reset();
        std::lock_guard<std::mutex> lock(mutex_);
        bodies_.clear();
    }

    void SetToolboxDirectory(const filesystem::path& dir)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        toolbox_ = dir;
    }

protected:
    float MapAxis(float room01, float origin01) const override
    {
        return 0.5f + (room01 - origin01) / origin_.size;
    }

private:
    const QString& Body(const std::string& shader_id)
    {
        const std::unordered_map<std::string, QString>::iterator cached = bodies_.find(shader_id);
        if(cached != bodies_.end())
        {
            return cached->second;
        }
        QString body = SpatialShaderCatalog::ReadLook(FindInToolbox(toolbox_, shader_id)).body;
        if(body.trimmed().isEmpty())
        {
            body = SpatialShaderCatalog::LoadEffectShader(QString::fromStdString(shader_id));
        }
        return bodies_.emplace(shader_id, body).first->second;
    }

    filesystem::path                         toolbox_;
    std::unordered_map<std::string, QString> bodies_;
};

static VolumeFieldImpl& Field()
{
    static VolumeFieldImpl field;
    return field;
}

ActionField& VolumeField()
{
    return Field();
}

void SetFieldToolboxDirectory(const filesystem::path& dir)
{
    Field().SetToolboxDirectory(dir);
    ResetFields();
}

} // namespace Action
