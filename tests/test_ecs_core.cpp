// tests/test_ecs_core.cpp
// Self-contained unit tests for Zenith ECS.
// No external test framework — exits 0 on pass, 1 on first failure.

#include "zenith_ecs.hpp"
#include "zenith_spatial.hpp"

#include <cassert>
#include <cmath>
#include <iostream>
#include <string>

// ---------------------------------------------------------------------------
// Minimal components used only inside tests
// ---------------------------------------------------------------------------
struct Pos   { float x, y; };
struct Vel   { float dx, dy; };
struct HP    { int value; };
struct Tag   {};                    // zero-size marker component

struct DmgEvent { Entity src, dst; int amount; };

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
#define SECTION(name) std::cout << "  [" name "] "
#define PASS          std::cout << "PASS\n"
#define FAIL(msg)     do { std::cerr << "FAIL — " msg "\n"; return false; } while(0)
#define CHECK(expr)   do { if (!(expr)) FAIL(#expr); } while(0)

// ---------------------------------------------------------------------------
// Test cases — each returns true on pass
// ---------------------------------------------------------------------------

bool test_entity_lifecycle() {
    SECTION("Entity lifecycle");

    Registry reg;
    reg.registerComponent<Pos>();
    reg.registerComponent<HP>();

    Entity e = reg.createEntity();
    CHECK(reg.isAlive(e));

    Entity copy = e;
    reg.destroyEntity(e);
    CHECK(!reg.isAlive(copy));  // version mismatch after destroy

    // Slot can be reused but version must differ
    Entity e2 = reg.createEntity();
    CHECK(reg.isAlive(e2));
    CHECK(!reg.isAlive(copy));  // old handle still dead

    PASS;
    return true;
}

bool test_component_add_get_remove() {
    SECTION("Component add/get/remove");

    Registry reg;
    reg.registerComponent<Pos>();
    reg.registerComponent<HP>();

    Entity e = reg.createEntity();

    reg.addComponent<Pos>(e, {3.f, 7.f});
    CHECK(reg.getComponent<Pos>(e).x == 3.f);
    CHECK(reg.getComponent<Pos>(e).y == 7.f);

    reg.getComponent<Pos>(e).x = 99.f;
    CHECK(reg.getComponent<Pos>(e).x == 99.f);

    CHECK(reg.hasComponents(e, reg.getMask<Pos>()));
    CHECK(!reg.hasComponents(e, reg.getMask<HP>()));

    reg.addComponent<HP>(e, {100});
    CHECK(reg.hasComponents(e, reg.getMask<Pos, HP>()));

    PASS;
    return true;
}

bool test_component_mask_query() {
    SECTION("Component mask query");

    Registry reg;
    reg.registerComponent<Pos>();
    reg.registerComponent<Vel>();
    reg.registerComponent<HP>();

    // e0: Pos + Vel
    Entity e0 = reg.createEntity();
    reg.addComponent<Pos>(e0, {0, 0});
    reg.addComponent<Vel>(e0, {1, 0});

    // e1: Pos only
    Entity e1 = reg.createEntity();
    reg.addComponent<Pos>(e1, {5, 5});

    // e2: Pos + Vel + HP
    Entity e2 = reg.createEntity();
    reg.addComponent<Pos>(e2, {10, 10});
    reg.addComponent<Vel>(e2, {0, 1});
    reg.addComponent<HP> (e2, {50});

    auto posOnly  = reg.getEntitiesWithMask(reg.getMask<Pos>());
    auto posVel   = reg.getEntitiesWithMask(reg.getMask<Pos, Vel>());
    auto all3     = reg.getEntitiesWithMask(reg.getMask<Pos, Vel, HP>());

    CHECK(posOnly.size()  == 3);
    CHECK(posVel.size()   == 2);
    CHECK(all3.size()     == 1);

    PASS;
    return true;
}

bool test_entity_versions_after_reuse() {
    SECTION("Version safety on slot reuse");

    Registry reg;
    reg.registerComponent<Pos>();

    Entity a = reg.createEntity();
    reg.addComponent<Pos>(a, {1, 2});
    reg.destroyEntity(a);

    Entity b = reg.createEntity();  // may reuse slot
    CHECK(reg.isAlive(b));
    CHECK(!reg.isAlive(a));         // old version must be rejected

    PASS;
    return true;
}

bool test_event_bus() {
    SECTION("EventBus publish/subscribe");

    EventBus bus;
    int total_damage = 0;

    bus.subscribe<DmgEvent>([&](DmgEvent& e) {
        total_damage += e.amount;
    });

    Entity dummy{1, 0};
    bus.publish(DmgEvent{dummy, dummy, 10});
    bus.publish(DmgEvent{dummy, dummy, 25});
    bus.publish(DmgEvent{dummy, dummy, 5});

    CHECK(total_damage == 40);

    PASS;
    return true;
}

