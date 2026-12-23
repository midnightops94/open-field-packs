#include "stock_sequence_fixture.h"
#include <sys/wait.h>
using namespace stock_sequence;
using namespace proof;

static void change(Pattern& p, unsigned n, Instrument) { p.velocity[p.start][23] = n; }
static void change(Finger& f, unsigned n, Instrument i) {
    f.has_velocity = 1;
    for (unsigned k = 0; k < slots; ++k) {
        f.length[k] = 32;
        f.note[k][31][1] = i == drum ? 76 : 110;
        f.velocity[k][31][1] = n;
        f.velocity[k][0][0] = 127; // rests can carry velocity
    }
}
static void spoil(Pattern& p) { p.velocity[15][23] = 128; }
static void spoil(Finger& f) { f.note[13][31][1] = 128; }

template<class T> static void one(Target target) {
    Temp temp;
    Store disk(temp.path);
    auto initial = fixture();
    seed(disk, initial);
    T original = field<T>(initial, target.instrument);
    Owner<T> o(disk, target, 1);
    Lane<T> lane;
    Ticket id = {}, late = {};
    Snapshot<T> seen = {};
    REQUIRE(lane.read(o, target, seen) == wrong_screen && !o.token_reads);
    o.gate.stock_screen = true;
    o.gate.visible = target;
    REQUIRE(lane.read(o, target, seen) == wrong_screen && !o.token_reads);
    o.show();
    Target other = {target.instrument == synth ? drum : synth, target.editor};
    REQUIRE(lane.read(o, other, seen) == wrong_screen && !o.token_reads);
    REQUIRE(lane.read(o, target, seen) == ok && same(seen.value, original));
    REQUIRE(lane.begin(o, 1, seen.token, apply, id, &original) == unchanged);
    auto value = original;
    change(value, 64, target.instrument);
    auto bad = value; spoil(bad);
    REQUIRE(lane.begin(o, 1, o.token(), apply, id, &bad) == invalid);
    for (auto flag : {&Gate::playing, &Gate::recording, &Gate::winding, &Gate::moving,
                      &Gate::held, &Gate::sequencing, &Gate::editing, &Gate::writing, &Gate::disk}) {
        o.gate.*flag = true;
        REQUIRE(lane.read(o, target, seen) == busy);
        REQUIRE(lane.begin(o, 1, o.token(), apply, id, &value) == busy);
        o.gate.*flag = false;
        REQUIRE(lane.begin(o, 1, o.token(), apply, id, &value) == queued);
        o.gate.*flag = true;
        REQUIRE(lane.run(o, id) == busy);
        o.gate.*flag = false;
    }
    REQUIRE(lane.begin(o, 1, o.token(), apply, late, &value) == queued);
    REQUIRE(lane.cancel(2, late) == stale && lane.cancel(1, late) == ok);
    REQUIRE(lane.status(1, late) == cancelled && lane.status(2, late) == stale);
    REQUIRE(lane.begin(o, 1, o.token(), apply, id, &value) == queued);
    REQUIRE(lane.run(o, late) == stale && lane.cancel(1, late) == stale);
    o.gate.visible = other;
    REQUIRE(lane.run(o, id) == wrong_screen);
    o.gate.visible = target;
    REQUIRE(lane.begin(o, 1, o.token(), apply, id, &value) == queued);
    ++o.stamp.context;
    REQUIRE(lane.run(o, id) == stale);
    REQUIRE(same(o.live, original) && same_settings(load(disk), initial) && !o.wakes);
    T held = {};
    REQUIRE(o.original(1, target, held) == no_history);

    // Simulate a transfer of disk ownership during protection. No live write.
    disk.hook = [&](Store::Point p) { if (p == Store::durable) o.gate.disk = true; };
    REQUIRE(lane.begin(o, 1, o.token(), apply, id, &value) == queued);
    REQUIRE(lane.run(o, id) == busy && !o.wakes && same(o.live, original));
    disk.hook = {};
    o.gate.disk = false;
    REQUIRE(o.original(1, target, held) == ok && same(held, original));
    // The first roll was refused. Even a hand edit equal to its proposal
    // cannot be taken as evidence that the owner published that roll.
    o.manual_edit(value);
    auto after_hand = load(disk);
    REQUIRE(lane.begin(o, 1, o.token(), restore, id) == queued);
    REQUIRE(lane.run(o, id) == no_history && !o.wakes);
    REQUIRE(same(o.live, value) && same_settings(load(disk), after_hand));
    o.manual_edit(original);
    o.reject = true;
    REQUIRE(lane.begin(o, 1, o.token(), apply, id, &value) == queued);
    REQUIRE(lane.run(o, id) == failed && same(o.live, original));
    REQUIRE(o.original(1, target, held) == no_history);
    o.reject = false;
    o.fail_before_save = true;
    REQUIRE(lane.begin(o, 1, o.token(), apply, id, &value) == queued);
    REQUIRE(lane.run(o, id) == saving && lane.poll(o, id) == failed);
    REQUIRE(same(o.live, original) && same_settings(load(disk), initial));
    REQUIRE(o.original(1, target, held) == no_history);
    o.fail_before_save = false;
    // The first successful roll must roll back to a manual edit made after refusal.
    T hand = original; change(hand, 120, target.instrument);
    o.manual_edit(hand);
    REQUIRE(lane.begin(o, 1, o.token(), apply, id, &value) == queued);
    REQUIRE(lane.run(o, id) == saving && lane.poll(o, id) == ok);
    auto other_kit = load(disk);
    ++other_kit.kit;
    hand_save(disk, other_kit);
    REQUIRE(lane.begin(o, 1, o.token(), keep, id) == queued);
    REQUIRE(lane.run(o, id) == stale && o.original(1, target, held) == ok && same(hand, held));
    --other_kit.kit;
    hand_save(disk, other_kit);
    REQUIRE(lane.begin(o, 1, o.token(), restore, id) == queued);
    REQUIRE(lane.run(o, id) == saving && lane.poll(o, id) == ok && same(o.live, hand));
    o.manual_edit(original);
    for (unsigned roll = 1; roll <= 10; ++roll) {
        value = original;
        change(value, 70 + roll, target.instrument);
        T scratch = value;
        REQUIRE(lane.begin(o, 1, o.token(), apply, id, &scratch) == queued);
        spoil(scratch);
        REQUIRE(lane.run(o, id) == saving && lane.cancel(1, id) == busy);
        o.defer = true;
        REQUIRE(lane.poll(o, id) == saving && lane.run(o, id) == busy);
        o.defer = false;
        REQUIRE(lane.poll(o, id) == ok && lane.poll(o, id) == stale);
        auto expected = initial;
        field<T>(expected, target.instrument) = value;
        REQUIRE(same_settings(load(disk), expected) && same(o.live, value));
        REQUIRE(o.original(1, target, held) == ok && same(held, original));
    }
    // A hand edit changes the working value. It must never rebase Undo.
    REQUIRE(lane.begin(o, 1, o.token(), restore, id) == queued);
    change(value, 105, target.instrument);
    o.manual_edit(value);
    REQUIRE(lane.run(o, id) == stale);
    REQUIRE(lane.begin(o, 2, o.token(), keep, id) == queued);
    REQUIRE(lane.run(o, id) == stale);
    Store reopened(temp.path);
    Owner<T> boot(reopened, target, 2);
    Lane<T> again;
    REQUIRE(again.read(boot, target, seen) == wrong_screen);
    boot.show();
    REQUIRE(same(boot.live, value));
    REQUIRE(again.begin(boot, 1, boot.token(), restore, id) == queued);
    REQUIRE(again.run(boot, id) == saving);
    REQUIRE(boot.original(1, target, held) == ok);
    REQUIRE(again.poll(boot, id) == ok && same_settings(load(reopened), initial));
    Owner<T> next(reopened, target, 3);
    next.show();
    Lane<T> post;
    REQUIRE(same(next.live, original));
    REQUIRE(post.begin(next, 1, next.token(), restore, id) == queued);
    REQUIRE(post.run(next, id) == no_history && !next.wakes);

    // A separate take restores without a reboot. Keep explicitly ends another.
    for (Action decision : {restore, keep}) {
        REQUIRE(post.begin(next, 1, next.token(), apply, id, &value) == queued);
        REQUIRE(post.run(next, id) == saving && post.poll(next, id) == ok);
        REQUIRE(post.begin(next, 1, next.token(), decision, id) == queued);
        if (decision == restore) {
            REQUIRE(post.run(next, id) == saving && post.poll(next, id) == ok);
            REQUIRE(same_settings(load(reopened), initial));
        } else {
            unsigned wakes = next.wakes;
            REQUIRE(post.run(next, id) == ok && next.wakes == wakes);
            REQUIRE(same(next.live, value) && same(next.saved, value));
        }
        REQUIRE(next.original(1, target, held) == no_history);
    }
    std::printf("%s: ten rolls, hand edit, cold and immediate restore, keep, refusals passed\n", key(target));
}

