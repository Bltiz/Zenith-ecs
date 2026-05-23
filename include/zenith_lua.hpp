#pragma once
// zenith_lua.hpp — Zero-boilerplate C++20 Lua component SDK
//
// --- Quick start -------------------------------------------------------
//
//   // 1. After your component definition, declare its Lua binding once:
//   ZENITH_BIND_COMPONENT(Position,
//       ZL_FIELD(Position, x),
//       ZL_FIELD(Position, y))
//
//   // 2. In bindLua() or wherever you initialise sol2, just call:
//   zenith::lua::bindAll(lua, reg);
//
//   // That's it. The following Lua functions are now live:
//   //   getPosition_x(id)  setPosition_x(id, v)
//   //   getPosition_y(id)  setPosition_y(id, v)
//   //   hasPosition(id)    removePosition(id)
//
// --- Developer-experience notes ----------------------------------------
//
//   ZENITH_LUA_EXPORT is a purely decorative annotation — place it on
//   any field or method to signal "this is part of the scripting API".
//   It generates no code; the real registration is ZENITH_BIND_COMPONENT.
//
//   std::source_location (C++20) is used internally so every binding
//   error prints the exact file + line where ZENITH_BIND_COMPONENT was
//   written, not some deep template stack.
//
//   The low-level bind<C>() function is kept for backward compatibility.

#ifndef ZENITH_LUA_HPP
#define ZENITH_LUA_HPP

#include <sol/sol.hpp>
#include <source_location>     // C++20
#include <string>
#include <vector>
#include <functional>
#include <tuple>
#include <cstdio>
#include "zenith_ecs.hpp"

// ---- Public macros ----------------------------------------------------

// Decorative annotation — marks a field/method as part of the Lua API.
// No code is generated; it is purely documentary (and tooling-friendly).
#define ZENITH_LUA_EXPORT   /* [[zenith::lua_export]] */

