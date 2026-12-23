// What the kernel should do, written to be read and not to be fast. Nothing here is kept up to date step by step: priorities
// are worked out from the definition whenever they are needed. The explorer runs this beside the real C code and compares.
#pragma once

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>

extern "C" {
#include "../kernel/escapement.h"
}

namespace esc {

using Id = std::uint8_t;
constexpr Id None = ESC_NONE;
constexpr int Tasks = ESC_TASKS, Locks = ESC_LOCKS, Semaphores = ESC_SEMAPHORES, Queues = ESC_QUEUES, Priorities = ESC_PRIORITIES;

/// A short list that lives inside its owner.
template <class T, int Capacity>
struct List {
    std::array<T, Capacity> item{};
    int size = 0;

    void add(T v) { insert(size, v); }

    void insert(int at, T v) {
        if (size == Capacity || at < 0 || at > size) throw std::logic_error("list out of bounds");
        for (int i = size; i > at; i--) item[i] = item[i - 1];
        item[at] = v;
        size++;
    }

    T take(int at) {
        if (at < 0 || at >= size) throw std::logic_error("list out of bounds");
        T v = item[at];
        for (int i = at; i + 1 < size; i++) item[i] = item[i + 1];
        item[--size] = T{};
        return v;
    }

    void remove(T v) {
        for (int i = 0; i < size; i++)
            if (item[i] == v) {
                take(i);
                return;
            }
        throw std::logic_error("not in the list");
    }

    const T *begin() const { return item.data(); }
    const T *end() const { return item.data() + size; }
    bool operator==(const List &) const = default;
};

using Line = List<Id, Tasks>;

enum class Kind : std::uint8_t {
    // of the running task
    Lock, Unlock, Take, Send, Receive, Sleep, Yield, SetPriority, Exit,
    // from outside, at any time
    Give, Tick, Start, Stop,
};

struct Event {
    Kind kind;
    Id object = 0;           // task, lock, semaphore or queue
    std::uint8_t value = 0;  // priority or message
    std::uint8_t timeout = 0; // ticks; 255 for ever
    bool operator==(const Event &) const = default;
    std::uint32_t ticks() const { return timeout == 255 ? ESC_FOREVER : timeout; }
};

struct Answer {
    esc_result result = ESC_OK;
    std::uint32_t message = 0;
    bool operator==(const Answer &) const = default;
};

struct Spec {
    struct Task {
        esc_state state = ESC_DORMANT;
        Id base = 0, object = None;
        bool woken = false;
        esc_result result = ESC_OK;
        std::uint32_t message = 0;
        List<Id, Locks> held; // the one taken last comes first
        bool operator==(const Task &) const = default;
    };
    struct Lock {
        Id owner = None;
        bool orphan = false;
        Line waiters;
        bool operator==(const Lock &) const = default;
    };
    struct Semaphore {
        std::uint32_t count = 0, limit = 0;
        Line waiters;
        bool operator==(const Semaphore &) const = default;
    };
    struct Queue {
        int length = 0;
        List<std::uint32_t, ESC_QUEUE_LENGTH + 1> messages;
        Line senders, receivers;
        bool operator==(const Queue &) const = default;
    };
    struct Timer {
        Id task = None;
        std::uint32_t left = 0;
        bool operator==(const Timer &) const = default;
    };

    std::array<Task, Tasks> task;
    std::array<Lock, Locks> lock;
    std::array<Semaphore, Semaphores> semaphore;
    std::array<Queue, Queues> queue;
    std::array<Line, Priorities> ready; // the first of the highest that is not empty runs
    List<Timer, Tasks> timers;          // in the order in which they end
    bool operator==(const Spec &) const = default;

    using Urgency = std::array<Id, Tasks>;

    /// The definition: a task is as urgent as itself and everyone who waits for a lock it holds.
    Urgency urgency() const {
        Urgency p{};
        for (int t = 0; t < Tasks; t++) p[t] = task[t].base;
        for (bool changed = true; changed;) {
            changed = false;
            for (const Lock &l : lock)
                for (Id waiter : l.waiters)
                    if (p[waiter] > p[l.owner]) {
                        p[l.owner] = p[waiter];
                        changed = true;
                    }
        }
        return p;
    }

