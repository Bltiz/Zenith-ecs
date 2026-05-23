#ifndef ZENITH_ECS_HPP
#define ZENITH_ECS_HPP

#include <vector>
#include <bitset>
#include <unordered_map>
#include <memory>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <typeinfo>
#include <functional>
#include <future>
#include <chrono>
#include <thread>
#include <fstream>
#include <string>
#include <algorithm>
#include <filesystem>
#include <numeric>

// Max components supported for the bitset
const size_t MAX_COMPONENTS = 64;
using ComponentMask = std::bitset<MAX_COMPONENTS>;

// -----------------------------------------------------------------------
// Versioned Entity Handle
//   64-bit: upper 32 bits = slot ID, lower 32 bits = version counter.
//   When an entity is destroyed its slot version increments. Any code
//   still holding the old handle will fail the isAlive() check — zero
//   dangling-pointer / zombie-entity bugs.
// -----------------------------------------------------------------------
struct Entity {
    uint32_t id      = 0;
    uint32_t version = 0;
    bool operator==(const Entity& o) const noexcept { return id == o.id && version == o.version; }
    bool operator!=(const Entity& o) const noexcept { return !(*this == o); }
};

// Sentinel values
static constexpr Entity NULL_ENTITY = {0xFFFFFFFFu, 0u};
static constexpr Entity NO_PARENT   = {0xFFFFFFFFu, 0u}; // scene-graph: no parent

// Hash specialisation so Entity can be used as unordered_map key
namespace std {
    template<> struct hash<Entity> {
        size_t operator()(const Entity& e) const noexcept {
            return hash<uint64_t>{}(((uint64_t)e.id << 32) | e.version);
        }
    };
}

// -----------------------------------------------------------------------
// Scene-graph components (register these like any other component)
// -----------------------------------------------------------------------
struct Relationship {
    Entity              parent = NO_PARENT;
    std::vector<Entity> children;
};

struct LocalOffset { float x = 0.f, y = 0.f; };

// -----------------------------------------------------------------------
// Sparse-set ComponentPool — all pool ops use raw slot ID (uint32_t)
//   Version checking is the Registry's responsibility.
// -----------------------------------------------------------------------
class IComponentPool {
public:
    virtual ~IComponentPool() = default;
    virtual void remove(uint32_t id) = 0;
    virtual void clearAll()          = 0;
    // Binary snapshot — only trivially-copyable pools participate
    virtual bool   canSnapshot() const     = 0;
    virtual size_t typeHash()    const     = 0;
    virtual void   serialize  (std::ofstream&) const {}
    virtual void   deserialize(std::ifstream&)       {}
};

template<typename T>
class ComponentPool : public IComponentPool {
    static constexpr int32_t EMPTY = -1;
    std::vector<T>        dense_;
    std::vector<uint32_t> denseIds_;
    std::vector<int32_t>  sparse_;
public:
    void add(uint32_t id, T component) {
        if (id >= (uint32_t)sparse_.size()) sparse_.resize(id + 1, EMPTY);
        if (sparse_[id] != EMPTY) { dense_[sparse_[id]] = std::move(component); return; }
        sparse_[id] = (int32_t)dense_.size();
        dense_.push_back(std::move(component));
        denseIds_.push_back(id);
    }
    void remove(uint32_t id) override {
        if (id >= (uint32_t)sparse_.size() || sparse_[id] == EMPTY) return;
        int32_t idx      = sparse_[id];
        int32_t last_idx = (int32_t)dense_.size() - 1;
        if (idx != last_idx) {
            uint32_t last  = denseIds_.back();
            dense_[idx]    = std::move(dense_.back());
            denseIds_[idx] = last;
            sparse_[last]  = idx;
        }
        dense_.pop_back();
        denseIds_.pop_back();
        sparse_[id] = EMPTY;
    }
    bool has(uint32_t id) const {
        return id < (uint32_t)sparse_.size() && sparse_[id] != EMPTY;
    }
    T& get(uint32_t id) {
        assert(has(id) && "Entity slot has no component of this type");
        return dense_[sparse_[id]];
    }
    std::vector<T>&        getAll()      { return dense_; }
    std::vector<uint32_t>& getEntities() { return denseIds_; }

