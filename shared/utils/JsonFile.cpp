// SPDX-License-Identifier: GPL-2.0-or-later

#include "JsonFile.h"
#include "FilePaths.h"

#include <QByteArray>
#include <QFile>
#include <QSaveFile>

#include <system_error>
#include <utility>

/** Our biggest files are rooms and shows, a few MB. More is somebody else's file. */
static constexpr qint64 kMaxBytes = 64 * 1024 * 1024;

static bool Fail(std::string* error, const std::string& reason)
{
    if(error)
    {
        *error = reason;
    }
    return false;
}

bool JsonFile::Read(const filesystem::path& path, nlohmann::json* out, std::string* error)
{
    QFile file(FilePaths::ToQString(path));
    if(!file.open(QIODevice::ReadOnly))
    {
        return Fail(error, file.errorString().toStdString());
    }
    if(file.size() > kMaxBytes)
    {
        return Fail(error, "the file is too big");
    }
    const QByteArray text = file.readAll();
    if(file.error() != QFileDevice::NoError)
    {
        return Fail(error, file.errorString().toStdString());
    }
    try
    {
        nlohmann::json read = nlohmann::json::parse(text.cbegin(), text.cend(), nullptr, true, true);
        *out = std::move(read);
        return true;
    }
    catch(const nlohmann::json::exception& e)
    {
        return Fail(error, e.what());
    }
}

bool JsonFile::Write(const filesystem::path& path, const nlohmann::json& json, std::string* error)
{
    std::string text;
    try
    {
        text = json.dump(2);
    }
    catch(const nlohmann::json::exception& e)
    {
        return Fail(error, e.what());
    }
    std::error_code ec;
    filesystem::create_directories(path.parent_path(), ec);
    QSaveFile file(FilePaths::ToQString(path));
    if(!file.open(QIODevice::WriteOnly) || file.write(text.data(), (qint64)text.size()) != (qint64)text.size()
       || !file.commit())
    {
        return Fail(error, file.errorString().toStdString());
    }
    return true;
}
