// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialPatternKernels.h"
#include "OpenRGB3DSpatialPlugin.h"
#include "gpu/GpuSupport.h"
#include "PluginSettingsPaths.h"
#include "SpatialShaderCatalog.h"

#include <QDirIterator>

#include <algorithm>
#include <vector>

namespace
{
struct KernelFile
{
    int index = 0;
    std::string id;   // file stem — stable across reorder / name: edits
    std::string name; // display label
    std::vector<RGBColor> colors;
    QString body;
};
} // namespace

static std::vector<KernelFile> g_kernels;
static bool g_loaded = false;

static void LoadKernels()
{
    if(g_loaded || !OpenRGB3DSpatialPlugin::APIPointer)
    {
        return;
    }
    g_loaded = true;
    const QString root = FilePaths::ToQString(
        PluginSettingsPaths::PatternsDir(OpenRGB3DSpatialPlugin::APIPointer));
    QDirIterator files(root, {QStringLiteral("*.kernel")}, QDir::Files, QDirIterator::Subdirectories);
    while(files.hasNext())
    {
        const QString path = files.next();
        const SpatialShaderCatalog::LookFile look = SpatialShaderCatalog::ReadLook(path);
        KernelFile kernel;
        kernel.id = files.fileInfo().completeBaseName().toStdString();
        kernel.name = kernel.id;
        kernel.body = look.body;
        for(const SpatialShaderCatalog::LookFile::Line& line : look.header)
        {
            if(line.key == QLatin1String("name"))
            {
                kernel.name = line.value.toStdString();
            }
            else if(line.key == QLatin1String("index"))
            {
                kernel.index = line.value.toInt();
            }
            else if(line.key == QLatin1String("colors"))
            {
                kernel.colors = SpatialShaderCatalog::ReadColors(line.value);
            }
        }
        g_kernels.push_back(std::move(kernel));
    }
    std::sort(g_kernels.begin(), g_kernels.end(), [](const KernelFile& a, const KernelFile& b) {
        if(a.index != b.index)
        {
            return a.index < b.index;
        }
        return a.id < b.id;
    });
}

static const KernelFile* KernelAt(int id)
{
    LoadKernels();
    if(g_kernels.empty())
    {
        return nullptr;
    }
    return &g_kernels[(size_t)SpatialPatternKernelClamp(id)];
}

int SpatialPatternKernelCount()
{
    LoadKernels();
    return g_kernels.empty() ? 1 : (int)g_kernels.size();
}

int SpatialPatternKernelClamp(int id)
{
    return std::clamp(id, 0, SpatialPatternKernelCount() - 1);
}

const char* SpatialPatternKernelId(int kernel_id)
{
    const KernelFile* kernel = KernelAt(kernel_id);
    return kernel ? kernel->id.c_str() : "";
}

const char* SpatialPatternKernelDisplayName(int kernel_id)
{
    const KernelFile* kernel = KernelAt(kernel_id);
    return kernel ? kernel->name.c_str() : "Sine"; /* what the shader draws with no pattern files */
}

std::vector<RGBColor> SpatialPatternKernelColors(int kernel_id)
{
    const KernelFile* kernel = KernelAt(kernel_id);
    if(!kernel || kernel->colors.empty())
    {
        return {ToRGBColor(24, 120, 220), ToRGBColor(180, 230, 255)};
    }
    return kernel->colors;
}

int SpatialPatternKernelFindById(const std::string& id)
{
    LoadKernels();
    for(size_t i = 0; i < g_kernels.size(); ++i)
    {
        if(g_kernels[i].id == id)
        {
            return (int)i;
        }
    }
    return -1;
}

QString SpatialPatternKernelShader(int kernel_id)
{
    const KernelFile* kernel = KernelAt(kernel_id);
    QString text = QString::fromUtf8(GpuSupport::ShaderFile(QStringLiteral("effects/kernel.glsl")));
    return text.replace(QStringLiteral("\nKERNEL\n"),
                        QLatin1Char('\n') + (kernel ? kernel->body : QStringLiteral("k = sin(TWO_PI * u_phase);"))
                            + QLatin1Char('\n'));
}