    Id running() const {
        for (int p = Priorities - 1; p >= 0; p--)
            if (ready[p].size > 0) return ready[p].item[0];
        return None;
    }

    Answer step(Event e) {
        Id me = running();
        switch (e.kind) {
        case Kind::Lock: return take_lock(me, e.object, e.ticks());
        case Kind::Unlock:
            if (lock[e.object].owner != me) return {ESC_NOT_OWNER};
            change([&] {
                lock[e.object].orphan = false;
                hand_over(me, e.object);
            });
            return {ESC_OK};
        case Kind::Take:
            if (semaphore[e.object].count > 0) {
                semaphore[e.object].count--;
                return {ESC_OK};
            }
            if (e.timeout == 0) return {ESC_TIMEOUT};
            change([&] { wait(me, ESC_TAKING, e.object, e.ticks()); });
            return {ESC_WAIT};
        case Kind::Give: {
            Semaphore &s = semaphore[e.object];
            if (s.waiters.size > 0) {
                change([&] { wake(s.waiters.item[0], ESC_OK); });
                return {ESC_OK};
            }
            if (s.count == s.limit) return {ESC_FULL};
            s.count++;
            return {ESC_OK};
        }
        case Kind::Send: return send(me, queue[e.object], e);
        case Kind::Receive: return receive(me, queue[e.object], e);
        case Kind::Sleep:
            if (e.timeout == 0) return {ESC_OK};
            change([&] { wait(me, ESC_SLEEPING, None, e.ticks()); });
            return {ESC_WAIT};
        case Kind::Yield: {
            Line &line = ready[urgency()[me]];
            line.add(line.take(0));
            return {ESC_OK};
        }
        case Kind::SetPriority:
            if (task[e.object].state == ESC_DORMANT) return {ESC_INVALID};
            change([&] { task[e.object].base = e.value; }, e.object);
            return {ESC_OK};
        case Kind::Start:
            if (task[e.object].state != ESC_DORMANT) return {ESC_INVALID};
            task[e.object].base = e.value;
            task[e.object].state = ESC_READY;
            ready[e.value].add(e.object);
            return {ESC_OK};
        case Kind::Exit: return stop(me);
        case Kind::Stop: return stop(e.object);
        case Kind::Tick: tick(); return {ESC_OK};
        }
        throw std::logic_error("no such event");
    }

    /// The running task picks up the result of the call it waited in.
    void collect() {
        Id me = running();
        if (me == None || !task[me].woken) return;
        task[me].woken = false;
        task[me].result = ESC_OK;
        task[me].message = 0;
    }

private:
    Line fresh; // tasks that changed their place in this event and have not been put anywhere yet

    Line *line_of(Id t) {
        Id o = task[t].object;
        switch (task[t].state) {
        case ESC_LOCKING: return &lock[o].waiters;
        case ESC_TAKING: return &semaphore[o].waiters;
        case ESC_SENDING: return &queue[o].senders;
        case ESC_RECEIVING: return &queue[o].receivers;
        default: return nullptr;
        }
    }

    /// Behind everyone at least as urgent.
    static void queue_up(Line &line, Id t, const Urgency &p) {
        int at = 0;
        while (at < line.size && p[line.item[at]] >= p[t]) at++;
        line.insert(at, t);
    }

    /// Makes a change and then puts every task it affects where it now belongs.
    template <class Change>
    void change(Change make, Id asked = None) {
        Urgency before = urgency();
        make();
        Urgency after = urgency();
        // Those who came or were woken go behind their equals.
        for (Id t : fresh) {
            if (task[t].state == ESC_READY) ready[after[t]].add(t);
        }
        // Those who became more or less urgent move: to the front if they inherited it, for they have not had their turn.
        for (Id t = 0; t < Tasks; t++) {
            bool is_fresh = false;
            for (Id f : fresh) is_fresh |= f == t;
            if (before[t] == after[t] || is_fresh) continue;
            if (task[t].state == ESC_READY) {
                ready[before[t]].remove(t);
                ready[after[t]].insert(t == asked ? ready[after[t]].size : 0, t);
            } else if (Line *line = line_of(t)) {
                line->remove(t);
                queue_up(*line, t, after);
            }
        }
        fresh = {};
    }