// A missed acknowledgement and a refused swap can leave identical settings.
// Distinguish them after a hand edit and a restart, without guessing from notes.
template<class T> static void reconcile(Target target, bool committed) {
    Temp temp;
    Store disk(temp.path);
    auto initial = fixture();
    seed(disk, initial);
    Owner<T> o(disk, target, 1);
    o.show();
    auto proposal = o.live;
    change(proposal, 74, target.instrument);
    Lane<T> first;
    Ticket id = {};
    if (!committed)
        disk.hook = [&](Store::Point p) { if (p == Store::durable) o.gate.disk = true; };
    REQUIRE(first.begin(o, 1, o.token(), apply, id, &proposal) == queued);
    if (committed) {
        o.miss_reply = true;
        REQUIRE(first.run(o, id) == saving && first.poll(o, id) == uncertain);
    } else {
        REQUIRE(first.run(o, id) == busy && !o.wakes);
    }
    Store reopened(temp.path);
    Owner<T> user(reopened, target, 2);
    user.show();
    auto hand = proposal;
    change(hand, 111, target.instrument);
    user.manual_edit(hand);
    Owner<T> boot(reopened, target, 3);
    boot.show();
    Lane<T> lane;
    REQUIRE(lane.begin(boot, 1, boot.token(), restore, id) == queued);
    if (committed) {
        REQUIRE(lane.run(boot, id) == saving && lane.poll(boot, id) == ok);
    } else {
        REQUIRE(lane.run(boot, id) == no_history && !boot.wakes);
        field<T>(initial, target.instrument) = hand;
    }
    REQUIRE(same_settings(load(reopened), initial));
    REQUIRE(same(boot.live, field<T>(initial, target.instrument)));
}

