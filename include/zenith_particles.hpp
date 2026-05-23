#pragma once
// zenith_particles.hpp — High-performance 2D particle system
//
// Architecture:
//   • ParticleEmitter — a plain ECS component that describes an emitter.
//     Attach it to any entity alongside your Position component.
//     The emitter carries its own spawnX/spawnY; copy from Position each frame
//     via a TrackingSystem if you want it to follow an entity.
//
//   • ParticlePool — a packed, freelist-recycling particle buffer.
//     NOT backed by individual ECS entities (that path is too slow at 50k).
//     Uses a SoA-inspired layout stored in a single std::vector for cache warmth.
//
//   • ParticleSystem — extends System; reads ParticleEmitter components,
//     emits into the pool, updates the pool and renders into the viewport.
//     mainThreadOnly = true (calls Raylib draw commands).
//
// Usage:
//   reg.registerComponent<ParticleEmitter>();
//   world.getSystemManager().addSystem<ParticleSystem>(&gameViewport);
//
//   Entity emitter = reg.createEntity();
//   ParticleEmitter em;
//   em.spawnX = 400.f; em.spawnY = 300.f; em.rate = 500.f;
//   reg.addComponent<ParticleEmitter>(emitter, em);

#ifndef ZENITH_PARTICLES_HPP
#define ZENITH_PARTICLES_HPP

#include "zenith_ecs.hpp"
#define WIN32_LEAN_AND_MEAN
#include <raylib.h>
#include <random>
#include <vector>
#include <cmath>
#include <fstream>

// ---------------------------------------------------------------------------
// ParticleEmitter — ECS component
// ---------------------------------------------------------------------------
struct ParticleEmitter {
    float spawnX      = 400.f;  // world emit position X
    float spawnY      = 300.f;  // world emit position Y

    float rate        = 300.f;  // particles per second
    float speed       = 160.f;  // base px/s
    float spread      = 360.f;  // cone width in degrees (360 = omnidirectional)
    float direction   = 270.f;  // cone centre in degrees (0=+X, 90=+Y)

    float lifetime    = 1.8f;   // particle life in seconds
    float startSize   = 4.f;    // radius at birth

    Color startColor  = ORANGE;
    Color endColor    = {200, 0, 0, 0};  // target at death (alpha → 0)

    bool  active      = true;
    float spawnAccum  = 0.f;    // private: fractional spawn accumulator
};

// ---------------------------------------------------------------------------
// ParticlePool — packed buffer, 50k-particle capable
// ---------------------------------------------------------------------------
class ParticlePool {
public:
    static constexpr size_t MAX = 50000;

    struct Particle {
        float x, y;
        float vx, vy;
        float life;     // counts down to 0
        float maxLife;
        float startSize;
        // colour stored as float channels for cheap lerp
        float sr, sg, sb;       // start colour (0..1)
        float er, eg, eb, ea;   // end colour + alpha
        bool  alive = false;
    };

    void spawn(float x, float y, float vx, float vy,
               float life, float size, Color sc, Color ec)
    {
        Particle* slot = findFreeSlot();
        if (!slot) return;

        slot->x  = x;   slot->y  = y;
        slot->vx = vx;  slot->vy = vy;
        slot->life = slot->maxLife = life;
        slot->startSize = size;
        slot->sr = sc.r / 255.f;  slot->sg = sc.g / 255.f;  slot->sb = sc.b / 255.f;
        slot->er = ec.r / 255.f;  slot->eg = ec.g / 255.f;  slot->eb = ec.b / 255.f;
        slot->ea = ec.a / 255.f;
        slot->alive = true;
        ++active_;
    }

    void update(float dt) {
        active_ = 0;
        for (auto& p : pool_) {
            if (!p.alive) continue;
            p.life -= dt;
            if (p.life <= 0.f) { p.alive = false; freeHint_ = 0; continue; }
            p.x  += p.vx * dt;
            p.y  += p.vy * dt;
            p.vy += 45.f * dt;  // gentle gravity pull-down
            ++active_;
        }
    }

    // Draw all live particles into whatever framebuffer is currently bound.
    void render() const {
        for (auto const& p : pool_) {
            if (!p.alive) continue;
            float t    = p.life / p.maxLife;   // 1 → 0
            float invt = 1.f - t;
            Color c = {
                (uint8_t)std::min(255.f, (p.sr*t + p.er*invt) * 255.f),
                (uint8_t)std::min(255.f, (p.sg*t + p.eg*invt) * 255.f),
                (uint8_t)std::min(255.f, (p.sb*t + p.eb*invt) * 255.f),
                (uint8_t)std::min(255.f, (1.f   *t + p.ea*invt) * 255.f),
            };
            float sz = p.startSize * t;
            if (sz < 1.5f) DrawPixelV({p.x, p.y}, c);
            else           DrawCircleV({p.x, p.y}, sz, c);
        }
    }