// Constructs a FieldDesc from a member, deducing the field type.
#define ZL_FIELD(Comp, field_name) \
    ::zenith::lua::FieldDesc<Comp, decltype(Comp::field_name)>{ \
        #field_name, &Comp::field_name }

// Registers a component's fields for Lua auto-binding.
// Place this at file scope, outside any class/function, after the
// component struct is defined.  Call zenith::lua::bindAll() once at
// startup and every registered component becomes scriptable.
//
// Example:
//   ZENITH_BIND_COMPONENT(Position, ZL_FIELD(Position, x), ZL_FIELD(Position, y))
#define ZENITH_BIND_COMPONENT(Comp, ...) \
    namespace {                          \
        inline const auto _zl_ab_##Comp = \
            ::zenith::lua::AutoBind(     \
                ::zenith::lua::detail::Tag<Comp>{}, \
                ::std::source_location::current(),  \
                __VA_ARGS__);            \
    }

// -----------------------------------------------------------------------
namespace zenith::lua {

// ---- FieldDesc ---------------------------------------------------------
// Pairs a Lua-visible name with a member pointer.
template<typename C, typename F>
struct FieldDesc {
    const char* name;
    F C::*      ptr;
};

// -----------------------------------------------------------------------
namespace detail {

    // Tag type used by AutoBind to carry the component type through CTAD.
    template<typename C> struct Tag {};

    // Global deferred-binding registry.
    // Stores one lambda per ZENITH_BIND_COMPONENT call; bindAll drains it.
    struct AutoBindRegistry {
        using BindFn = std::function<void(sol::state&, Registry&)>;

        static std::vector<BindFn>& pending() {
            static std::vector<BindFn> v;
            return v;
        }
        static void push(BindFn fn) { pending().push_back(std::move(fn)); }

        static void bindAll(sol::state& lua, Registry& reg) {
            for (auto& fn : pending()) fn(lua, reg);
        }
    };

    // Emit a warning with source location if something goes wrong.
    inline void warn(const char* msg,
                     const std::source_location& loc = std::source_location::current()) {
        std::fprintf(stderr, "[zenith::lua] WARNING at %s:%u — %s\n",
                     loc.file_name(), loc.line(), msg);
    }

    // Bind a single field: get<Comp>_<field>  +  set<Comp>_<field>.
    template<typename C, typename F>
    void bindField(sol::state& lua, Registry& reg,
                   const std::string& compName,
                   FieldDesc<C, F>    fd,
                   const std::source_location& loc)
    {
        const std::string base = compName + "_" + fd.name;

        lua.set_function("get" + base,
            [&reg, mp = fd.ptr, base, loc](uint32_t id) -> F {
                if (!reg.isAlive(reg.entityFromId(id)))
                    warn(("get" + base + ": stale entity id").c_str(), loc);
                return reg.getComponent<C>(reg.entityFromId(id)).*mp;
            });

        lua.set_function("set" + base,
            [&reg, mp = fd.ptr, base, loc](uint32_t id, F val) {
                if (!reg.isAlive(reg.entityFromId(id)))
                    warn(("set" + base + ": stale entity id").c_str(), loc);
                reg.getComponent<C>(reg.entityFromId(id)).*mp = val;
            });
    }

    // Variadic fold over FieldDesc pack (C++17 fold via init-list trick).
    template<typename C, typename... Fields>
    void bindFields(sol::state& lua, Registry& reg,
                    const std::string& compName,
                    const std::source_location& loc,
                    Fields... fds)
    {
        (void)std::initializer_list<int>{
            (bindField<C>(lua, reg, compName, fds, loc), 0)...
        };
    }

} // namespace detail

// ---- AutoBind ----------------------------------------------------------
// Constructed by ZENITH_BIND_COMPONENT at static-init time.
// Captures everything by value in a closure; bindAll() activates them.
template<typename C, typename... Fields>
struct AutoBind {
    AutoBind(detail::Tag<C>,
             std::source_location loc,
             Fields... fields)
    {
        // Capture fields by value in a tuple so they outlive this ctor.
        auto tup = std::make_tuple(fields...);
        detail::AutoBindRegistry::push(
            [tup = std::move(tup), loc](sol::state& lua, Registry& reg) mutable {
                const std::string name = []() -> std::string {
                    // Derive name from typeid — strip namespace prefixes.
                    std::string t = typeid(C).name();
                    auto colon = t.rfind(':');
                    return colon != std::string::npos ? t.substr(colon + 1) : t;
                }();

                // has<Comp>(id) → bool
                lua.set_function("has" + name, [&reg](uint32_t id) -> bool {
                    return reg.hasComponents(reg.entityFromId(id),
                                             reg.getMask<C>());
                });
                // remove<Comp>(id)
                lua.set_function("remove" + name, [&reg](uint32_t id) {
                    reg.removeComponent<C>(reg.entityFromId(id));
                });
                // Per-field get/set
                std::apply([&lua, &reg, &name, &loc](auto&... fds) {
                    detail::bindFields<C>(lua, reg, name, loc, fds...);
                }, tup);
            });
    }
};

// CTAD guide — lets the compiler deduce C and Fields... from the ctor args.
template<typename C, typename... Fields>
AutoBind(detail::Tag<C>, std::source_location, Fields...) -> AutoBind<C, Fields...>;

// ---- bindAll -----------------------------------------------------------
// Call once after InitWindow+sol2 setup to activate all ZENITH_BIND_COMPONENT
// registrations.  Safe to call multiple times (idempotent after first call).
inline void bindAll(sol::state& lua, Registry& reg) {
    detail::AutoBindRegistry::bindAll(lua, reg);
}

// ---- bind<C>() ---------------------------------------------------------
// Low-level explicit API — kept for backward compatibility and for cases
// where you don't want static-init auto-registration.
template<typename C, typename... Fields>
void bind(sol::state& lua, Registry& reg,
          const char* compName, Fields... fields,
          std::source_location loc = std::source_location::current())
{
    const std::string name(compName);
    lua.set_function("has" + name, [&reg](uint32_t id) -> bool {
        return reg.hasComponents(reg.entityFromId(id), reg.getMask<C>());
    });
    lua.set_function("remove" + name, [&reg](uint32_t id) {
        reg.removeComponent<C>(reg.entityFromId(id));
    });
    detail::bindFields<C>(lua, reg, name, loc, fields...);
}

} // namespace zenith::lua

#endif // ZENITH_LUA_HPP
