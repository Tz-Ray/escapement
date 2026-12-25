// Goes through every state the kernel can reach in a small configuration, breadth first, running the real C code.
//
// After every event three things are checked: the kernel's structures are sound, it did what the specification does, and the
// properties in view.hpp hold. The first violation found is one of the shortest there are.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <sstream>
#include <thread>
#include <vector>

#include "view.hpp"

namespace esc {
namespace {

static_assert(std::has_unique_object_representations_v<std::uint32_t>);

struct Options {
    std::vector<int> priorities;           // of each task when it starts
    std::vector<int> timeouts{0, 1, 255};  // 0: do not wait, 255: wait for ever
    std::vector<int> set;                  // priorities a task may be given; empty: never
    bool stop = false, interrupts = false, yield = false, sleep = false;
    int limit = 1, length = 1;             // of semaphores, 0: there are none; and of queues, None: there are none
    std::uint64_t most = 400'000'000;      // states
    unsigned threads = std::max(1u, std::thread::hardware_concurrency() / 2);
    std::string trace;
    bool expect_violation = false;
    bool properties = false; // leave out the specification and look only at the properties that do not depend on it
};

// ---------------------------------------------------------------------------------------------------------------- events

const char *const Names[] = {"lock", "unlock", "take", "send", "receive", "sleep", "yield", "set-priority", "exit", "give", "tick", "start", "stop"};

std::vector<Event> events(const esc_kernel &k, const Options &o) {
    std::vector<Event> all;
    auto add = [&](Kind kind, int object = 0, int value = 0, int timeout = 0) {
        all.push_back({kind, Id(object), std::uint8_t(value), std::uint8_t(timeout)});
    };
    if (k.running != ESC_NONE) {
        for (int l = 0; l < Locks; l++) {
            if (o.priorities.empty()) break;
            // Whether it is free or taken decides if the timeout matters.
            if (k.lock[l].owner == ESC_NONE) add(Kind::Lock, l, 0, 0);
            else for (int t : o.timeouts) add(Kind::Lock, l, 0, t);
            add(Kind::Unlock, l);
        }
        for (int s = 0; s < Semaphores; s++) {
            if (k.semaphore[s].limit == 0) continue;
            if (k.semaphore[s].count > 0) add(Kind::Take, s, 0, 0);
            else for (int t : o.timeouts) add(Kind::Take, s, 0, t);
        }
        for (int q = 0; q < Queues && o.length != None; q++) {
            for (int t : o.timeouts) {
                for (int m : {1, 2}) add(Kind::Send, q, m, t);
                add(Kind::Receive, q, 0, t);
            }
        }
        if (o.sleep) for (int t : o.timeouts) if (t != 255 && t != 0) add(Kind::Sleep, 0, 0, t);
        if (o.yield) add(Kind::Yield);
        if (o.stop) add(Kind::Exit);
        for (int p : o.set) for (int t = 0; t < Tasks; t++) if (k.task[t].state != ESC_DORMANT && k.task[t].base != p) add(Kind::SetPriority, t, p);
    }
    for (int s = 0; s < Semaphores; s++) if (k.semaphore[s].limit > 0) add(Kind::Give, s);
    if (k.timers != ESC_NONE) add(Kind::Tick);
    for (int t = 0; t < Tasks; t++) {
        if (k.task[t].state == ESC_DORMANT) add(Kind::Start, t, o.priorities[t]);
        else if (o.interrupts && t != k.running) add(Kind::Stop, t);
    }
    return all;
}

Answer apply(esc_kernel &k, Event e) {
    Answer a;
    switch (e.kind) {
    case Kind::Lock: a.result = esc_lock(&k, e.object, e.ticks()); break;
    case Kind::Unlock: a.result = esc_unlock(&k, e.object); break;
    case Kind::Take: a.result = esc_take(&k, e.object, e.ticks()); break;
    case Kind::Send: a.result = esc_send(&k, e.object, e.value, e.ticks()); break;
    case Kind::Receive: a.result = esc_receive(&k, e.object, &a.message, e.ticks()); break;
    case Kind::Sleep: a.result = esc_sleep(&k, e.ticks()); break;
    case Kind::Yield: esc_yield(&k); break;
    case Kind::SetPriority: a.result = esc_set_priority(&k, e.object, e.value); break;
    case Kind::Exit: a.result = esc_stop(&k, k.running); break;
    case Kind::Give: a.result = esc_give(&k, e.object); break;
    case Kind::Tick: esc_advance(&k, 1); break;
    case Kind::Start: a.result = esc_start(&k, e.object, e.value); break;
    case Kind::Stop: a.result = esc_stop(&k, e.object); break;
    }
    return a;
}

/// One event on the kernel and on the specification, with everything that can be wrong about it.
esc_kernel step(const esc_kernel &before, const Spec &expected_before, Event e, bool properties, Answer &answer) {
    esc_kernel k = before;
    answer = apply(k, e);
    Spec now = view(k);
    if (!properties) {
        Spec spec = expected_before;
        Answer expected = spec.step(e);
        require(answer == expected, "the call returned something else than it should");
        definition(k, spec);
        require(now == spec, "the kernel and the specification are in different states");
    }
    check(k, now);
    require(esc_until_timer(&k) == (now.timers.size == 0 ? ESC_FOREVER : now.timers.begin()->left), "the next timer is not due when the kernel says");
    // What the port does when it resumes a task.
    const Spec::Task *me = k.running == ESC_NONE ? nullptr : &now.task[k.running];
    Answer told;
    bool collected = esc_collect(&k, &told.result, &told.message);
    require(collected == (me && me->woken), "the kernel does not know whether a resumed task has waited");
    if (collected) require(told == Answer{me->result, me->message}, "a task that has waited is told something else than the result");
    now.collect();
    require(view(k) == now, "a result is still there after it was collected");
    return k;
}

// ----------------------------------------------------------------------------------------------------------- symmetry

using LockNames = std::array<Id, Locks>;

/// Locks are alike, so states that differ only in which lock is which count as one. They are numbered in the order in which
/// the tasks hold them; those nobody holds come last, and differ only in whether an owner died with them.
LockNames renumber(esc_kernel &k) {
    LockNames name;
    name.fill(None);
    int next = 0;
    for (int t = 0; t < Tasks; t++)
        for (Id l = k.task[t].held; l != None; l = k.lock[l].next) name[l] = Id(next++);
    for (bool orphan : {false, true})
        for (int l = 0; l < Locks; l++)
            if (name[l] == None && k.lock[l].orphan == orphan) name[l] = Id(next++);
    std::array<struct esc_lock, Locks> lock;
    for (int l = 0; l < Locks; l++) {
        lock[name[l]] = k.lock[l];
        if (Id after = k.lock[l].next; after != None) lock[name[l]].next = name[after];
    }
    std::copy(lock.begin(), lock.end(), k.lock);
    for (esc_task &t : k.task) {
        if (t.held != None) t.held = name[t.held];
        if (t.state == ESC_LOCKING) t.object = name[t.object];
    }
    return name;
}

// ------------------------------------------------------------------------------------------------------------- storage

std::uint64_t mix(std::uint64_t x) {
    x ^= x >> 32;
    x *= 0xd6e8feb86659fd93;
    x ^= x >> 32;
    x *= 0xd6e8feb86659fd93;
    return x ^ x >> 32;
}

std::uint64_t fingerprint(const esc_kernel &k) {
    const char *bytes = reinterpret_cast<const char *>(&k);
    std::uint64_t h = 0x9e3779b97f4a7c15;
    std::size_t i = 0;
    for (; i + 8 <= sizeof k; i += 8) {
        std::uint64_t word;
        std::memcpy(&word, bytes + i, 8);
        h = mix(h ^ word) + 0x9e3779b97f4a7c15;
    }
    std::uint64_t word = 0;
    std::memcpy(&word, bytes + i, sizeof k - i);
    h = mix(h ^ word);
    return h ? h : 1;
}

/// A set of fingerprints that threads fill together. It grows between levels only.
class Seen {
public:
    explicit Seen(std::size_t size) : slot_(size) {}
    bool insert(std::uint64_t f) {
        for (std::size_t i = f & (slot_.size() - 1);; i = (i + 1) & (slot_.size() - 1)) {
            std::uint64_t there = slot_[i].load(std::memory_order_relaxed);
            if (there == 0 && slot_[i].compare_exchange_strong(there, f, std::memory_order_relaxed)) return true;
            if (there == f) return false;
        }
    }
    void make_room(std::uint64_t entries) {
        std::size_t size = slot_.size();
        while (size < 2 * entries) size *= 2;
        if (size == slot_.size()) return;
        Seen bigger(size);
        for (auto &s : slot_)
            if (auto f = s.load(std::memory_order_relaxed)) bigger.insert(f);
        slot_.swap(bigger.slot_);
    }

private:
    std::vector<std::atomic<std::uint64_t>> slot_;
};

struct Found {
    std::uint64_t from, to;
    Event by;
};

struct Failure {
    std::uint64_t from;
    Event by;
    std::string what;
    bool operator<(const Failure &o) const { return std::memcmp(&from, &o.from, sizeof from) < 0; }
};

// ------------------------------------------------------------------------------------------------------------- traces

std::string task_name(int t) { return t == None ? "nobody" : std::string(1, char('A' + t)); }

std::string timeout_text(Event e) {
    return e.timeout == 0 ? ", without waiting" : e.timeout == 255 ? "" : ", for at most " + std::to_string(e.timeout) + (e.timeout == 1 ? " tick" : " ticks");
}

std::string describe(const esc_kernel &before, Event e) {
    std::string me = task_name(before.running), n = std::to_string(e.object + 1);
    switch (e.kind) {
    case Kind::Lock: return me + " locks " + n + timeout_text(e);
    case Kind::Unlock: return me + " unlocks " + n;
    case Kind::Take: return me + " takes semaphore " + n + timeout_text(e);
    case Kind::Send: return me + " sends " + std::to_string(e.value) + " to queue " + n + timeout_text(e);
    case Kind::Receive: return me + " receives from queue " + n + timeout_text(e);
    case Kind::Sleep: return me + " sleeps for " + std::to_string(e.timeout);
    case Kind::Yield: return me + " yields";
    case Kind::SetPriority: return me + " sets the priority of " + task_name(e.object) + " to " + std::to_string(e.value);
    case Kind::Exit: return me + " exits";
    case Kind::Give: return "an interrupt gives semaphore " + n;
    case Kind::Tick: return "a tick passes";
    case Kind::Start: return task_name(e.object) + " starts with priority " + std::to_string(e.value);
    case Kind::Stop: return task_name(e.object) + " is stopped";
    }
    return "?";
}

std::string summary(const esc_kernel &k) {
    std::ostringstream out;
    for (int t = 0; t < Tasks; t++) {
        const esc_task &task = k.task[t];
        if (task.state == ESC_DORMANT) continue;
        out << (t == k.running ? " [" : "  ") << task_name(t) << ' ' << int(task.priority);
        if (task.priority != task.base) out << " (own " << int(task.base) << ')';
        switch (task.state) {
        case ESC_SLEEPING: out << " sleeps"; break;
        case ESC_LOCKING: out << " waits for lock " << task.object + 1; break;
        case ESC_TAKING: out << " waits for semaphore " << task.object + 1; break;
        case ESC_SENDING: case ESC_RECEIVING: out << " waits for queue " << task.object + 1; break;
        default: break;
        }
        const char *sep = " has ";
        for (int l = 0; l < Locks; l++) if (k.lock[l].owner == t) { out << sep << l + 1; sep = ","; }
        if (t == k.running) out << ']';
    }
    return out.str();
}

esc_kernel initial(const Options &o) {
    esc_kernel k;
    esc_init(&k);
    for (int s = 0; s < Semaphores && o.limit > 0; s++) esc_semaphore_init(&k, s, 0, o.limit);
    for (int q = 0; q < Queues && o.length != None; q++) esc_queue_init(&k, q, o.length);
    return k;
}

/// Replays the events that lead to a failure, with the names the locks had at the beginning.
void print(const Options &o, std::vector<Event> path, const std::string &what) {
    std::ofstream file;
    if (!o.trace.empty()) {
        file.open(o.trace);
        file << "# " << what << "\n# event object value timeout\n";
    }
    esc_kernel k = initial(o), canonical = k;
    LockNames real; // of each canonical lock
    std::iota(real.begin(), real.end(), 0);
    for (std::size_t i = 0; i < path.size(); i++) {
        Event e = path[i], mine = e;
        if (e.kind == Kind::Lock || e.kind == Kind::Unlock) mine.object = real[e.object];
        std::printf("%3zu. %-52s", i + 1, describe(k, mine).c_str());
        if (file) file << Names[int(mine.kind)] << ' ' << int(mine.object) << ' ' << int(mine.value) << ' ' << int(mine.timeout) << '\n';
        apply(k, mine);
        apply(canonical, e);
        std::printf("%s\n", i + 1 < path.size() ? summary(k).c_str() : (" =>" + summary(k)).c_str());
        if (i + 1 == path.size()) break;
        for (esc_kernel *x : {&k, &canonical}) {
            enum esc_result r;
            std::uint32_t m;
            esc_collect(x, &r, &m);
        }
        LockNames name = renumber(canonical), old = real;
        for (int l = 0; l < Locks; l++) real[name[l]] = old[l];
    }
    std::printf("     %s\n", what.c_str());
}

// ------------------------------------------------------------------------------------------------------------- search

int explore(const Options &o) {
    using Clock = std::chrono::steady_clock;
    auto begin = Clock::now();
    esc_kernel first = initial(o);
    renumber(first);
    Seen seen(1 << 20);
    seen.insert(fingerprint(first));
    std::vector<esc_kernel> level{first};
    std::vector<std::vector<Found>> history; // per level, how each new state was found
    std::uint64_t states = 1, steps = 0;
    std::map<std::pair<Kind, esc_result>, std::uint64_t> outcomes;

    while (!level.empty()) {
        std::vector<esc_kernel> next;
        std::vector<Found> found;
        std::vector<Failure> failures;
        std::mutex merging;
        std::atomic<std::size_t> taken{0};
        // At most this many new states can come out of a level, but that bound is far too high to reserve. Work in pieces.
        constexpr std::size_t Piece = 1 << 18;
        for (std::size_t start = 0; start < level.size() && failures.empty(); start += Piece) {
            std::size_t end = std::min(level.size(), start + Piece);
            seen.make_room(states + (end - start) * 24);
            taken = start;
            std::atomic<std::uint64_t> fresh{0};
            auto work = [&] {
                std::vector<esc_kernel> my_next;
                std::vector<Found> my_found;
                std::vector<Failure> my_failures;
                std::map<std::pair<Kind, esc_result>, std::uint64_t> my_outcomes;
                std::uint64_t my_steps = 0;
                for (std::size_t from; (from = taken.fetch_add(64)) < end;) {
                    for (std::size_t i = from; i < std::min(end, from + 64); i++) {
                        const esc_kernel &k = level[i];
                        std::uint64_t here = fingerprint(k);
                        Spec spec = view(k);
                        for (Event e : events(k, o)) {
                            my_steps++;
                            try {
                                Answer answer;
                                esc_kernel after = step(k, spec, e, o.properties, answer);
                                my_outcomes[{e.kind, answer.result}]++;
                                renumber(after);
                                std::uint64_t f = fingerprint(after);
                                if (!seen.insert(f)) continue;
                                my_next.push_back(after);
                                my_found.push_back({here, f, e});
                            } catch (const Violation &v) {
                                my_failures.push_back({here, e, v.what()});
                            } catch (const std::logic_error &v) {
                                my_failures.push_back({here, e, std::string("the specification cannot follow: ") + v.what()});
                            }
                        }
                    }
                }
                std::lock_guard hold(merging);
                next.insert(next.end(), my_next.begin(), my_next.end());
                found.insert(found.end(), my_found.begin(), my_found.end());
                failures.insert(failures.end(), my_failures.begin(), my_failures.end());
                for (auto &[key, n] : my_outcomes) outcomes[key] += n;
                steps += my_steps;
                fresh += my_next.size();
            };
            std::vector<std::jthread> threads;
            for (unsigned t = 0; t < o.threads; t++) threads.emplace_back(work);
            threads.clear();
            states += fresh;
        }
        history.push_back(std::move(found));
        double seconds = std::chrono::duration<double>(Clock::now() - begin).count();
        std::fprintf(stderr, "\r%zu events deep, %llu states, %llu steps, %.0f s ", history.size(), (unsigned long long)states, (unsigned long long)steps, seconds);
        if (!failures.empty()) {
            const Failure &worst = *std::min_element(failures.begin(), failures.end());
            std::vector<Event> path{worst.by};
            std::uint64_t at = worst.from;
            for (std::size_t d = history.size() - 1; d-- > 0;)
                for (const Found &f : history[d])
                    if (f.to == at) {
                        path.push_back(f.by);
                        at = f.from;
                        break;
                    }
            std::reverse(path.begin(), path.end());
            std::fprintf(stderr, "\n");
            std::printf("violated after %zu events:\n", path.size());
            print(o, path, worst.what);
            return o.expect_violation ? 0 : 1;
        }
        if (states > o.most) {
            std::fprintf(stderr, "\n");
            std::printf("stopped at %llu states; everything up to %zu events was gone through\n", (unsigned long long)states, history.size());
            return 3;
        }
        level = std::move(next);
    }
    std::fprintf(stderr, "\n");
    // Two different states with the same 64-bit fingerprint would hide one of them.
    double n = double(states), missed = n * n / 2 / 1.8446744073709552e19;
    std::printf("all %llu states gone through, %llu steps, at most %zu events deep; no violation\n", (unsigned long long)states, (unsigned long long)steps, history.size() - 1);
    std::printf("chance that a state was overlooked: %.1g\n", missed);
    std::printf("how the calls ended:");
    std::string last;
    const char *const results[] = {"ok", "waits", "timeout", "owner died", "deadlock", "not owner", "full", "invalid"};
    for (auto &[key, count] : outcomes) {
        if (last != Names[int(key.first)]) std::printf("\n  %-13s", (last = Names[int(key.first)]).c_str());
        std::printf(" %s %llu ", results[key.second], (unsigned long long)count);
    }
    std::printf("\n");
    return o.expect_violation ? 1 : 0;
}

std::vector<int> numbers(const std::string &text) {
    std::vector<int> all;
    std::istringstream in(text);
    for (std::string part; std::getline(in, part, ',');) all.push_back(part == "ever" ? 255 : std::stoi(part));
    return all;
}

} // namespace
} // namespace esc

