// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SCENEOBJECT_H
#define SCENEOBJECT_H

enum class SceneObjectKind
{
    None,
    Device,
    ReferencePoint,
    DisplayPlane,
    SceneProp,
};

/** One thing in the room: its kind and its place in that kind's list. */
struct SceneObject
{
    SceneObjectKind kind  = SceneObjectKind::None;
    int             index = -1;

    bool operator==(const SceneObject& other) const { return kind == other.kind && index == other.index; }
    bool operator!=(const SceneObject& other) const { return !(*this == other); }
};

#endif