    void clearAll() override { dense_.clear(); denseIds_.clear(); sparse_.clear(); }

    bool   canSnapshot() const override { return std::is_trivially_copyable_v<T>; }
    size_t typeHash()    const override { return typeid(T).hash_code(); }

    void serialize(std::ofstream& ofs) const override {
        if constexpr (std::is_trivially_copyable_v<T>) {
            auto wblk = [&](const auto* p, size_t n, size_t esz) {
                ofs.write(reinterpret_cast<const char*>(&n),  sizeof(n));
                ofs.write(reinterpret_cast<const char*>(p),   n * esz);
            };
            wblk(dense_.data(),    dense_.size(),    sizeof(T));
            wblk(denseIds_.data(), denseIds_.size(), sizeof(uint32_t));
            wblk(sparse_.data(),   sparse_.size(),   sizeof(int32_t));
        }
    }
    void deserialize(std::ifstream& ifs) override {
        if constexpr (std::is_trivially_copyable_v<T>) {
            auto rblk = [&](auto& vec, size_t esz) {
                size_t n; ifs.read(reinterpret_cast<char*>(&n), sizeof(n));
                vec.resize(n);
                ifs.read(reinterpret_cast<char*>(vec.data()), n * esz);
            };
            rblk(dense_,    sizeof(T));
            rblk(denseIds_, sizeof(uint32_t));
            rblk(sparse_,   sizeof(int32_t));
        }
    }
};

class Registry {
    // --- slot bookkeeping -------------------------------------------
    uint32_t                     nextId_    = 0;
    std::vector<uint32_t>        versions_;   // versions_[id] = current version
    std::vector<uint32_t>        freeList_;   // recycled slot IDs

    // --- component storage ------------------------------------------
    size_t nextBitIndex = 0;
    std::unordered_map<uint32_t, ComponentMask>                  entityMasks;   // keyed by slot id
    std::unordered_map<size_t,   std::unique_ptr<IComponentPool>> componentPools;
    std::unordered_map<size_t,   size_t>                          componentBitIndex;

    template<typename T>
    size_t typeId() const { return typeid(T).hash_code(); }

    // Internal: validates handle and asserts if stale
    void assertAlive(Entity e) const {
        assert(e.id < versions_.size() && versions_[e.id] == e.version
               && "Stale entity handle — entity was already destroyed!");
    }

public:
    // ---- Lifetime management ----------------------------------------
    Entity createEntity() {
        uint32_t id;
        if (!freeList_.empty()) {
            id = freeList_.back();
            freeList_.pop_back();
        } else {
            id = nextId_++;
            versions_.push_back(0);
        }
        entityMasks[id] = ComponentMask{};
        return Entity{id, versions_[id]};
    }

    bool isAlive(Entity e) const {
        return e.id < versions_.size() && versions_[e.id] == e.version;
    }

    // Reconstruct a live handle from a raw slot ID (e.g. for debug UI / Lua).
    // Only valid while the slot is occupied.
    Entity entityFromId(uint32_t id) const {
        assert(id < versions_.size() && entityMasks.count(id) && "No alive entity with that ID");
        return Entity{id, versions_[id]};
    }

    void destroyEntity(Entity e) {
        assertAlive(e);
        for (auto& [tid, pool] : componentPools)
            pool->remove(e.id);
        entityMasks.erase(e.id);
        versions_[e.id]++;          // invalidate all existing handles
        freeList_.push_back(e.id);  // recycle the slot
    }

    // ---- Component registration -------------------------------------
    template<typename T>
    void registerComponent() {
        size_t id = typeId<T>();
        assert(componentPools.find(id) == componentPools.end() && "Component already registered");
        assert(nextBitIndex < MAX_COMPONENTS && "Exceeded MAX_COMPONENTS limit");
        componentBitIndex[id] = nextBitIndex++;
        componentPools[id]    = std::make_unique<ComponentPool<T>>();
    }