int main(int argc, char **argv) {
    using namespace esc;
    Options o;
    for (int t = 0; t < Tasks; t++) o.priorities.push_back(t + 1);
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto value = [&] {
            if (++i == argc) throw std::invalid_argument(a + " needs a value");
            return std::string(argv[i]);
        };
        if (a == "--priorities") o.priorities = numbers(value());
        else if (a == "--timeouts") o.timeouts = numbers(value());
        else if (a == "--set") o.set = numbers(value());
        else if (a == "--stop") o.stop = o.interrupts = true;
        else if (a == "--yield") o.yield = true;
        else if (a == "--sleep") o.sleep = true;
        else if (a == "--limit") o.limit = std::stoi(value());
        else if (a == "--length") {
            std::string length = value();
            o.length = length == "none" ? None : std::stoi(length); // of length 0 they hand messages from task to task
        }
        else if (a == "--most") o.most = std::stoull(value());
        else if (a == "--threads") o.threads = unsigned(std::stoi(value()));
        else if (a == "--trace") o.trace = value();
        else if (a == "--expect-violation") o.expect_violation = true;
        else if (a == "--properties") o.properties = true;
        else {
            std::cerr << "unknown option " << a << "\n";
            return 2;
        }
    }
    if (int(o.priorities.size()) != Tasks || std::ranges::any_of(o.priorities, [](int p) { return p < 0 || p >= Priorities; })) {
        std::cerr << "--priorities needs " << Tasks << " numbers below " << Priorities << "\n";
        return 2;
    }
    std::printf("%d tasks, %d locks, %d semaphores, %d queues", Tasks, Locks, o.limit ? Semaphores : 0, o.length != None ? Queues : 0);
    std::printf(o.length != None ? " of length %d\n" : "\n", o.length);
    return explore(o);
}