    void wait(Id t, esc_state state, Id object, std::uint32_t timeout) {
        Urgency p = urgency();
        ready[p[t]].remove(t);
        task[t].state = state;
        task[t].object = object;
        if (Line *line = line_of(t)) queue_up(*line, t, p);
        if (timeout == ESC_FOREVER) return;
        int at = 0;
        while (at < timers.size && timers.item[at].left <= timeout) at++;
        timers.insert(at, {t, timeout});
    }

    void leave(Id t) {
        if (task[t].state == ESC_READY) ready[urgency()[t]].remove(t);
        else if (Line *line = line_of(t)) line->remove(t);
        for (int i = 0; i < timers.size; i++)
            if (timers.item[i].task == t) {
                timers.take(i);
                break;
            }
        task[t].object = None;
    }

    void wake(Id t, esc_result result) {
        leave(t);
        task[t].state = ESC_READY;
        task[t].woken = true;
        task[t].result = result;
        fresh.add(t);
    }

    void hand_over(Id from, Id l) {
        task[from].held.remove(l);
        lock[l].owner = None;
        if (lock[l].waiters.size == 0) return;
        Id heir = lock[l].waiters.item[0];
        wake(heir, lock[l].orphan ? ESC_OWNER_DIED : ESC_OK);
        lock[l].owner = heir;
        task[heir].held.insert(0, l);
    }

    Answer take_lock(Id me, Id l, std::uint32_t timeout) {
        if (lock[l].owner == None) {
            lock[l].owner = me;
            task[me].held.insert(0, l);
            return {lock[l].orphan ? ESC_OWNER_DIED : ESC_OK};
        }
        Id t = lock[l].owner;
        while (t != me && task[t].state == ESC_LOCKING) t = lock[task[t].object].owner;
        if (t == me) return {ESC_DEADLOCK};
        if (timeout == 0) return {ESC_TIMEOUT};
        change([&] { wait(me, ESC_LOCKING, l, timeout); });
        return {ESC_WAIT};
    }

    Answer send(Id me, Queue &q, Event e) {
        if (q.receivers.size > 0) {
            Id r = q.receivers.item[0];
            task[r].message = e.value;
            change([&] { wake(r, ESC_OK); });
            return {ESC_OK};
        }
        if (q.messages.size < q.length) {
            q.messages.add(e.value);
            return {ESC_OK};
        }
        if (e.timeout == 0) return {ESC_TIMEOUT};
        task[me].message = e.value;
        change([&] { wait(me, ESC_SENDING, e.object, e.ticks()); });
        return {ESC_WAIT};
    }

    Answer receive(Id me, Queue &q, Event e) {
        if (q.messages.size == 0 && q.senders.size == 0) {
            if (e.timeout == 0) return {ESC_TIMEOUT};
            change([&] { wait(me, ESC_RECEIVING, e.object, e.ticks()); });
            return {ESC_WAIT};
        }
        // Messages arrive in the order in which they were sent; those of waiting senders come last.
        if (q.senders.size > 0) {
            Id s = q.senders.item[0];
            q.messages.add(task[s].message);
            task[s].message = 0;
            change([&] { wake(s, ESC_OK); });
        }
        return {ESC_OK, q.messages.take(0)};
    }

    Answer stop(Id t) {
        if (t == None || task[t].state == ESC_DORMANT) return {ESC_INVALID};
        change([&] {
            leave(t);
            while (task[t].held.size > 0) {
                Id l = task[t].held.item[0];
                lock[l].orphan = true;
                hand_over(t, l);
            }
            task[t] = {};
        });
        return {ESC_OK};
    }

    void tick() {
        for (int i = 0; i < timers.size; i++) timers.item[i].left--;
        while (timers.size > 0 && timers.item[0].left == 0) {
            Id t = timers.item[0].task;
            esc_result result = task[t].state == ESC_SLEEPING ? ESC_OK : ESC_TIMEOUT;
            task[t].message = 0;
            change([&] { wake(t, result); });
        }
    }
};

} // namespace esc
