// Proposed owner-side policy for issue 294. Host exercise only. No card symbols,
// storage layout, firmware binding or calls from the audio path.
#ifndef STOCK_SEQUENCE_EDIT_H
#define STOCK_SEQUENCE_EDIT_H

namespace stock_sequence {

enum Result { ok, queued, saving, unchanged, invalid, unavailable, wrong_screen,
              busy, stale, cancelled, no_history, failed, uncertain };
enum Action { apply, restore, keep };
enum Instrument { synth, drum };
enum Editor { finger, pattern };
struct Target { Instrument instrument; Editor editor; };
inline bool same(Target a, Target b) {
    return a.instrument == b.instrument && a.editor == b.editor;
}
enum { slots = 14, steps = 32, voices = 2, rows = 16, pads = 24 };

// A value snapshot. Slot, step and voice are implicit in the fixed arrays.
// A missing velocity column has zeroed scratch space, never an inferred default.
struct Finger {
    unsigned char length[slots], has_velocity;
    short note[slots][steps][voices];
    unsigned char velocity[slots][steps][voices];
};

struct Pattern {
    unsigned char version, start, length;
    unsigned char velocity[rows][pads];
};

inline bool valid(const Finger& f, bool replacement, Instrument instrument) {
    if (f.has_velocity > 1 || (replacement && !f.has_velocity)) return false;
    for (unsigned k = 0; k < slots; ++k) {
        if (!f.length[k] || f.length[k] > steps) return false;
        for (unsigned s = 0; s < steps; ++s) {
            for (unsigned v = 0; v < voices; ++v) {
                int n = f.note[k][s][v];
                unsigned vel = f.velocity[k][s][v];
                if (n < -1 || n > 127 || vel > 127 || (!f.has_velocity && vel)) return false;
                // The saved original can be wider than the drum hit subset.
                // Rests may carry nonzero velocities. Preserve them verbatim.
                if (replacement && n != -1 &&
                    ((instrument == drum && (n < 53 || n > 76)) || s >= f.length[k] || !vel))
                    return false;
            }
        }
    }
    return true;
}

inline bool valid(const Pattern& p, bool, Instrument) {
    if (p.version != 2 || p.start >= rows || !p.length || p.length > rows - p.start)
        return false;
    for (unsigned s = 0; s < rows; ++s)
        for (unsigned k = 0; k < pads; ++k)
            if (p.velocity[s][k] > 127) return false;
    return true;
}

// Compare fields, never compiler padding. Keep loop geometry and hidden rows.
inline bool same(const Finger& a, const Finger& b) {
    if (a.has_velocity != b.has_velocity) return false;
    for (unsigned k = 0; k < slots; ++k) {
        if (a.length[k] != b.length[k]) return false;
        for (unsigned s = 0; s < steps; ++s)
            for (unsigned v = 0; v < voices; ++v)
                if (a.note[k][s][v] != b.note[k][s][v] ||
                    a.velocity[k][s][v] != b.velocity[k][s][v]) return false;
    }
    return true;
}

inline bool matches(const Pattern& a, const Pattern& b, bool all) {
    if (a.version != b.version || a.start != b.start || a.length != b.length) return false;
    for (unsigned s = 0; s < rows; ++s)
        if (all || s < a.start || s >= a.start + a.length)
            for (unsigned k = 0; k < pads; ++k)
                if (a.velocity[s][k] != b.velocity[s][k]) return false;
    return true;
}
inline bool same(const Pattern& a, const Pattern& b) { return matches(a, b, true); }
inline bool permitted(const Pattern& a, const Pattern& b) { return matches(a, b, false); }
inline bool permitted(const Finger&, const Finger&) { return true; }

template<class T> struct Kind;
template<> struct Kind<Finger>  { static constexpr Editor value = finger; };
template<> struct Kind<Pattern> { static constexpr Editor value = pattern; };

struct Gate {
    Target visible;
    bool supported, opened, stock_screen;
    bool playing, recording, winding, moving, sequencing, held, editing, writing, disk;
    Result check(Target t) const {
        if (!supported) return unavailable;
        if (!opened || !stock_screen || !same(visible, t)) return wrong_screen;
        if (playing || recording || winding || moving || sequencing || held ||
            editing || writing || disk) return busy;
        return ok;
    }
};

// Revision changes on every stock edit. Context changes on a kit or screen
// transition, including leave-and-return. Epoch is fresh on every boot.
struct Token { Target target; unsigned epoch, context, revision, kit; };
inline bool same(Token a, Token b) {
    return same(a.target, b.target) && a.epoch == b.epoch &&
           a.context == b.context && a.revision == b.revision && a.kit == b.kit;
}
struct Ticket { Target target; unsigned epoch, serial; };
template<class T> struct Snapshot { Token token; T value; };

// Narrow pack-facing seam. The host adapter owns caller identity and supplies
// the callbacks. No stock pointers, paths, scheduler or editor state are public.
// These are proposal types, not new SDK symbols or an assigned binary layout.
template<class T> struct Port {
    void* context;
    Result (*read)(void*, Target, Snapshot<T>&);
    Result (*submit)(void*, Token, Action, Ticket&, const T*);
    Result (*status)(void*, Ticket);
};

// Called on a serialized owner, never on the audio/key path. No pack pointer
// survives begin(). The owner provides an authenticated, stable card identity.
// A single lane for each target lives for the entire epoch. Protect and release
// pertain only to the base's own original, never the unit's settings file.
template<class T> class Lane {
    unsigned card = 0, serial = 0;
    bool awaiting = false, blocked = false;
    unsigned last_card = 0;
    Ticket last_ticket = {};
    Result last_result = stale;
    Action action = apply;
    Token expected = {};
    T candidate = {};

    bool pending(Ticket t) const {
        return card && same(t.target, expected.target) &&
               t.epoch == expected.epoch && t.serial == serial;
    }
    Result finish(Result r) {
        last_card = card;
        last_ticket = {expected.target, expected.epoch, serial};
        last_result = r;
        if (r == uncertain) blocked = true;
        awaiting = false;
        card = 0;
        return r;
    }

    // A refused first swap must not silently authorize restoring an older
    // baseline after a hand edit. Only a provisional reservation may be retired.
    template<class Owner> Result reject(Owner& o, Result r) {
        if (action == apply && r != uncertain) o.abort_protection(card, expected);
        return finish(r);
    }

    template<class Owner> Result guard(const Owner& o, Target t) const {
        if (blocked) return unavailable;
        if ((t.instrument != synth && t.instrument != drum) || t.editor != Kind<T>::value)
            return invalid;
        // No editor read, including a token fetch, before the first-open gate.
        Result r = o.gate.check(t);
        if (r != ok) return r;
        if (!same(o.token().target, t)) return stale;
        if (!valid(o.live, false, t.instrument) || !valid(o.saved, false, t.instrument))
            return invalid;
        return same(o.live, o.saved) ? ok : busy;
    }

    template<class Owner> Result check(const Owner& o, Token token, Action op,
                                       const T* value) const {
        Result r = guard(o, token.target);
        if (r != ok) return r;
        if (!same(token, o.token())) return stale;
        if (op == apply) {
            if (!value) return invalid;
            if (same(o.live, *value)) return unchanged;
            if (!valid(*value, true, token.target.instrument) || !permitted(o.live, *value))
                return invalid;
        } else if ((op != restore && op != keep) || value) return invalid;
        if (op != keep && (token.revision == ~0u ||
            (op == apply && token.revision == ~0u - 1))) return unavailable;
        return ok;
    }

public:
    template<class Owner> Result read(const Owner& o, Target t, Snapshot<T>& out) const {
        if (card) return busy;
        Result r = guard(o, t);
        if (r == ok) { out.token = o.token(); out.value = o.live; }
        return r;
    }

    template<class Owner> Result begin(const Owner& o, unsigned caller, Token token,
                                      Action op, Ticket& ticket, const T* value = nullptr) {
        if (card) return busy;
        if (!caller) return invalid;
        Result r = check(o, token, op, value);
        if (r != ok) return r;
        if (serial == ~0u || (op == apply && serial == ~0u - 1)) return unavailable;
        if (value) candidate = *value;
        expected = token;
        action = op;
        card = caller;
        ticket = {token.target, token.epoch, ++serial};
        return queued;
    }

    Result status(unsigned caller, Ticket t) const {
        if (!caller) return stale;
        if (pending(t) && caller == card) return awaiting ? saving : queued;
        if (caller == last_card && same(t.target, last_ticket.target) &&
            t.epoch == last_ticket.epoch && t.serial == last_ticket.serial) return last_result;
        return stale;
    }

    Result cancel(unsigned caller, Ticket ticket) {
        if (!pending(ticket) || caller != card) return stale;
        if (awaiting) return busy;
        finish(cancelled);
        return ok;
    }

    // First turn. No swap before the first durable original. protect() must
    // reuse an existing valid original for this card and target, never replace
    // one. A later hand edit advances revision but keeps that original.
    template<class Owner> Result run(Owner& o, Ticket t) {
        if (!pending(t)) return stale;
        if (awaiting) return busy;
        Result r = check(o, expected, action, action == apply ? &candidate : nullptr);
        if (r != ok) return finish(r);
        if (action == apply) {
            r = o.protect(card, expected, o.live);
        } else {
            r = o.original(card, expected.target, candidate);
            if (r == ok && !valid(candidate, false, expected.target.instrument)) r = invalid;
        }
        if (r != ok) return finish(r);
        // Storage may have yielded. Recheck even for Keep and Restore.
        r = check(o, expected, action, action == apply ? &candidate : nullptr);
        if (r != ok) return reject(o, r);
        if (action == keep || (action == restore && same(o.live, candidate)))
            return finish(o.release(card, expected));
        // Owner checks again under exclusion, applies the whole validated value
        // and requests the unit's own save. A wakeup alone is never success.
        r = o.apply_and_notify(expected, candidate);
        if (r != saving) return reject(o, r == ok ? uncertain : r);
        awaiting = true;
        return saving;
    }

    // Later turns. No success until the owner confirms both copies. A missing
    // acknowledgement is an unknown outcome. Retain the original for recovery.
    template<class Owner> Result poll(Owner& o, Ticket t) {
        if (!pending(t) || !awaiting) return stale;
        Result r = o.confirm(expected, candidate);
        if (r == saving) return saving;
        if (r != ok) return reject(o, r);
        if (action == apply && o.accept_protection(card, expected) != ok)
            return finish(uncertain);
        if (action == restore && o.release_after_save(card, expected, candidate) != ok)
            return finish(uncertain);
        return finish(ok);
    }
};

} // namespace stock_sequence
#endif