    template<typename T>
    ComponentMask getMask() const {
        size_t id = typeId<T>();
        assert(componentBitIndex.count(id) && "Component not registered");
        ComponentMask mask;
        mask.set(componentBitIndex.at(id));
        return mask;
    }
    template<typename T, typename U, typename... Rest>
    ComponentMask getMask() const { return getMask<T>() | getMask<U, Rest...>(); }

    // ---- Component access (version-checked) -------------------------
    template<typename T>
    void addComponent(Entity e, T component) {
        assertAlive(e);
        size_t id = typeId<T>();
        assert(componentPools.count(id) && "Component not registered");
        static_cast<ComponentPool<T>*>(componentPools[id].get())->add(e.id, std::move(component));
        entityMasks[e.id].set(componentBitIndex.at(id));
    }

    template<typename T>
    T& getComponent(Entity e) {
        assertAlive(e);
        size_t id = typeId<T>();
        assert(componentPools.count(id) && "Component not registered");
        return static_cast<ComponentPool<T>*>(componentPools[id].get())->get(e.id);
    }

    template<typename T>
    void removeComponent(Entity e) {
        assertAlive(e);
        size_t id = typeId<T>();
        assert(componentPools.count(id) && "Component not registered");
        static_cast<ComponentPool<T>*>(componentPools[id].get())->remove(e.id);
        if (componentBitIndex.count(id))
            entityMasks[e.id].reset(componentBitIndex.at(id));
    }

    bool hasComponents(Entity e, ComponentMask mask) const {
        if (!isAlive(e)) return false;
        auto it = entityMasks.find(e.id);
        return it != entityMasks.end() && (it->second & mask) == mask;
    }

    std::vector<Entity> getEntitiesWithMask(ComponentMask mask) const {
        std::vector<Entity> result;
        for (auto const& [id, entityMask] : entityMasks)
            if ((entityMask & mask) == mask)
                result.push_back(entityFromId(id));
        return result;
    }

    // Keyed by slot ID — useful for debug iteration where version is implicit
    const std::unordered_map<uint32_t, ComponentMask>& getEntityMasks() const {
        return entityMasks;
    }

    // ---- Scene-graph helpers ----------------------------------------
    void setParent(Entity child, Entity parent) {
        assertAlive(child); assertAlive(parent);
        auto& cr = getComponent<Relationship>(child);
        if (cr.parent != NO_PARENT && isAlive(cr.parent)) {
            auto& old = getComponent<Relationship>(cr.parent);
            old.children.erase(
                std::remove(old.children.begin(), old.children.end(), child),
                old.children.end());
        }
        cr.parent = parent;
        getComponent<Relationship>(parent).children.push_back(child);
    }

    // ---- Binary snapshot --------------------------------------------
    // Saves a compact binary image of all trivially-copyable component pools.
    // Non-trivial pools (e.g. Relationship with std::vector) are omitted.
    // Format:
    //   [ZECS magic u32][version u32][nextId_ u32]
    //   [versions  : u64 count + u32[]]
    //   [freeList  : u64 count + u32[]]
    //   [entityMasks: u64 count + {u32 id, u64 bits}[]]
    //   [pool count u64] + { [typeHash u64][dense][denseIds][sparse] } * N
    static constexpr uint32_t SNAPSHOT_MAGIC   = 0x5A454353u; // 'ZECS'
    static constexpr uint32_t SNAPSHOT_VERSION = 1u;

