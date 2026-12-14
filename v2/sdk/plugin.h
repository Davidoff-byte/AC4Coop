#pragma once
// sdk::plugin: drop-in plugins. A plugin is one .cpp file written against the SDK; it registers itself, so adding one
// touches no other file (only the project's file list). Pure code (no engine, no threads); tests/test_plugin.cpp.
//
//   #include "sdk/sdk.h"
//   #include "sdk/plugin.h"
//   using namespace v2::sdk;
//   static void MyTick(void*, uint64_t nowUs) { ... }                // the game tick
//   AC4COOP_PLUGIN(my_plugin) { v2::tick::Register("my-plugin", 980, &MyTick); }   // core/tick.h
//
// The body of AC4COOP_PLUGIN runs once on the init thread, after the co-op modules registered theirs and before the tick
// starts (modules::Init calls InitAll), so it may call tick::Register / tick::RegisterOwnUpdate and read Cfg(). Plugins
// run in registration order, which across .cpp files is the link order: never depend on another plugin's init.
#include <cstdint>

namespace v2::sdk::plugin {

using InitFn = void (*)();

class Registry {
public:
    static constexpr int kMax = 64;
    bool Add(const char* name, InitFn fn) {            // false: full or a null entry (the plugin does not run)
        if (!name || !fn || n_ >= kMax) { ++refused_; return false; }
        e_[n_].name = name; e_[n_].fn = fn; ++n_;
        return true;
    }
    template <class Log> int InitAll(Log log) {        // runs each plugin once; returns how many ran
        int ran = 0;
        for (int i = 0; i < n_; ++i) {
            if (e_[i].done) continue;
            e_[i].done = true; log(e_[i].name); e_[i].fn(); ++ran;
        }
        return ran;
    }
    int Count() const { return n_; }
    int Refused() const { return refused_; }
    const char* Name(int i) const { return i >= 0 && i < n_ ? e_[i].name : nullptr; }

private:
    struct E { const char* name; InitFn fn; bool done; };
    E   e_[kMax] = {};
    int n_ = 0, refused_ = 0;
};

// The one registry (a function-local static: safe from any static initializer, in any .cpp, in any order).
inline Registry& Plugins() { static Registry r; return r; }

struct Registrar { Registrar(const char* name, InitFn fn) { Plugins().Add(name, fn); } };

void InitAll();   // modules::Init only: logs "[Plugin] <name>" and runs every registered plugin once

}  // namespace v2::sdk::plugin

#define AC4COOP_PLUGIN(id)                                                                         \
    static void ac4coop_plugin_##id();                                                             \
    static ::v2::sdk::plugin::Registrar ac4coop_plugin_reg_##id(#id, &ac4coop_plugin_##id);        \
    static void ac4coop_plugin_##id()
