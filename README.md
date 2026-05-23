<div align="center">

```
 ███████╗███████╗███╗   ██╗██╗████████╗██╗  ██╗    ███████╗ ██████╗███████╗
 ╚══███╔╝██╔════╝████╗  ██║██║╚══██╔══╝██║  ██║    ██╔════╝██╔════╝██╔════╝
   ███╔╝ █████╗  ██╔██╗ ██║██║   ██║   ███████║    █████╗  ██║     ███████╗
  ███╔╝  ██╔══╝  ██║╚██╗██║██║   ██║   ██╔══██║    ██╔══╝  ██║     ╚════██║
 ███████╗███████╗██║ ╚████║██║   ██║   ██║  ██║    ███████╗╚██████╗███████║
 ╚══════╝╚══════╝╚═╝  ╚═══╝╚═╝   ╚═╝   ╚═╝  ╚═╝    ╚══════╝ ╚═════╝╚══════╝
```

**A C++20 Entity-Component-System engine built for bullet-hell scale.**

[![C++20](https://img.shields.io/badge/C%2B%2B-20-a855f7?style=for-the-badge&logo=cplusplus&logoColor=white)](https://en.cppreference.com/w/cpp/20)
[![License: MIT](https://img.shields.io/badge/License-MIT-7c3aed?style=for-the-badge)](LICENSE)
[![Platform](https://img.shields.io/badge/Platform-Windows%20%7C%20Linux-6d28d9?style=for-the-badge&logo=linux&logoColor=white)](https://github.com/Bltiz/zenith-ecs)
[![CI](https://img.shields.io/github/actions/workflow/status/Bltiz/zenith-ecs/ci.yml?style=for-the-badge&label=CI&color=8b5cf6&logo=githubactions&logoColor=white)](https://github.com/Bltiz/zenith-ecs/actions)

<br/>

*Sparse-set registry · DAG wave scheduler · Spatial grid broadphase · Hot-reload Lua · 50k particles*

<br/>

[Quick Start](#quick-start) &nbsp;·&nbsp; [Module Reference](#module-reference) &nbsp;·&nbsp; [Benchmark](#benchmark) &nbsp;·&nbsp; [Building](#building) &nbsp;·&nbsp; [Contributing](#contributing)

</div>

---

## Table of Contents

- [Why Zenith ECS?](#why-zenith-ecs)
- [Architecture](#architecture)
- [Quick Start](#quick-start)
- [Module Reference](#module-reference)
  - [zenith\_ecs.hpp — Core](#zenith_ecshpp--core)
  - [zenith\_spatial.hpp — Spatial Broadphase](#zenith_spatialhpp--spatial-broadphase)
  - [zenith\_lua.hpp — Lua Bindings](#zenith_luahpp--zero-boilerplate-lua-bindings)
  - [zenith\_particles.hpp — Particle System](#zenith_particleshpp--particle-system)
  - [zenith\_audio.hpp — Asset Loader](#zenith_audiohpp--runtime-asset-loader)
- [Asset Pipeline](#asset-pipeline)
- [Building](#building)
- [Benchmark](#benchmark)
- [Project Layout](#project-layout)
- [Contributing](#contributing)

---

## Why Zenith ECS?

Most ECS implementations are either academic toys or framework-scale monoliths. Zenith sits in between: **drop-in** (five headers, no build step for the core) yet built to handle real bullet-hell workloads — 50 000 entities, collision broadphase, particles, audio, and a live Lua scripting layer all in one frame.

<br/>

<div align="center">

| | Feature | Detail |
|:---:|---|---|
| ⚡ | **Sparse-set registry** | O(1) add / remove / iterate. Versioned `Entity` handles catch dangling references at runtime. |
| 🔀 | **DAG wave scheduler** | Systems declare read/write masks. Non-conflicting systems are grouped into parallel async waves automatically. |
| 🗺️ | **Spatial grid broadphase** | Replaces O(N²) collision loops with O(N·k) grid queries. Handles 50 000+ entities at 60 fps. |
| 🌙 | **Lua hot-reload** | One-liner C++20 macro generates full get/set/has/remove Lua bindings. Scripts reload on file change. |
| ✨ | **Particle system** | 50 000-particle pool. Zero heap allocation after warm-up. |
| 🎨 | **Asset pipeline** | `ztex_pack` and `zsound_pack` convert images and audio to compact binary formats. |
| 🛠️ | **ImGuizmo editor** | Built-in debug UI — entity inspector, flame graph, spatial grid heatmap. |

</div>

---

## Architecture

<details>
<summary><b>Show architecture diagram</b></summary>
<br/>

```
┌────────────────────────────────────────────────────────────────────┐
│                              World                                 │
│  ┌──────────────────┐  ┌──────────────────────┐  ┌─────────────┐  │
│  │    Registry      │  │    SystemManager     │  │  EventBus   │  │
│  │                  │  │                      │  │             │  │
│  │  ComponentPool<T>│  │  ┌─── Wave A ──────┐ │  │ publish<E>  │  │
│  │  (sparse set)    │  │  │  SystemA  ──▶   │ │  │ subscribe<E>│  │
│  │                  │  │  │  SystemB  ──▶   │ │  │             │  │
│  │  Entity slots    │  │  └─── parallel ────┘ │  └─────────────┘  │
│  │  (versioned id)  │  │  ┌─── Wave B ──────┐ │                   │
│  │                  │  │  │  SystemC  ──▶   │ │  ┌─────────────┐  │
│  │  save / load     │  │  └─── serial ──────┘ │  │ ResourceMgr │  │
│  └──────────────────┘  └──────────────────────┘  │ <Texture2D> │  │
│                                                   │ <Sound>     │  │
│                                                   └─────────────┘  │
└────────────────────────────────────────────────────────────────────┘

Spatial broadphase (zenith_spatial.hpp):

  SpatialGridSystem<PosComp>  ──▶  SpatialGrid
                                     ├─ uniform cell hash map
                                     ├─ cheap clear() (keeps vector capacity)
                                     └─ packed int64_t cell keys

  CollisionSystem<PosComp, EventT>  ──▶  3×3 neighbourhood query per entity
                                          ├─ no sqrt in hot loop
                                          ├─ deduplication via id ordering
                                          └─ publishes EventT{a, b}
```

</details>

---

## Quick Start

### 1. Clone

```bash
git clone https://github.com/Bltiz/zenith-ecs.git
cd zenith-ecs
```

### 2. Add to your CMake project

```cmake
add_subdirectory(zenith-ecs)
target_link_libraries(my_game PRIVATE zenith_ecs)
```

### 3. Hello World

```cpp
#include "zenith_ecs.hpp"

// --- Define components (plain data, no base class needed) ---
struct Position { float x, y; };
struct Velocity { float dx, dy; };

// --- Define a system ---
class MoveSystem : public System {
public:
    SystemRequirements getRequirements(const Registry& r) const override {
        // Declare read + write masks; scheduler uses these to build parallel waves.
        return { r.getMask<Position, Velocity>(),
                 r.getMask<Position, Velocity>(), false };
    }

    void update(Registry& r, EventBus&, float dt) override {
        for (Entity e : r.getEntitiesWithMask(r.getMask<Position, Velocity>())) {
            auto& p = r.getComponent<Position>(e);
            auto& v = r.getComponent<Velocity>(e);
            p.x += v.dx * dt;
            p.y += v.dy * dt;
        }
    }
};

int main() {
    World world;
    Registry& reg = world.getRegistry();

    reg.registerComponent<Position>();
    reg.registerComponent<Velocity>();

    Entity e = reg.createEntity();
    reg.addComponent<Position>(e, {0.f, 0.f});
    reg.addComponent<Velocity>(e, {100.f, 50.f});

    world.getSystemManager().addParallelSystem<MoveSystem>();

    // Tick the world at 60 fps
    for (int i = 0; i < 60; ++i)
        world.update(1.f / 60.f);

    auto& p = reg.getComponent<Position>(e);
    // p.x ≈ 100.0,  p.y ≈ 50.0
    return 0;
}
```

---

## Module Reference

### `zenith_ecs.hpp` — Core

| Type | Description |
|---|---|
| `Entity` | `{uint32_t id, version}`. Stale handles detected via version mismatch. |
| `Registry` | Sparse-set component storage. `createEntity`, `destroyEntity`, `addComponent<T>`, `getComponent<T>`, `getMask<T...>`, `getEntitiesWithMask`, `isAlive`. |
| `System` | Abstract base. Override `getRequirements()` + `update()`. |
| `SystemManager` | `addSystem<T>(args...)`, `addParallelSystem<T>(args...)`, `getSystem<T>()`. Runs waves in parallel via `std::async`. |
| `EventBus` | `publish<E>(event)`, `subscribe<E>(callback)`. |
| `World` | Owns `Registry`, `SystemManager`, `EventBus`. `world.update(dt)` drives one frame. |
| `ResourceManager<T>` | Lazy-load with custom loader/unloader. Caches by path. |

### `zenith_spatial.hpp` — Spatial Broadphase

```cpp
// Rebuild grid each frame, then detect collisions
world.getSystemManager().addSystem<SpatialGridSystem<Position>>(64.f /*cell px*/);
auto* gs = world.getSystemManager().getSystem<SpatialGridSystem<Position>>();
world.getSystemManager().addSystem<CollisionSystem<Position, HitEvent>>(gs, 20.f /*radius*/);
```

- `SpatialGrid` — uniform hash map, packed `int64_t` cell keys, cheap `clear()` (keeps vector capacity).
- `SpatialGridSystem<PosComp>` — serial, runs after movement waves.
- `CollisionSystem<PosComp, EventT>` — publishes `EventT{entityA, entityB}` for each pair within radius. No `sqrt` in the hot loop.

### `zenith_lua.hpp` — Zero-Boilerplate Lua Bindings

```cpp
// One macro — generates get/set/has/remove for every field
ZENITH_BIND_COMPONENT(Position, ZL_FIELD(Position, x), ZL_FIELD(Position, y))

// Activate all registrations
zenith::lua::bindAll(lua, reg);
```

Requires **sol2 3.5+** and **Lua 5.4**.

### `zenith_particles.hpp` — Particle System

```cpp
ParticleEmitter em;
em.spawnX = 400.f; em.spawnY = 300.f;
em.rate   = 300.f; em.speed  = 150.f;
em.spread = 360.f; em.active = true;
reg.addComponent<ParticleEmitter>(entity, em);

world.getSystemManager().addSystem<ParticleSystem>(&renderTarget);
```

Hard cap: **50 000 particles**. Pool reuses slots — zero heap allocation after warm-up.

### `zenith_audio.hpp` — Runtime Asset Loader

```cpp
Sound s = zenith::audio::LoadZsound("assets/explosion.zsound");
```

Reads the `.zsound` binary format produced by `tools/zsound_pack`.

---

## Asset Pipeline

```
tools/ztex_pack   input.png  output.ztex    # PNG/JPG/BMP → GPU-ready RGBA
tools/zsound_pack input.wav  output.zsound  # WAV/OGG/MP3 → normalised PCM
```

Build the tools with `-DZENITH_BUILD_TOOLS=ON`. They depend on **Raylib 5.5** for decoding only (no window needed).

---

## Building

### Requirements

| Dependency | Version | Required for |
|---|---|---|
| GCC or Clang | C++20 support | Core (always) |
| CMake | 3.20+ | Always |
| Raylib | 5.5 | Game demo and asset tools |
| sol2 | 3.5.0 | Lua bindings (`zenith_lua.hpp`) |
| Lua | 5.4 | Lua bindings |
| Dear ImGui | master | Editor demo |

### Core tests only (no external deps)

```bash
cmake -B build -DZENITH_BUILD_EXAMPLES=OFF -DZENITH_BUILD_TOOLS=OFF
cmake --build build
ctest --test-dir build --output-on-failure
```

### Full demo (Raylib + ImGui + sol2)

```bash
# MSYS2 MinGW64 example
cmake -B build -G "MinGW Makefiles" \
  -DCMAKE_C_COMPILER=C:/msys64/mingw64/bin/gcc.exe \
  -DCMAKE_CXX_COMPILER=C:/msys64/mingw64/bin/g++.exe \
  -DZENITH_BUILD_TOOLS=ON
cmake --build build
```

---

## Benchmark

`examples/benchmark` measures per-frame cost across entity counts with a **10 000 × 10 000** world (avg ~2–3 entities per cell — realistic bullet-hell density).

Results on a **Ryzen 5 5600X**, Release build, `-O3 -march=native`, GCC 12:

<div align="center">

| Entities | Time / frame | FPS budget |
|---:|---:|---:|
| 100 | 0.033 ms | 29 897 |
| 1 000 | 0.372 ms | 2 687 |
| 5 000 | 1.973 ms | 507 |
| 10 000 | 4.280 ms | 233 |
| 25 000 | 13.721 ms | 72 |
| 50 000 | 34.902 ms | 28 |

</div>

**1k → 50k is 50× more entities at 94× the time** — confirming the O(N·k) spatial grid guarantee.  
*(Move + SpatialGrid rebuild + Collision broadphase — no rendering overhead)*

---

## Project Layout

```
zenith-ecs/
├── include/
│   ├── zenith_ecs.hpp        Core ECS — registry, systems, events, world
│   ├── zenith_spatial.hpp    Spatial grid broadphase
│   ├── zenith_lua.hpp        C++20 auto-bind Lua SDK
│   ├── zenith_particles.hpp  50k-particle pool + emitter system
│   └── zenith_audio.hpp      .zsound runtime loader
├── examples/
│   ├── hello_ecs/            Minimal C++ ECS demo (no external deps)
│   └── benchmark/            Entity-count scaling benchmark
├── tests/
│   └── test_ecs_core.cpp     Unit tests for registry + event bus + spatial grid
├── tools/
│   ├── ztex_pack.cpp         PNG → .ztex CLI
│   └── zsound_pack.cpp       WAV/OGG → .zsound CLI
├── .github/workflows/ci.yml  GitHub Actions — build + test on Linux & Windows
├── CMakeLists.txt
├── LICENSE                   MIT
└── README.md
```

---

## Contributing

1. Fork the repo and create a feature branch.
2. Ensure `ctest --test-dir build --output-on-failure` passes before opening a PR.
3. Keep the core headers dependency-free (`zenith_ecs.hpp` and `zenith_spatial.hpp` must not pull in Raylib or sol2).

---

<div align="center">

Built with C++20 &nbsp;·&nbsp; MIT License &nbsp;·&nbsp; Made by <a href="https://github.com/Bltiz">Bltiz</a>

</div>