    void saveSnapshot(const std::string& filename) const {
        std::ofstream ofs(filename, std::ios::binary);
        if (!ofs) { std::cerr << "[Snapshot] Cannot open '" << filename << "' for write\n"; return; }

        auto w32 = [&](uint32_t v){ ofs.write(reinterpret_cast<const char*>(&v), 4); };
        auto wsz = [&](size_t   v){ ofs.write(reinterpret_cast<const char*>(&v), sizeof(v)); };

        w32(SNAPSHOT_MAGIC);
        w32(SNAPSHOT_VERSION);
        w32(nextId_);

        wsz(versions_.size());
        ofs.write(reinterpret_cast<const char*>(versions_.data()),
                  versions_.size() * sizeof(uint32_t));

        wsz(freeList_.size());
        ofs.write(reinterpret_cast<const char*>(freeList_.data()),
                  freeList_.size() * sizeof(uint32_t));

        wsz(entityMasks.size());
        for (auto const& [id, mask] : entityMasks) {
            uint64_t bits = mask.to_ullong();
            ofs.write(reinterpret_cast<const char*>(&id),   sizeof(id));
            ofs.write(reinterpret_cast<const char*>(&bits), sizeof(bits));
        }

        size_t poolCount = 0;
        for (auto const& [tid, pool] : componentPools)
            if (pool->canSnapshot()) ++poolCount;
        wsz(poolCount);
        for (auto const& [tid, pool] : componentPools) {
            if (!pool->canSnapshot()) continue;
            size_t th = pool->typeHash();
            ofs.write(reinterpret_cast<const char*>(&th), sizeof(th));
            pool->serialize(ofs);
        }
        std::cout << "[Snapshot] Saved '" << filename << "' ("
                  << poolCount << " pools, " << entityMasks.size() << " entities)\n";
    }

    void loadSnapshot(const std::string& filename) {
        std::ifstream ifs(filename, std::ios::binary);
        if (!ifs) { std::cerr << "[Snapshot] Cannot open '" << filename << "'\n"; return; }

        auto r32 = [&]() -> uint32_t {
            uint32_t v; ifs.read(reinterpret_cast<char*>(&v), 4); return v; };
        auto rsz = [&]() -> size_t {
            size_t v; ifs.read(reinterpret_cast<char*>(&v), sizeof(v)); return v; };

        if (r32() != SNAPSHOT_MAGIC)   { std::cerr << "[Snapshot] Bad magic\n";   return; }
        if (r32() != SNAPSHOT_VERSION) { std::cerr << "[Snapshot] Bad version\n"; return; }

        for (auto& [tid, pool] : componentPools) pool->clearAll();
        entityMasks.clear();
        freeList_.clear();

        nextId_ = r32();

        size_t sz = rsz();
        versions_.resize(sz);
        ifs.read(reinterpret_cast<char*>(versions_.data()), sz * sizeof(uint32_t));

        sz = rsz();
        freeList_.resize(sz);
        ifs.read(reinterpret_cast<char*>(freeList_.data()), sz * sizeof(uint32_t));

        sz = rsz();
        for (size_t i = 0; i < sz; ++i) {
            uint32_t id; uint64_t bits;
            ifs.read(reinterpret_cast<char*>(&id),   sizeof(id));
            ifs.read(reinterpret_cast<char*>(&bits), sizeof(bits));
            entityMasks[id] = ComponentMask(static_cast<unsigned long long>(bits));
        }

        size_t poolCount = rsz();
        for (size_t p = 0; p < poolCount; ++p) {
            size_t th = rsz();
            auto it = componentPools.find(th);
            if (it != componentPools.end()) it->second->deserialize(ifs);
        }
        std::cout << "[Snapshot] Loaded '" << filename << "'\n";
    }
};

// -----------------------------------------------------------------------
// EventBus — decoupled publish/subscribe for any event type
// -----------------------------------------------------------------------
class EventBus {
    using Callback = std::function<void(void*)>;
    std::unordered_map<size_t, std::vector<Callback>> subscribers;

public:
    template<typename T>
    void subscribe(std::function<void(T&)> callback) {
        subscribers[typeid(T).hash_code()].push_back([callback](void* data) {
            callback(*static_cast<T*>(data));
        });
    }

    template<typename T>
    void publish(T event) {
        size_t id = typeid(T).hash_code();
        if (subscribers.count(id)) {
            for (auto& cb : subscribers[id]) cb(&event);
        }
    }
};