    size_t activeCount() const { return active_; }
    size_t poolSize()    const { return pool_.size(); }

private:
    std::vector<Particle> pool_;
    size_t freeHint_ = 0;
    size_t active_   = 0;

    Particle* findFreeSlot() {
        const size_t n = pool_.size();
        // Scan from hint
        for (size_t i = 0; i < n; ++i) {
            size_t idx = (freeHint_ + i) % n;
            if (!pool_[idx].alive) {
                freeHint_ = (idx + 1) % std::max(n, (size_t)1);
                return &pool_[idx];
            }
        }
        // No free slot found — append if under MAX
        if (pool_.size() < MAX) {
            pool_.push_back({});
            freeHint_ = 0;
            return &pool_.back();
        }
        return nullptr;  // at hard cap
    }
};

// ---------------------------------------------------------------------------
// ParticleSystem — System subclass
// ---------------------------------------------------------------------------
class ParticleSystem : public System {
    ParticlePool     pool_;
    RenderTexture2D* vp_;
    std::mt19937     rng_{std::random_device{}()};

    static constexpr float kPI    = 3.14159265f;
    static constexpr float DEG2R  = kPI / 180.f;

public:
    explicit ParticleSystem(RenderTexture2D* vp = nullptr) : vp_(vp) {}

    SystemRequirements getRequirements(const Registry& reg) const override {
        // Reads emitter config, writes spawnAccum. Rendering → main thread.
        return { reg.getMask<ParticleEmitter>(), reg.getMask<ParticleEmitter>(), true };
    }

    void update(Registry& registry, EventBus&, float dt) override {
        // ---- Emit from all active emitters ----------------------------
        auto mask = registry.getMask<ParticleEmitter>();
        for (Entity e : registry.getEntitiesWithMask(mask)) {
            auto& em = registry.getComponent<ParticleEmitter>(e);
            if (!em.active) continue;

            em.spawnAccum += em.rate * dt;
            while (em.spawnAccum >= 1.f) {
                em.spawnAccum -= 1.f;

                std::uniform_real_distribution<float> angleDist(
                    em.direction - em.spread * .5f,
                    em.direction + em.spread * .5f);
                std::uniform_real_distribution<float> speedDist(em.speed * .7f, em.speed * 1.3f);

                float angle = angleDist(rng_) * DEG2R;
                float spd   = speedDist(rng_);
                pool_.spawn(em.spawnX, em.spawnY,
                            std::cos(angle) * spd,
                            std::sin(angle) * spd,
                            em.lifetime, em.startSize,
                            em.startColor, em.endColor);
            }
        }

        // ---- Update pool physics --------------------------------------
        pool_.update(dt);

        // ---- Render into viewport (on top of entities) ----------------
        if (vp_) BeginTextureMode(*vp_);
        pool_.render();
        if (vp_) EndTextureMode();
    }

    size_t activeParticles() const { return pool_.activeCount(); }
    size_t poolSize()        const { return pool_.poolSize(); }
};

// ---------------------------------------------------------------------------
// LoadZtex — load a .ztex file as a GPU Texture2D
// Requires an active OpenGL context (call after InitWindow).
// ---------------------------------------------------------------------------
inline Texture2D LoadZtex(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) { TraceLog(LOG_WARNING, "LoadZtex: cannot open %s", path.c_str()); return {}; }

    uint32_t magic, ver, w, h, ch;
    ifs.read(reinterpret_cast<char*>(&magic), 4);
    ifs.read(reinterpret_cast<char*>(&ver),   4);
    ifs.read(reinterpret_cast<char*>(&w),     4);
    ifs.read(reinterpret_cast<char*>(&h),     4);
    ifs.read(reinterpret_cast<char*>(&ch),    4);

    if (magic != 0x5A544558u) {
        TraceLog(LOG_WARNING, "LoadZtex: bad magic in %s", path.c_str());
        return {};
    }

    std::vector<uint8_t> px((size_t)w * h * ch);
    ifs.read(reinterpret_cast<char*>(px.data()), (std::streamsize)px.size());

    Image img = { px.data(), (int)w, (int)h, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
    return LoadTextureFromImage(img);
    // px goes out of scope here — data is already on GPU
}

#endif // ZENITH_PARTICLES_HPP
