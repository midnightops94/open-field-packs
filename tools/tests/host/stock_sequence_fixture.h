// Test owner only. Coherent copies and notifications supplied by a synthetic
// in-process editor. Only the mock saver writes its private disposable record.
#ifndef STOCK_SEQUENCE_FIXTURE_H
#define STOCK_SEQUENCE_FIXTURE_H
#include "stock_sequence_edit.h"
#include "stock_sequence_store.h"
#include <filesystem>
#include <cstdlib>

namespace proof {
using namespace stock_sequence;
#define REQUIRE(x) do { if (!(x)) { std::fprintf(stderr, "check failed, line %d: %s\n", __LINE__, #x); std::abort(); } } while (0)

struct Temp {
    std::string path = (std::filesystem::temp_directory_path() / "stock-sequence-XXXXXX").string();
    Temp() { REQUIRE(::mkdtemp(path.data())); }
    ~Temp() { std::filesystem::remove_all(path); }
};
struct Settings {
    unsigned kit, sounds[2], tape, transport, swing, mode, another_sequence, other;
    Pattern grid[2];
    Finger bank[2];
};
inline Settings fixture() {
    Settings s = {};
    s.kit = 9; s.sounds[0] = 63; s.sounds[1] = 14; s.tape = 7;
    s.swing = 55; s.mode = 2; s.another_sequence = 83; s.other = 1234;
    for (unsigned h = 0; h < 2; ++h) {
        auto& f = s.bank[h];
        for (unsigned k = 0; k < slots; ++k) {
            f.length[k] = 16;
            for (auto& step : f.note[k]) for (auto& n : step) n = -1;
        }
        f.note[0][0][0] = h ? 53 : 41;
        s.grid[h].version = 2; s.grid[h].start = 4; s.grid[h].length = 8;
        s.grid[h].velocity[1][5] = 84;
        s.grid[h].velocity[14][9] = 76;
        s.grid[h].velocity[4][7] = 43 + h;
    }
    return s;
}
template<class T> T& field(Settings&, Instrument);
template<> inline Finger& field<Finger>(Settings& s, Instrument i) { return s.bank[i]; }
template<> inline Pattern& field<Pattern>(Settings& s, Instrument i) { return s.grid[i]; }
inline bool same_settings(const Settings& a, const Settings& b) {
    return a.kit == b.kit && a.sounds[0] == b.sounds[0] && a.sounds[1] == b.sounds[1] &&
        a.tape == b.tape && a.transport == b.transport && a.swing == b.swing &&
        a.mode == b.mode && a.another_sequence == b.another_sequence && a.other == b.other &&
        same(a.grid[0], b.grid[0]) && same(a.grid[1], b.grid[1]) &&
        same(a.bank[0], b.bank[0]) && same(a.bank[1], b.bank[1]);
}
// Only the synthetic saver can attest that a particular queued swap landed.
// Model its per-target receipt outside the settings, in the same atomic commit.
// Hand edits never issue a receipt. No such stock facility is assumed.
struct Record { Settings settings; unsigned receipt[2][2]; };
inline Record read_record(Store& store) {
    Record r = {};
    REQUIRE(store.read("mock", &r, sizeof r) == Store::ok);
    return r;
}
inline Settings load(Store& store) { return read_record(store).settings; }
inline void hand_save(Store& store, const Settings& s) {
    auto r = read_record(store);
    r.settings = s;
    REQUIRE(store.replace("mock", &r, sizeof r) == Store::ok);
}
inline void seed(Store& store, const Settings& s) {
    Record r = {s, {}};
    REQUIRE(store.create("mock", &r, sizeof r) == Store::ok);
}
inline const char* key(Target t) {
    if (t.instrument == drum) return t.editor == finger ? "dF" : "dP";
    return t.editor == finger ? "sF" : "sP";
}

template<class T> struct Owner {
    struct Original { unsigned card, kit, provisional, before; T value; };
    Store& store;
    Gate gate = {};
    Token stamp;
    unsigned kit = 0, wakes = 0;
    mutable unsigned token_reads = 0;
    bool reject = false, miss_reply = false, fail_before_save = false, defer = false;
    T live = {}, saved = {};
    Owner(Store& s, Target t, unsigned epoch) : store(s), stamp{t, epoch, 1, 0, 0} {
        gate.supported = true;
    }
    void show() {
        gate.visible = stamp.target;
        gate.stock_screen = gate.opened = true;
        REQUIRE(gate.check(stamp.target) == ok);
        auto s = load(store);
        stamp.kit = kit = s.kit;
        saved = live = field<T>(s, stamp.target.instrument);
        ++stamp.context;
    }
    Token token() const { ++token_reads; return stamp; }

    Result original(unsigned card, Target t, T& out) {
        Original x = {};
        auto state = store.read(key(t), &x, sizeof x);
        if (state == Store::absent) return no_history;
        if (state != Store::ok) return uncertain;
        if (x.card != card || x.kit != kit || !same(t, stamp.target)) return stale;
        if (x.provisional > 1 || !valid(x.value, false, t.instrument)) return invalid;
        if (x.provisional) {
            if (gate.check(t) != ok) return busy;
            Record r = {};
            if (store.read("mock", &r, sizeof r) != Store::ok) return uncertain;
            if (r.settings.kit != kit || !same(saved, field<T>(r.settings, t.instrument)) ||
                !same(live, saved)) return stale;
            const unsigned now = r.receipt[t.instrument][t.editor];
            if (now == x.before) {
                // Disk mode may have prevented retiring a refused reservation.
                // Never restore that snapshot over a subsequent manual edit.
                if (!same(live, x.value))
                    return store.erase(key(t)) == Store::ok ? no_history : uncertain;
            } else if (x.before == ~0u || now != x.before + 1 ||
                       accept_protection(card, stamp) != ok) return uncertain;
        }
        out = x.value;
        return ok;
    }
    Result protect(unsigned card, Token token, const T& before) {
        auto record = read_record(store);
        unsigned prior = record.receipt[token.target.instrument][token.target.editor];
        if (prior >= ~0u - 1) return unavailable; // reserve a final Restore
        T old = {};
        Result r = original(card, token.target, old);
        if (r == ok) return ok;
        if (r != no_history) return r;
        Original x = {card, kit, 1, prior, before};
        auto state = store.create(key(token.target), &x, sizeof x);
        if (state != Store::ok) return state == Store::failed ? failed : uncertain;
        if (gate.check(token.target) != ok) return busy;
        return original(card, token.target, old) == ok && same(before, old) ? ok : uncertain;
    }
    void abort_protection(unsigned card, Token expected) {
        if (gate.check(expected.target) != ok || !same(stamp, expected)) return;
        Original x = {};
        if (store.read(key(expected.target), &x, sizeof x) == Store::ok && x.provisional == 1 &&
            x.card == card && x.kit == kit && same(x.value, live) && same(live, saved))
            store.erase(key(expected.target));
    }
    Result accept_protection(unsigned card, Token expected) {
        Original x = {};
        if (gate.disk || store.read(key(expected.target), &x, sizeof x) != Store::ok ||
            x.card != card || x.kit != kit || x.provisional > 1) return uncertain;
        if (!x.provisional) return ok;
        x.provisional = 0; // atomic metadata transition, same original value
        return store.replace(key(expected.target), &x, sizeof x) == Store::ok ? ok : uncertain;
    }
    Result release(unsigned card, Token expected) {
        if (!same(expected, stamp) || gate.check(stamp.target) != ok) return stale;
        T old = {};
        Result r = original(card, stamp.target, old);
        if (r != ok) return r;
        auto s = load(store);
        if (s.kit != kit || !same(live, saved) || !same(saved, field<T>(s, stamp.target.instrument))) return stale;
        return store.erase(key(stamp.target)) == Store::ok ? ok : uncertain;
    }
    Result apply_and_notify(Token expected, const T& value) {
        Result r = gate.check(expected.target);
        if (r != ok) return r;
        auto record = read_record(store);
        auto& s = record.settings;
        if (!same(expected, stamp) || !same(live, saved) || s.kit != kit ||
            !same(saved, field<T>(s, stamp.target.instrument))) return stale;
        auto count = record.receipt[stamp.target.instrument][stamp.target.editor];
        if (count == ~0u) return unavailable;
        if (reject) return failed;
        live = value;
        gate.writing = true;
        ++wakes;
        return saving;
    }
    Result confirm(Token expected, const T& value) {
        if (defer) return saving;
        if (!gate.writing || !same(expected, stamp) || !same(live, value)) return uncertain;
        if (fail_before_save) { live = saved; gate.writing = false; return failed; }
        auto record = read_record(store);
        auto& s = record.settings;
        auto& dest = field<T>(s, stamp.target.instrument);
        if (!same(saved, dest) || gate.disk || s.kit != kit) return uncertain;
        dest = live;
        auto& count = record.receipt[stamp.target.instrument][stamp.target.editor];
        if (count == ~0u) return uncertain;
        ++count;
        if (store.replace("mock", &record, sizeof record) != Store::ok || miss_reply) return uncertain;
        auto checked = read_record(store);
        if (!same_settings(checked.settings, s) ||
            checked.receipt[stamp.target.instrument][stamp.target.editor] != count) return uncertain;
        saved = live;
        gate.writing = false;
        ++stamp.revision;
        return ok;
    }
    Result release_after_save(unsigned caller, Token expected, const T& value) {
        ++expected.revision;
        return same(value, saved) ? release(caller, expected) : uncertain;
    }
    void manual_edit(const T& value) {
        REQUIRE(gate.check(stamp.target) == ok);
        auto s = load(store);
        field<T>(s, stamp.target.instrument) = value;
        hand_save(store, s);
        live = saved = value;
        ++stamp.revision;
    }
};
} // namespace proof
#endif