// -----------------------------------------------------------------------
// Phase A — ResourceManager<T>
//   Central asset cache using shared_ptr — loads once, shares everywhere.
//   When the last holder releases the shared_ptr the custom Deleter fires.
// -----------------------------------------------------------------------
template<typename T>
class ResourceManager {
    using Loader  = std::function<T(const std::string&)>;
    using Deleter = std::function<void(T*)>;

    std::unordered_map<std::string, std::shared_ptr<T>> cache_;
    Loader  loader_;
    Deleter deleter_;
public:
    ResourceManager() = default;
    ResourceManager(Loader loader, Deleter deleter = nullptr)
        : loader_(std::move(loader)), deleter_(std::move(deleter)) {}

    std::shared_ptr<T> load(const std::string& path) {
        auto it = cache_.find(path);
        if (it != cache_.end()) return it->second;
        T* ptr = new T(loader_(path));
        std::shared_ptr<T> sp = deleter_
            ? std::shared_ptr<T>(ptr, deleter_)
            : std::shared_ptr<T>(ptr);
        return cache_[path] = sp;
    }

    bool   isLoaded(const std::string& p) const { return cache_.count(p) > 0; }
    void   unload  (const std::string& p)       { cache_.erase(p); }
    void   clear   ()                           { cache_.clear(); }
    size_t count   () const                     { return cache_.size(); }

    const std::unordered_map<std::string, std::shared_ptr<T>>& getAll() const { return cache_; }
};

// -----------------------------------------------------------------------
// System dependency contract
// -----------------------------------------------------------------------
struct SystemRequirements {
    ComponentMask reads;                // components read (shared access OK)
    ComponentMask writes;               // components written (exclusive access needed)
    bool          mainThreadOnly = true; // true → never launched in async
};

// -----------------------------------------------------------------------
// System base — override update() and optionally getRequirements()
// -----------------------------------------------------------------------
class System {
public:
    virtual ~System() = default;
    virtual void update(Registry& registry, EventBus& events, float dt) = 0;

    // Declare component read/write masks so the scheduler can auto-parallelize.
    // Default: no declared deps + mainThreadOnly → always runs serially on
    // the calling thread (safe default for OpenGL systems, etc.).
    virtual SystemRequirements getRequirements(const Registry&) const {
        return SystemRequirements{};
    }
};

// -----------------------------------------------------------------------
// DAG-aware SystemManager
//   Systems declare reads/writes via getRequirements().
//   Each frame the scheduler greedily groups consecutive conflict-free
//   non-main-thread systems into parallel waves, then executes them with
//   std::async.  Main-thread systems always run serially in order.
//
//   Two systems conflict if:
//     A.writes ∩ B.writes ≠ ∅   (write–write)
//     A.writes ∩ B.reads  ≠ ∅   (write–read / RAW)
//     A.reads  ∩ B.writes ≠ ∅   (read–write / WAR)
// -----------------------------------------------------------------------
// -----------------------------------------------------------------------
// SystemStats — 60-frame rolling telemetry for one system
// -----------------------------------------------------------------------
struct SystemStats {
    static constexpr int WINDOW = 60;
    std::string name;
    float lastMs = 0.f;
    float avgMs  = 0.f;
    float peakMs = 0.f;
    float history[WINDOW] = {};  // ring buffer
    int   head   = 0;            // next write position
    int   filled = 0;            // valid entries: 0 → WINDOW

    void record(float ms) {
        lastMs = ms;
        if (ms > peakMs) peakMs = ms;
        history[head] = ms;
        if (++head >= WINDOW) head = 0;
        if (filled < WINDOW) ++filled;
        // average over the most-recent 'filled' samples
        float sum = 0.f;
        int   start = (head - filled + WINDOW * 2) % WINDOW;
        for (int k = 0; k < filled; ++k)
            sum += history[(start + k) % WINDOW];
        avgMs = sum / float(filled);
    }
};

