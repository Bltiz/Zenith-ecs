// examples/hello_ecs/main.cpp
// The smallest complete Zenith ECS program.
// No external dependencies — builds with just zenith_ecs.hpp.
//
// Demonstrates:
//   • Registering components
//   • Creating / destroying entities
//   • Writing and registering a System
//   • Subscribing to events
//   • Running the world loop

#include "zenith_ecs.hpp"
#include "zenith_spatial.hpp"

#include <cmath>
#include <iostream>
#include <random>

// ---------------------------------------------------------------------------
// Components
// ---------------------------------------------------------------------------
struct Position { float x, y; };
struct Velocity { float dx, dy; };
struct Health   { float hp; };

// ---------------------------------------------------------------------------
// Events
// ---------------------------------------------------------------------------
struct CollisionEvent { Entity a, b; };

// ---------------------------------------------------------------------------
// Systems
// ---------------------------------------------------------------------------

// Moves all entities with Position + Velocity.  Bounces off a 1000×1000 box.
class MovementSystem : public System {
public:
    SystemRequirements getRequirements(const Registry& r) const override {
        return { r.getMask<Position, Velocity>(),
                 r.getMask<Position, Velocity>(), false };  // parallel-safe
    }

    void update(Registry& r, EventBus&, float dt) override {
        for (Entity e : r.getEntitiesWithMask(r.getMask<Position, Velocity>())) {
            auto& p = r.getComponent<Position>(e);
            auto& v = r.getComponent<Velocity>(e);
            p.x += v.dx * dt;
            p.y += v.dy * dt;
            if (p.x < 0 || p.x > 1000.f) v.dx = -v.dx;
            if (p.y < 0 || p.y > 1000.f) v.dy = -v.dy;
        }
    }
};

// Prints a line whenever two entities collide.
class PrintCollisionSystem : public System {
public:
    int collisionCount = 0;

    SystemRequirements getRequirements(const Registry& r) const override {
        return { r.getMask<Position>(), {}, true };
    }
    void update(Registry&, EventBus&, float) override {}  // reacts to events only
};

// ---------------------------------------------------------------------------
// Entry point
// ---------------------------------------------------------------------------
int main() {
    World world;
    Registry& reg = world.getRegistry();

    // Register every component type you plan to use
    reg.registerComponent<Position>();
    reg.registerComponent<Velocity>();
    reg.registerComponent<Health>();

    // Spawn 10 entities at random positions
    std::mt19937 rng(42);
    std::uniform_real_distribution<float> rpos(0.f, 1000.f);
    std::uniform_real_distribution<float> rvel(-200.f, 200.f);

    for (int i = 0; i < 10; ++i) {
        Entity e = reg.createEntity();
        reg.addComponent<Position>(e, {rpos(rng), rpos(rng)});
        reg.addComponent<Velocity>(e, {rvel(rng), rvel(rng)});
        reg.addComponent<Health>  (e, {100.f});
    }

    // Register systems — order matters for data flow
    world.getSystemManager().addParallelSystem<MovementSystem>();
    world.getSystemManager().addSystem<SpatialGridSystem<Position>>(64.f);

    auto* gs = world.getSystemManager().getSystem<SpatialGridSystem<Position>>();
    world.getSystemManager().addSystem<CollisionSystem<Position, CollisionEvent>>(gs, 30.f);

    // Subscribe to collision events
    int total_collisions = 0;
    world.events.subscribe<CollisionEvent>([&](CollisionEvent& ev) {
        ++total_collisions;
        (void)ev;
    });

    // Run 60 frames
    constexpr int FRAMES = 60;
    for (int f = 0; f < FRAMES; ++f)
        world.update(1.f / 60.f);

    // Report
    auto positions = reg.getEntitiesWithMask(reg.getMask<Position>());
    std::cout << "Entities alive : " << positions.size()   << "\n";
    std::cout << "Frames run     : " << FRAMES             << "\n";
    std::cout << "Collisions     : " << total_collisions   << "\n";

    // Demonstrate entity destruction + version safety
    Entity first = positions[0];
    reg.destroyEntity(first);
    std::cout << "Entity 0 alive : " << (reg.isAlive(first) ? "yes" : "no") << "\n";

    std::cout << "\nDone.\n";
    return 0;
}
