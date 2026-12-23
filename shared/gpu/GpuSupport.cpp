// SPDX-License-Identifier: GPL-2.0-or-later

#include "GpuSupport.h"
#include "PluginLog.h"
#include "PluginSettingsPaths.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QVersionNumber>

#include <rhi/qshaderbaker.h>

#ifdef Q_OS_WIN
#include <d3dcompiler.h>
#include <wrl/client.h>
#endif

extern OpenRGBPluginAPIInterface* g_3dspatial_plugin_api;

static const char* const kShaderPrefix =
    "#version 440\n"
    "#extension GL_EXT_control_flow_attributes : enable\n"
    "#define KEEP_LOOP [[dont_unroll]]\n"
    "#define UNIFORMS(slot) layout(std140, binding = slot) uniform\n"
    "#define TEXTURE(slot) layout(binding = slot) uniform\n"
    "#define VERTEX_ID gl_VertexIndex\n"
    "#define INSTANCE_ID gl_InstanceIndex\n"
    "#line 1\n";

bool GpuSupport::QtMatches()
{
    static const bool matches = []() {
        const QVersionNumber running = QVersionNumber::fromString(QString::fromLatin1(qVersion()));
        return running.majorVersion() == QT_VERSION_MAJOR && running.minorVersion() == QT_VERSION_MINOR;
    }();
    return matches;
}

#ifdef Q_OS_WIN
static bool WantsOpenGL()
{
    if(PluginSettingsPaths::ReadSettings(g_3dspatial_plugin_api).value("graphics_api", std::string()) == "opengl")
    {
        return true;
    }
    for(const QWidget* widget : QApplication::allWidgets())
    {
        if(widget->inherits("QOpenGLWidget"))
        {
            return true;
        }
    }
    return false;
}
#endif

QRhiWidget::Api GpuSupport::WidgetApi()
{
#if defined(Q_OS_WIN)
    static const bool opengl = WantsOpenGL(); /* one answer for all our widgets */
    return opengl ? QRhiWidget::Api::OpenGL : QRhiWidget::Api::Direct3D11;
#elif defined(Q_OS_MACOS)
    return QRhiWidget::Api::Metal;
#else
    return QRhiWidget::Api::OpenGL;
#endif
}

#ifdef Q_OS_WIN
/** Direct3D: swap the HLSL text for what Microsoft's compiler makes of it. That takes up to seconds for
 *  a big shader, and this way the result is kept on disk too. */
static bool CompileHlsl(QShader& shader, QString* error)
{
    const QShaderKey text_key(QShader::HlslShader, QShaderVersion(50));
    const QShaderKey code_key(QShader::DxbcShader, QShaderVersion(50));
    const QShaderCode text = shader.shader(text_key);
    const char* const target = shader.stage() == QShader::VertexStage    ? "vs_5_0"
                               : shader.stage() == QShader::ComputeStage ? "cs_5_0" : "ps_5_0";
    Microsoft::WRL::ComPtr<ID3DBlob> code;
    Microsoft::WRL::ComPtr<ID3DBlob> errors;
    if(FAILED(D3DCompile(text.shader().constData(), (SIZE_T)text.shader().size(), nullptr, nullptr, nullptr,
                         text.entryPoint().constData(), target, 0, 0, &code, &errors)))
    {
        *error = QString::fromUtf8(errors ? static_cast<const char*>(errors->GetBufferPointer())
                                          : "Direct3D gave no reason");
        return false;
    }
    shader.setShader(code_key, QShaderCode(QByteArray(static_cast<const char*>(code->GetBufferPointer()),
                                                      (qsizetype)code->GetBufferSize()), text.entryPoint()));
    shader.setResourceBindingMap(code_key, shader.nativeResourceBindingMap(text_key));
    shader.removeResourceBindingMap(text_key);
    shader.removeShader(text_key);
    return true;
}
#endif

QByteArray GpuSupport::ShaderFile(const QString& name)
{
    QFile file(QStringLiteral(":/shaders/") + name);
    if(!file.open(QIODevice::ReadOnly))
    {
        return QByteArray();
    }
    static const QByteArray kInclude = "#include \"";
    QByteArray text;
    while(!file.atEnd())
    {
        const QByteArray line = file.readLine();
        if(line.startsWith(kInclude))
        {
            text += ShaderFile(QString::fromUtf8(line.mid(kInclude.size(), line.lastIndexOf('"') - kInclude.size())));
        }
        else
        {
            text += line;
        }
    }
    return text;
}

static QList<QShaderBaker::GeneratedShader> TargetsFor(QRhi::Implementation api)
{
    switch(api)
    {
        case QRhi::D3D11:
        case QRhi::D3D12:
            return {{QShader::HlslShader, QShaderVersion(50)}};
        case QRhi::Metal:
            return {{QShader::MslShader, QShaderVersion(20)}};
        case QRhi::OpenGLES2:
            return {{QShader::GlslShader, QShaderVersion(330)},
                    {QShader::GlslShader, QShaderVersion(300, QShaderVersion::GlslEs)}};
        default:
            return {{QShader::SpirvShader, QShaderVersion(100)}};
    }
}

/** Where a baked shader is kept; empty when there is no settings folder. */
static QString CacheFile(const QString& name)
{
    const filesystem::path root = PluginSettingsPaths::PluginRoot(g_3dspatial_plugin_api);
    if(!root.is_absolute())
    {
        return QString();
    }
    const QString dir = QString::fromStdU16String((root / "shader-cache").u16string());
    return QDir().mkpath(dir) ? dir + QLatin1Char('/') + name + QStringLiteral(".qsb") : QString();
}

QShader GpuSupport::Bake(QRhi::Implementation api, QShader::Stage stage, const QString& name, const QByteArray& source,
                         QString* error)
{
    const QByteArray text = QByteArray(kShaderPrefix) + source;

    /* The file starts with the hash of everything that decides the result: an edited shader or
       another Qt or API bakes again, into the same file. */
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(text);
    hash.addData(QByteArray(qVersion()) + '/' + QByteArray::number((int)api) + '/' + QByteArray::number((int)stage));
    const QByteArray key = hash.result();

    const QString path = CacheFile(name);
    if(!path.isEmpty())
    {
        QFile file(path);
        if(file.open(QIODevice::ReadOnly) && file.read(key.size()) == key)
        {
            const QShader kept = QShader::fromSerialized(file.readAll());
            if(kept.isValid())
            {
                return kept;
            }
        }
    }

    QShaderBaker baker;
    baker.setSourceString(text, stage, name);
    baker.setGeneratedShaderVariants({QShader::StandardShader});
    baker.setGeneratedShaders(TargetsFor(api));
    QShader shader = baker.bake();
    QString reason = shader.isValid() ? QString() : baker.errorMessage();
#ifdef Q_OS_WIN
    if(shader.isValid() && (api == QRhi::D3D11 || api == QRhi::D3D12) && !CompileHlsl(shader, &reason))
    {
        shader = QShader();
    }
#endif
    if(!shader.isValid())
    {
        if(error)
        {
            *error = reason;
        }
        else
        {
            LOG_WARNING("[3DSpatial] Shader %s failed: %s", name.toUtf8().constData(), reason.toUtf8().constData());
        }
        return shader;
    }
    if(!path.isEmpty())
    {
        QSaveFile file(path);
        if(file.open(QIODevice::WriteOnly))
        {
            file.write(key);
            file.write(shader.serialized());
            file.commit();
        }
    }
    return shader;
}
