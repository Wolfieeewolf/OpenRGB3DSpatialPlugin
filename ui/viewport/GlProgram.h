// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GLPROGRAM_H
#define GLPROGRAM_H

#include <QString>

#include <string>
#include <unordered_map>

class QOpenGLShaderProgram;

/** Thin GLSL program wrapper (column-major uniforms, layout-location attrs). */
class GlProgram
{
public:
    GlProgram() = default;
    ~GlProgram();

    GlProgram(const GlProgram&) = delete;
    GlProgram& operator=(const GlProgram&) = delete;
    GlProgram(GlProgram&& other) noexcept;
    GlProgram& operator=(GlProgram&& other) noexcept;

    bool Compile(const char* vertex_src, const char* fragment_src, QString* error_log = nullptr);
    void Destroy();
    bool IsValid() const;

    void Bind() const;
    void Unbind() const;

    void SetUniformMat4(const char* name, const float* column_major_16) const;
    void SetUniformMat3(const char* name, const float* column_major_9) const;
    void SetUniform1i(const char* name, int value) const;
    void SetUniform1f(const char* name, float value) const;
    void SetUniform3f(const char* name, float x, float y, float z) const;

    unsigned int Id() const;

private:
    /* Uniform location by name: looked up in the driver once per program, then from here
       (the 3D view sets several hundred uniforms per redraw). */
    int Location(const char* name) const;

    QOpenGLShaderProgram* program_ = nullptr;
    mutable std::unordered_map<std::string, int> locations_;
};

#endif