static void interruption(Store::Point point, unsigned publication) {
    Temp temp;
    Store disk(temp.path);
    const Target t = {drum, pattern};
    auto original = fixture();
    seed(disk, original);
    auto changed = original.grid[drum];
    change(changed, 97, drum);
    pid_t child = ::fork();
    REQUIRE(child >= 0);
    if (!child) {
        Store fresh(temp.path);
        Owner<Pattern> owner(fresh, t, 1);
        owner.show();
        Lane<Pattern> lane;
        Ticket id = {};
        unsigned current = 0;
        fresh.hook = [&](Store::Point p) {
            if (p == point && ++current == publication) ::_exit(61);
        };
        REQUIRE(lane.begin(owner, 1, owner.token(), apply, id, &changed) == queued);
        REQUIRE(lane.run(owner, id) == saving && lane.poll(owner, id) == ok);
        REQUIRE(lane.begin(owner, 1, owner.token(), restore, id) == queued);
        REQUIRE(lane.run(owner, id) == saving && lane.poll(owner, id) == ok);
        ::_exit(62);
    }
    int status = 0;
    REQUIRE(::waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 61);
    Store recovered(temp.path);
    Owner<Pattern> owner(recovered, t, 2);
    owner.show();
    Pattern old = {};
    Result result = owner.original(1, t, old);
    REQUIRE(result == ok || result == no_history);
    if (result == ok) REQUIRE(same(old, original.grid[drum]));
    if (!same(owner.live, original.grid[drum])) {
        REQUIRE(result == ok && same(owner.live, changed));
        Lane<Pattern> lane;
        Ticket id = {};
        REQUIRE(lane.begin(owner, 1, owner.token(), restore, id) == queued);
        REQUIRE(lane.run(owner, id) == saving && lane.poll(owner, id) == ok);
    }
    REQUIRE(same_settings(load(recovered), original));
}

static void malformed() {
    auto s = fixture();
    auto good = s.bank[drum];
    change(good, 97, drum);
    for (unsigned k = 0; k < slots; ++k) {
        auto f = good;
        f.length[k] = 0; REQUIRE(!valid(f,true,drum));
        f.length[k] = 33; REQUIRE(!valid(f,true,drum));
        f.length[k] = 31; REQUIRE(!valid(f,true,drum));
        for (int n : {-2, 52, 77, 128, 255}) {
            f = good; f.note[k][31][1] = static_cast<short>(n);
            REQUIRE(!valid(f,true,drum));
        }
        for (unsigned v : {0,128,255}) {
            f = good; f.velocity[k][31][1] = static_cast<unsigned char>(v);
            REQUIRE(!valid(f,true,drum));
        }
    }
    good.has_velocity = 0;
    REQUIRE(!valid(good,true,drum) && !valid(good,false,drum));
    auto p = s.grid[drum];
    p.length = 13; REQUIRE(!valid(p,true,drum));
    p.length = 0; REQUIRE(!valid(p,true,drum));
    p.length = 1; p.start = 16; REQUIRE(!valid(p,true,drum));
    p.start = 15; REQUIRE(valid(p,true,drum));
    p.version = 3; REQUIRE(!valid(p,true,drum));
    p = s.grid[drum]; p.velocity[14][9] = 0;
    REQUIRE(!permitted(s.grid[drum],p));
}

int main() {
    malformed();
    for (Instrument i : {synth, drum}) {
        one<Finger>({i, finger});
        one<Pattern>({i, pattern});
        for (bool committed : {false, true}) {
            reconcile<Finger>({i, finger}, committed);
            reconcile<Pattern>({i, pattern}, committed);
        }
    }
    for (auto at : {Store::written, Store::synced, Store::published, Store::durable}) {
        for (unsigned n = 1; n <= 4; ++n) interruption(at, n);
        if (at == Store::published || at == Store::durable) interruption(at, 5);
    }
    std::puts("18 process exits across first protection, save, restore and original release passed");
}
