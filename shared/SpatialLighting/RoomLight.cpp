// SPDX-License-Identifier: GPL-2.0-or-later

#include "RoomLight.h"

#include <QSemaphore>
#include <QThreadPool>

#include <thread>

namespace RoomLight
{

void Parallel(std::size_t count, std::size_t work, const std::function<void(std::size_t, std::size_t)>& fn)
{
    unsigned int threads = std::min<unsigned int>(8u, std::max(1u, std::thread::hardware_concurrency()));
    if(work < 20000 || count < 8)
    {
        threads = 1;
    }
    if(threads <= 1)
    {
        fn(0, count);
        return;
    }
    const std::size_t chunk = (count + threads - 1) / threads;
    std::vector<std::pair<std::size_t, std::size_t>> ranges;
    for(unsigned int t = 0; t < threads; ++t)
    {
        const std::size_t b = (std::size_t)t * chunk;
        const std::size_t e = std::min(count, b + chunk);
        if(b >= e)
        {
            break;
        }
        ranges.emplace_back(b, e);
    }
    std::vector<char> failed(ranges.size(), 0);
    QSemaphore done(0);
    QThreadPool* pool = QThreadPool::globalInstance();
    int queued = 0;
    for(std::size_t i = 1; i < ranges.size(); ++i)
    {
        const std::pair<std::size_t, std::size_t> range = ranges[i];
        pool->start([&fn, &failed, &done, range, i]() {
            try
            {
                fn(range.first, range.second);
            }
            catch(...)
            {
                failed[i] = 1;
            }
            done.release();
        });
        ++queued;
    }
    try
    {
        fn(ranges[0].first, ranges[0].second);
    }
    catch(...)
    {
        failed[0] = 1;
    }
    done.acquire(queued);
    for(std::size_t i = 0; i < ranges.size(); ++i)
    {
        if(failed[i])
        {
            fn(ranges[i].first, ranges[i].second);
        }
    }
}

static uint64_t CellKey(float x, float y, float z, float inv, int owner)
{
    const int64_t ix = (int64_t)std::floor(x * inv);
    const int64_t iy = (int64_t)std::floor(y * inv);
    const int64_t iz = (int64_t)std::floor(z * inv);
    const uint64_t key = ((uint64_t)(ix & 0x1FFFFF) << 42) | ((uint64_t)(iy & 0x1FFFFF) << 21) | (uint64_t)(iz & 0x1FFFFF);
    return key ^ ((uint64_t)(owner + 2) * 0x9E3779B97F4A7C15ull);
}

void BuildLights(const std::vector<Vector3D>& pos,
                 const std::vector<int>& owner,
                 const std::vector<char>& housed,
                 const std::vector<int>& led_id,
                 float cell,
                 int max_lights,
                 std::vector<Light>& lights,
                 std::vector<int>& led_light)
{
    std::unordered_map<uint64_t, int> index;
    std::vector<int> count;
    cell = std::max(1e-3f, cell);
    for(int attempt = 0; attempt < 12; ++attempt)
    {
        lights.clear();
        index.clear();
        count.clear();
        led_light.assign(pos.size(), 0);
        const float inv = 1.0f / cell;
        for(std::size_t i = 0; i < pos.size(); ++i)
        {
            const int o = i < owner.size() ? owner[i] : -1;
            const bool solo = i < housed.size() && housed[i];
            const int id = i < led_id.size() ? led_id[i] : (int)i;
            const uint64_t key = solo ? (0xB0C5000000000000ull ^ (((uint64_t)(uint32_t)o << 24) | (uint64_t)(uint32_t)id))
                                      : CellKey(pos[i].x, pos[i].y, pos[i].z, inv, o);
            std::unordered_map<uint64_t, int>::iterator it = index.find(key);
            int k = 0;
            if(it == index.end())
            {
                k = (int)lights.size();
                index.emplace(key, k);
                Light l;
                l.key = key;
                l.owner = o;
                lights.push_back(l);
                count.push_back(0);
            }
            else
            {
                k = it->second;
            }
            lights[(std::size_t)k].pos.x += pos[i].x;
            lights[(std::size_t)k].pos.y += pos[i].y;
            lights[(std::size_t)k].pos.z += pos[i].z;
            ++count[(std::size_t)k];
            led_light[i] = k;
        }
        if((int)lights.size() <= max_lights)
        {
            break;
        }
        cell *= 1.5f;
    }
    for(std::size_t k = 0; k < lights.size(); ++k)
    {
        const float n = (float)std::max(1, count[k]);
        lights[k].pos.x /= n;
        lights[k].pos.y /= n;
        lights[k].pos.z /= n;
    }
}

void RayMapCache::Begin(std::uint64_t scene_signature, float max_dist)
{
    if(scene_signature != signature_ || max_dist != max_dist_)
    {
        maps_.clear();
        signature_ = scene_signature;
        max_dist_ = max_dist;
    }
}

void RayMapCache::Ensure(const std::vector<Light>& lights,
                         const RayTestFn& own_housing,
                         const RayTestFn& scene,
                         std::vector<const float*>& out)
{
    std::vector<const Light*> todo;
    for(const Light& l : lights)
    {
        std::unordered_map<std::uint64_t, Entry>::iterator it = maps_.find(l.key);
        if(it == maps_.end() || it->second.owner != l.owner || std::fabs(it->second.pos.x - l.pos.x) > 1e-4f
           || std::fabs(it->second.pos.y - l.pos.y) > 1e-4f || std::fabs(it->second.pos.z - l.pos.z) > 1e-4f)
        {
            todo.push_back(&l);
        }
    }
    if(!todo.empty())
    {
        const float reach = max_dist_;
        std::vector<Entry> built(todo.size());
        Parallel(todo.size(), todo.size() * (std::size_t)kRayMapSize * 4u, [&](std::size_t begin, std::size_t end) {
            for(std::size_t i = begin; i < end; ++i)
            {
                const Light& l = *todo[i];
                Entry& e = built[i];
                e.pos = l.pos;
                e.owner = l.owner;
                const Vector3D& p = l.pos;
                for(int d = 0; d < kRayMapSize; ++d)
                {
                    const Vector3D dir = RayMapDirection(d);
                    const Vector3D q = {p.x + dir.x * reach, p.y + dir.y * reach, p.z + dir.z * reach};
                    /* Its own housing first: a blocked direction gets no light at all. */
                    if(own_housing && own_housing(p, l.owner, q))
                    {
                        e.depth[d] = 0.0f;
                        continue;
                    }
                    if(!scene || !scene(p, l.owner, q))
                    {
                        e.depth[d] = reach;
                        continue;
                    }
                    /* Something is in the way: find where (to ~0.2% of the range). */
                    float lo = 0.0f;
                    float hi = reach;
                    for(int step = 0; step < 9; ++step)
                    {
                        const float mid = 0.5f * (lo + hi);
                        const Vector3D m = {p.x + dir.x * mid, p.y + dir.y * mid, p.z + dir.z * mid};
                        if(scene(p, l.owner, m))
                        {
                            hi = mid;
                        }
                        else
                        {
                            lo = mid;
                        }
                    }
                    e.depth[d] = lo;
                }
            }
        });
        for(std::size_t i = 0; i < todo.size(); ++i)
        {
            maps_[todo[i]->key] = built[i];
        }
    }
    /* Keep the cache bounded (devices come and go): rebuilt next call if it overflows. */
    if(maps_.size() > 8192)
    {
        std::unordered_map<std::uint64_t, Entry> keep;
        for(const Light& l : lights)
        {
            std::unordered_map<std::uint64_t, Entry>::iterator it = maps_.find(l.key);
            if(it != maps_.end())
            {
                keep.emplace(it->first, it->second);
            }
        }
        maps_.swap(keep);
    }
    out.resize(lights.size());
    for(std::size_t i = 0; i < lights.size(); ++i)
    {
        std::unordered_map<std::uint64_t, Entry>::iterator it = maps_.find(lights[i].key);
        out[i] = it != maps_.end() ? it->second.depth : nullptr;
    }
}

RayMapCache& SharedRayMaps()
{
    static RayMapCache cache;
    return cache;
}

} // namespace RoomLight
