// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "ActionPlays.h"
#include "filesystem.h"

#include <string>

namespace MovieSync
{

struct Catalog;

/** Plays the catalog's looks: `pulse` once, `level` until it is let go. */
class CueRuntime
{
public:
    /** Why the last look did not play. */
    enum class Problem
    {
        None,
        Unknown,        /**< not in the catalog */
        Photosensitive, /**< not allowed */
        Broken,         /**< its file does not load; Detail() says why */
    };

    void SetMovieEffectsDir(const filesystem::path& dir) { movie_effects_dir_ = dir; }
    void SetCatalog(const Catalog* catalog) { catalog_ = catalog; }
    /** Switching it off also stops photosensitive looks that are already running. */
    void SetAllowPhotosensitive(bool allow);

    void OnEffect(const std::string& effect_id, const std::string& edge, bool active);

    Action::Plays& plays() { return plays_; }
    bool IsPlaying() const { return plays_.IsPlaying(); }
    Problem LastProblem() const { return problem_; }
    const std::string& Detail() const { return detail_; }

private:
    Problem Start(const std::string& effect_id, bool level);
    bool Photosensitive(const std::string& effect_id) const;

    filesystem::path movie_effects_dir_;
    const Catalog* catalog_ = nullptr;
    bool allow_photosensitive_ = false;
    Action::Plays plays_;
    Problem problem_ = Problem::None;
    std::string detail_;
};

} // namespace MovieSync