struct SystemEntry {
    std::unique_ptr<System> system;
    SystemStats             stats;
};

class SystemManager {
    std::vector<SystemEntry> systems_;
public:
    template<typename T, typename... Args>
    void addSystem(Args&&... args) {
        SystemEntry e;
        e.system     = std::make_unique<T>(std::forward<Args>(args)...);
        e.stats.name = typeid(T).name();
        systems_.push_back(std::move(e));
    }

    template<typename T, typename... Args>
    void addParallelSystem(Args&&... args) { addSystem<T>(std::forward<Args>(args)...); }

    // Returns a pointer to the first system of type T, or nullptr if not found.
    // Uses dynamic_cast — safe at runtime, O(n) over registered systems.
    template<typename T>
    T* getSystem() {
        for (auto& e : systems_)
            if (auto* p = dynamic_cast<T*>(e.system.get())) return p;
        return nullptr;
    }

    // Returns a snapshot of per-system telemetry for the flame graph UI.
    std::vector<SystemStats> getSystemStats() const {
        std::vector<SystemStats> out;
        out.reserve(systems_.size());
        for (auto& e : systems_) out.push_back(e.stats);
        return out;
    }

    void update(Registry& registry, EventBus& events, float dt) {
        using Clock = std::chrono::high_resolution_clock;
        size_t i = 0;

        while (i < systems_.size()) {
            auto reqs = systems_[i].system->getRequirements(registry);

            // ── Serial / main-thread path ──────────────────────────────
            if (reqs.mainThreadOnly) {
                auto t0 = Clock::now();
                systems_[i].system->update(registry, events, dt);
                systems_[i].stats.record(
                    std::chrono::duration<float, std::milli>(Clock::now() - t0).count());
                ++i;
                continue;
            }

            // ── Build maximal conflict-free parallel wave ───────────────
            std::vector<size_t> wave = {i};
            ComponentMask cumReads  = reqs.reads;
            ComponentMask cumWrites = reqs.writes;

            for (size_t j = i + 1; j < systems_.size(); ++j) {
                auto jr = systems_[j].system->getRequirements(registry);
                if (jr.mainThreadOnly) break;
                bool conflict = (jr.writes & cumWrites).any()
                             || (jr.writes & cumReads ).any()
                             || (jr.reads  & cumWrites).any();
                if (conflict) break;
                wave.push_back(j);
                cumReads  |= jr.reads;
                cumWrites |= jr.writes;
            }

            // ── Dispatch wave ───────────────────────────────────────────
            if (wave.size() == 1) {
                auto t0 = Clock::now();
                systems_[i].system->update(registry, events, dt);
                systems_[i].stats.record(
                    std::chrono::duration<float, std::milli>(Clock::now() - t0).count());
            } else {
                std::vector<std::future<void>> futures;
                futures.reserve(wave.size());
                for (size_t wi : wave) {
                    auto& entry = systems_[wi];
                    futures.push_back(std::async(std::launch::async,
                        [&entry, &registry, &events, dt]() {
                            auto t0 = Clock::now();
                            entry.system->update(registry, events, dt);
                            entry.stats.record(
                                std::chrono::duration<float, std::milli>(
                                    Clock::now() - t0).count());
                        }));
                }
                for (auto& f : futures) f.get(); // barrier
            }

            i += wave.size();
        }
    }
};

// -----------------------------------------------------------------------
// World — single entry point; owns Registry, SystemManager, EventBus
// -----------------------------------------------------------------------
class World {
    Registry      registry;
    SystemManager systemManager;
public:
    EventBus events; // public — subscribe from anywhere

    Registry&      getRegistry()      { return registry; }
    SystemManager& getSystemManager() { return systemManager; }

    void update(float dt) {
        systemManager.update(registry, events, dt);
    }

    void saveState(const std::string& filename) {
        // Serialization is type-aware — call WorldSerializer::save() from user code.
        std::cout << "[World] saveState(\"" << filename << "\") — use WorldSerializer for full save.\n";
    }
};

#endif