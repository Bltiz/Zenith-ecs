#pragma once
// zenith_spatial.hpp — O(N) spatial broadphase for bullet-hell scale collision
//
// Architecture:
//   SpatialGrid         — uniform-cell hash map; O(1) insert, O(k) query (k≈9 cells)
//   SpatialGridSystem   — rebuilds the grid every frame from all Position entities
//   CollisionSystem     — replaces the O(N²) loop in MovementSystem; queries the
//                         grid and publishes collision events for nearby pairs
//
// Performance contract:
//   With cellSize ≥ 2 × collisionRadius, every pair of entities that could
//   collide shares at most a 2-cell gap, so the 3×3 neighbourhood query
//   misses nothing.  Complexity drops from O(N²) → O(N × k) where k is
//   the average neighbourhood population (typically < 10 for spread entities).
//
// Usage:
//   // Register in this order so the grid is ready before collision runs:
//   sm.addSystem<MovementSystem>();                         // parallel wave
//   sm.addSystem<SpatialGridSystem>(64.f);                 // serial, after move
//   auto* gs = sm.getSystem<SpatialGridSystem>();
//   sm.addSystem<CollisionSystem>(gs, COLLISION_RADIUS);   // serial, after grid
//
//   // Query from anywhere that has a SpatialGridSystem*:
//   std::vector<Entity> nearby;
//   gs->grid().query(x, y, nearby);

#ifndef ZENITH_SPATIAL_HPP
#define ZENITH_SPATIAL_HPP

#include "zenith_ecs.hpp"
#include <unordered_map>
#include <vector>
#include <cmath>
#include <cstdint>
#include <algorithm>

// ---------------------------------------------------------------------------
// SpatialGrid — 2D uniform-cell hash map
// ---------------------------------------------------------------------------
class SpatialGrid {
public:
    // Cell size in world pixels.  Must be ≥ 2 × collision radius for
    // correctness (all colliding pairs will share a 3×3 neighbourhood).
    float cellSize;

    // Per-cell entity list and per-occupied-cell key list for fast clear().
    std::unordered_map<int64_t, std::vector<Entity>> cells;
    std::vector<int64_t>                             occupiedKeys;

    explicit SpatialGrid(float cs = 64.f) : cellSize(cs) {
        cells.reserve(512);
        occupiedKeys.reserve(512);
    }

    // ---- Mutation --------------------------------------------------------

    void insert(Entity e, float x, float y) {
        const int64_t k = makeKey(toCell(x), toCell(y));
        auto& cell = cells[k];
        if (cell.empty()) occupiedKeys.push_back(k);
        cell.push_back(e);
    }

    // Clear only occupied cells so vector capacity is preserved (no realloc
    // after the first few frames).
    void clear() {
        for (int64_t k : occupiedKeys) cells[k].clear();
        occupiedKeys.clear();
    }

    // ---- Query -----------------------------------------------------------

    // Append all entities in the 3×3 neighbourhood around (x, y) to `out`.
    // Caller is responsible for deduplication / self-filtering.
    void query(float x, float y, std::vector<Entity>& out) const {
        const int cx = toCell(x), cy = toCell(y);
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                auto it = cells.find(makeKey(cx + dx, cy + dy));
                if (it != cells.end() && !it->second.empty())
                    out.insert(out.end(), it->second.begin(), it->second.end());
            }
    }

    // ---- Debug / stats ---------------------------------------------------

    struct CellInfo {
        int    cx, cy;   // cell grid coordinates
        size_t count;    // entities in this cell
    };

    // Snapshot of all occupied cells — for heatmap overlays in the editor.
    std::vector<CellInfo> snapshot() const {
        std::vector<CellInfo> out;
        out.reserve(occupiedKeys.size());
        for (int64_t k : occupiedKeys) {
            auto [cx, cy] = decodeKey(k);
            out.push_back({cx, cy, cells.find(k)->second.size()});
        }
        return out;
    }

    size_t occupiedCellCount() const { return occupiedKeys.size(); }

    size_t totalEntityCount() const {
        size_t n = 0;
        for (int64_t k : occupiedKeys) n += cells.find(k)->second.size();
        return n;
    }

    size_t maxOccupancy() const {
        size_t m = 0;
        for (int64_t k : occupiedKeys) m = std::max(m, cells.find(k)->second.size());
        return m;
    }

    // ---- Key encoding (public for tests) ---------------------------------
    static int64_t makeKey(int cx, int cy) {
        // Pack two signed 32-bit cell indices into one int64_t.
        // Using uint32_t cast handles negative indices without aliasing.
        return (int64_t)(uint32_t)cx | ((int64_t)(uint32_t)cy << 32);
    }
    static std::pair<int, int> decodeKey(int64_t k) {
        return { (int32_t)(k & 0xFFFFFFFFLL),
                 (int32_t)(k >> 32) };
    }

private:
    int toCell(float v) const {
        return (int)std::floor(v / cellSize);
    }
};

// ---------------------------------------------------------------------------
// SpatialGridSystem — clears and populates the grid every frame
//   PosComp  any component with public float x, y members
// ---------------------------------------------------------------------------
template<typename PosComp>
class SpatialGridSystem : public System {
    SpatialGrid grid_;

public:
    explicit SpatialGridSystem(float cellSize = 64.f) : grid_(cellSize) {}

    // Serial (mainThreadOnly = true) so it runs after MovementSystem's
    // parallel wave has finished writing PosComp components.
    SystemRequirements getRequirements(const Registry& reg) const override {
        return { reg.getMask<PosComp>(), {}, true };
    }

    void update(Registry& registry, EventBus&, float) override {
        grid_.clear();
        for (Entity e : registry.getEntitiesWithMask(registry.getMask<PosComp>())) {
            auto& p = registry.getComponent<PosComp>(e);
            grid_.insert(e, p.x, p.y);
        }
    }

    const SpatialGrid& grid()     const { return grid_; }
    float              cellSize() const { return grid_.cellSize; }
};

// ---------------------------------------------------------------------------
// CollisionSystem — O(N × k) broadphase  (k = neighbourhood population ≈ 9)
//   PosComp      component with float x, y members
//   CollisionEvt event type constructible as CollisionEvt{entityA, entityB}
// ---------------------------------------------------------------------------
template<typename PosComp, typename CollisionEvt>
class CollisionSystem : public System {
    SpatialGridSystem<PosComp>* gridSys_;
    float                       radiusSq_;

public:
    CollisionSystem(SpatialGridSystem<PosComp>* gridSys, float radius = 20.f)
        : gridSys_(gridSys), radiusSq_(radius * radius) {}

    // Serial — depends on the grid being fully built for this frame.
    SystemRequirements getRequirements(const Registry& reg) const override {
        return { reg.getMask<PosComp>(), {}, true };
    }

    void update(Registry& registry, EventBus& events, float) override {
        if (!gridSys_) return;
        const SpatialGrid& grid = gridSys_->grid();

        std::vector<Entity> nearby;
        nearby.reserve(64);

        for (Entity e : registry.getEntitiesWithMask(registry.getMask<PosComp>())) {
            auto& p = registry.getComponent<PosComp>(e);

            nearby.clear();
            grid.query(p.x, p.y, nearby);

            for (Entity other : nearby) {
                if (other.id <= e.id) continue;   // each pair once
                if (!registry.isAlive(other)) continue;

                auto& po = registry.getComponent<PosComp>(other);
                float dx = p.x - po.x, dy = p.y - po.y;
                if (dx * dx + dy * dy < radiusSq_)
                    events.publish(CollisionEvt{e, other});
            }
        }
    }
};

#endif // ZENITH_SPATIAL_HPP