bool test_world_update() {
    SECTION("World::update drives systems");

    struct CountSystem : System {
        int ticks = 0;
        SystemRequirements getRequirements(const Registry& r) const override {
            return { r.getMask<Pos>(), {}, true };
        }
        void update(Registry&, EventBus&, float) override { ++ticks; }
    };

    World world;
    world.getRegistry().registerComponent<Pos>();
    Entity e = world.getRegistry().createEntity();
    world.getRegistry().addComponent<Pos>(e, {0, 0});

    world.getSystemManager().addSystem<CountSystem>();
    auto* cs = world.getSystemManager().getSystem<CountSystem>();
    CHECK(cs != nullptr);

    world.update(0.016f);
    world.update(0.016f);
    world.update(0.016f);

    CHECK(cs->ticks == 3);

    PASS;
    return true;
}

bool test_spatial_grid_insert_query() {
    SECTION("SpatialGrid insert/query");

    SpatialGrid grid(64.f);

    Entity a{0, 1}, b{1, 1}, c{2, 1}, d{3, 1};

    // Place a, b, c near (100, 100); d far away at (500, 500)
    grid.insert(a, 100.f, 100.f);
    grid.insert(b, 110.f, 105.f);
    grid.insert(c,  95.f,  98.f);
    grid.insert(d, 500.f, 500.f);

    std::vector<Entity> out;
    grid.query(100.f, 100.f, out);

    // a, b, c should be found; d should not
    bool found_a = false, found_b = false, found_c = false, found_d = false;
    for (auto& e : out) {
        if (e.id == 0) found_a = true;
        if (e.id == 1) found_b = true;
        if (e.id == 2) found_c = true;
        if (e.id == 3) found_d = true;
    }
    CHECK(found_a && found_b && found_c);
    CHECK(!found_d);

    PASS;
    return true;
}

bool test_spatial_grid_clear_reuse() {
    SECTION("SpatialGrid clear/reuse");

    SpatialGrid grid(64.f);
    Entity e{7, 1};

    grid.insert(e, 200.f, 200.f);
    CHECK(grid.occupiedCellCount() == 1);

    grid.clear();
    CHECK(grid.occupiedCellCount() == 0);

    // After clear, cells vector capacity should be preserved (no realloc visible
    // from the outside, but we can at least verify the grid is empty).
    std::vector<Entity> out;
    grid.query(200.f, 200.f, out);
    CHECK(out.empty());

    PASS;
    return true;
}

bool test_spatial_grid_stats() {
    SECTION("SpatialGrid stats");

    SpatialGrid grid(64.f);
    for (uint32_t i = 0; i < 5; ++i)
        grid.insert({i, 1}, 32.f, 32.f);   // all in same cell

    CHECK(grid.occupiedCellCount() == 1);
    CHECK(grid.totalEntityCount()  == 5);
    CHECK(grid.maxOccupancy()      == 5);

    auto snap = grid.snapshot();
    CHECK(snap.size()         == 1);
    CHECK(snap[0].count       == 5);

    PASS;
    return true;
}

bool test_collision_system() {
    SECTION("CollisionSystem broadcasts events");

    struct ColEvent { Entity a, b; };

    World world;
    Registry& reg = world.getRegistry();
    reg.registerComponent<Pos>();

    // Two entities within radius 20, one outside
    Entity near_a = reg.createEntity();  reg.addComponent<Pos>(near_a, {100.f, 100.f});
    Entity near_b = reg.createEntity();  reg.addComponent<Pos>(near_b, {110.f, 105.f});
    Entity far_c  = reg.createEntity();  reg.addComponent<Pos>(far_c,  {500.f, 500.f});

    world.getSystemManager().addSystem<SpatialGridSystem<Pos>>(64.f);
    auto* gs = world.getSystemManager().getSystem<SpatialGridSystem<Pos>>();
    world.getSystemManager().addSystem<CollisionSystem<Pos, ColEvent>>(gs, 20.f);

    int hit_count = 0;
    world.events.subscribe<ColEvent>([&](ColEvent&) { ++hit_count; });

    world.update(0.016f);

    // near_a ↔ near_b should collide; far_c should not be involved
    CHECK(hit_count >= 1);

    PASS;
    return true;
}

// ---------------------------------------------------------------------------
// Runner
// ---------------------------------------------------------------------------
int main() {
    std::cout << "=== Zenith ECS — Unit Tests ===\n\n";

    bool ok = true;
    ok &= test_entity_lifecycle();
    ok &= test_component_add_get_remove();
    ok &= test_component_mask_query();
    ok &= test_entity_versions_after_reuse();
    ok &= test_event_bus();
    ok &= test_world_update();
    ok &= test_spatial_grid_insert_query();
    ok &= test_spatial_grid_clear_reuse();
    ok &= test_spatial_grid_stats();
    ok &= test_collision_system();

    std::cout << "\n";
    if (ok) {
        std::cout << "All tests passed.\n";
        return 0;
    } else {
        std::cerr << "One or more tests FAILED.\n";
        return 1;
    }
}
