// examples/benchmark/benchmark.cpp
// Measures per-frame time for Movement + SpatialGrid + Collision across
// different entity counts.  No external dependencies.
//
// World size is 10 000 × 10 000 world-units — chosen to keep average cell
// occupancy at ≈2–3 entities for realistic game-scale density.
// Spatial grid with cellSize=64 gives ~24 000 cells across the world,
// which keeps neighbourhood queries O(k) with k≪N.
//
// Build:  cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build
// Run:    ./build/examples/benchmark/benchmark

#include "zenith_ecs.hpp"
#include "zenith_spatial.hpp"

#include <chrono>
#include <cstdio>
#include <random>
#include <string>

// ---------------------------------------------------------------------------
struct Position { float x, y; };
struct Velocity { float dx, dy; };
struct HitEvent { Entity a, b; };

class MoveSystem : public System {
public:
    SystemRequirements getRequirements(const Registry& r) const override {
        return { r.getMask<Position, Velocity>(),
                 r.getMask<Position, Velocity>(), false };
    }
    void update(Registry& r, EventBus&, float dt) override {
        for (Entity e : r.getEntitiesWithMask(r.getMask<Position, Velocity>())) {
            auto& p = r.getComponent<Position>(e);
            auto& v = r.getComponent<Velocity>(e);
            p.x += v.dx * dt;  p.y += v.dy * dt;
            if (p.x < 0 || p.x > 10000.f) v.dx = -v.dx;
            if (p.y < 0 || p.y > 10000.f) v.dy = -v.dy;
        }
    }
};

// ---------------------------------------------------------------------------
static void run(int n, const char* label) {
    World world;
    Registry& reg = world.getRegistry();
    reg.registerComponent<Position>();
    reg.registerComponent<Velocity>();

    std::mt19937 rng(12345);
    std::uniform_real_distribution<float> rp(0.f, 10000.f);
    std::uniform_real_distribution<float> rv(-500.f, 500.f);

    for (int i = 0; i < n; ++i) {
        Entity e = reg.createEntity();
        reg.addComponent<Position>(e, {rp(rng), rp(rng)});
        reg.addComponent<Velocity>(e, {rv(rng), rv(rng)});
    }

    world.getSystemManager().addParallelSystem<MoveSystem>();
    world.getSystemManager().addSystem<SpatialGridSystem<Position>>(64.f);
    auto* gs = world.getSystemManager().getSystem<SpatialGridSystem<Position>>();
    world.getSystemManager().addSystem<CollisionSystem<Position, HitEvent>>(gs, 20.f);

    // no-op subscriber so the event infrastructure is exercised
    world.events.subscribe<HitEvent>([](HitEvent&) {});

    // Warmup
    for (int f = 0; f < 5; ++f) world.update(1.f / 60.f);

    // Timed run
    constexpr int FRAMES = 120;
    using Clock = std::chrono::high_resolution_clock;
    auto t0 = Clock::now();
    for (int f = 0; f < FRAMES; ++f) world.update(1.f / 60.f);
    auto t1 = Clock::now();

    double total_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    double avg_ms   = total_ms / FRAMES;

    printf("  [%8s]  %6d entities  — %6.3f ms/frame  (%5.1f fps budget)\n",
           label, n, avg_ms, 1000.0 / avg_ms);
}

// ---------------------------------------------------------------------------
int main() {
    printf("=== Zenith ECS Benchmark ===\n");
    printf("  Move + SpatialGrid rebuild + Collision broadphase\n");
    printf("  World: 10 000x10 000  |  Cell: 64px  |  Radius: 20px  |  120 frames\n");
    printf("  At 64px cells the grid covers ~24 400 cells — avg occupancy stays low.\n\n");

    run(    100, "100");
    run(  1'000, "1k");
    run(  5'000, "5k");
    run( 10'000, "10k");
    run( 25'000, "25k");
    run( 50'000, "50k");

    printf("\nDone.\n");
    return 0;
}
