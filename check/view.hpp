// Reads the kernel's own structures as a Spec, and refuses if they are damaged.
#pragma once

#include "spec.hpp"

namespace esc {

struct Violation : std::runtime_error {
    using std::runtime_error::runtime_error;
};

inline void require(bool holds, const char *what) {
    if (!holds) throw Violation(what);
}

/// Follows a ring of tasks from its head.
template <class Belongs>
Line ring(const esc_kernel &k, Id head, Belongs belongs) {
    Line line;
    for (Id t = head; t != None; t = k.task[t].next) {
        require(t < Tasks, "a list leads to a task that does not exist");
        require(line.size < Tasks, "a list does not come back to its beginning");
        require(belongs(k.task[t]), "a task is in a list where it does not belong");
        Id next = k.task[t].next;
        require(next < Tasks && k.task[next].previous == t, "neighbours in a list disagree");
        line.add(t);
        if (next == head) break;
    }
    return line;
}

inline Spec view(const esc_kernel &k) {
    Spec s;
    for (int p = 0; p < Priorities; p++) {
        s.ready[p] = ring(k, k.ready_list[p], [&](const esc_task &t) { return t.state == ESC_READY && t.priority == p; });
        require((k.ready >> p & 1) == (s.ready[p].size > 0), "the ready bits do not match the ready lists");
    }
    auto waiters = [&](Id head, esc_state state, int object) {
        return ring(k, head, [&](const esc_task &t) { return t.state == state && t.object == object; });
    };
    for (int l = 0; l < Locks; l++) {
        s.lock[l].owner = k.lock[l].owner;
        s.lock[l].orphan = k.lock[l].orphan;
        s.lock[l].waiters = waiters(k.lock[l].waiters, ESC_LOCKING, l);
    }
    for (int i = 0; i < Semaphores; i++) {
        s.semaphore[i].count = k.semaphore[i].count;
        s.semaphore[i].limit = k.semaphore[i].limit;
        s.semaphore[i].waiters = waiters(k.semaphore[i].waiters, ESC_TAKING, i);
    }
    for (int i = 0; i < Queues; i++) {
        const esc_queue &q = k.queue[i];
        s.queue[i].length = q.length;
        require(q.count <= q.length, "a queue holds more messages than it may");
        for (int m = 0; m < q.count; m++) s.queue[i].messages.add(q.message[(q.first + m) % q.length]);
        s.queue[i].senders = waiters(q.senders, ESC_SENDING, i);
        s.queue[i].receivers = waiters(q.receivers, ESC_RECEIVING, i);
    }
    std::uint32_t left = 0;
    Id before = None;
    for (Id t = k.timers; t != None; t = k.task[t].later) {
        require(t < Tasks && s.timers.size < Tasks, "the list of timers does not end");
        require(k.task[t].timed && k.task[t].earlier == before, "neighbours in the list of timers disagree");
        left += k.task[t].delay;
        s.timers.add({t, left});
        before = t;
    }
    int queued = 0, timed = 0, held = 0, owned = 0;
    for (const Line &line : s.ready) queued += line.size;
    for (const auto &l : s.lock) queued += l.waiters.size;
    for (const auto &l : s.semaphore) queued += l.waiters.size;
    for (const auto &l : s.queue) queued += l.senders.size + l.receivers.size;
    int expected = 0;
    for (int t = 0; t < Tasks; t++) {
        const esc_task &task = k.task[t];
        s.task[t].state = static_cast<esc_state>(task.state);
        s.task[t].base = task.base;
        s.task[t].object = task.object;
        s.task[t].woken = task.woken;
        s.task[t].result = static_cast<esc_result>(task.result);
        s.task[t].message = task.message;
        for (Id l = task.held; l != None; l = k.lock[l].next) {
            require(l < Locks && s.task[t].held.size < Locks, "the list of held locks does not end");
            require(k.lock[l].owner == t, "a task has a lock in its list that it does not own");
            s.task[t].held.add(l);
            held++;
        }
        expected += task.state != ESC_DORMANT && task.state != ESC_SLEEPING;
        timed += task.timed;
    }
    for (const auto &l : s.lock) owned += l.owner != None;
    // Each list only holds tasks that belong there, so equal numbers mean that every task is where it should be, once.
    require(queued == expected, "a task is in no list, or in two");
    require(timed == s.timers.size, "a timer is not in the list of timers");
    require(held == owned, "a lock is owned but not in its owner's list");
    return s;
}

inline void definition(const esc_kernel &k, const Spec &s) {
    Spec::Urgency p = s.urgency();
    for (int t = 0; t < Tasks; t++)
        require(k.task[t].state == ESC_DORMANT || k.task[t].priority == p[t], "a priority is not what inheritance makes it");
}

/// What must hold in every state, whatever led to it. This does not use the definition of urgency or anything else of the
/// specification's behaviour, so it also says something about the specification.
inline void check(const esc_kernel &k, const Spec &s) {
    require(k.running == s.running(), "the running task is not the first of the most urgent");

    for (const auto &l : s.lock) require(l.owner != None || l.waiters.size == 0, "someone waits for a lock that is free");
    for (const auto &x : s.semaphore) require(x.count == 0 || x.waiters.size == 0, "someone waits for a semaphore that has units left");
    for (const auto &q : s.queue) {
        require(q.messages.size == 0 || q.receivers.size == 0, "someone waits for a message that is there");
        require(q.messages.size == q.length || q.senders.size == 0, "someone waits to send while there is room");
    }

    // Who a task waits for in the end: follow locks to someone who does not wait for one.
    std::array<Id, Tasks> helps{};
    for (Id t = 0; t < Tasks; t++) {
        Id at = t;
        for (int steps = 0; s.task[at].state == ESC_LOCKING; steps++) {
            require(steps < Tasks, "tasks wait for each other in a circle");
            at = s.lock[s.task[at].object].owner;
        }
        helps[t] = at;
    }
    // No inversion: whoever could run and is held back is held back by someone at least as urgent, for itself or for those it
    // helps. `need` is counted from base priorities alone.
    if (k.running == None) return;
    int runs = 0;
    std::array<int, Tasks> need{};
    for (int t = 0; t < Tasks; t++) {
        if (s.task[t].state != ESC_DORMANT && s.task[helps[t]].state == ESC_READY && s.task[t].base > need[helps[t]]) need[helps[t]] = s.task[t].base;
    }
    runs = need[k.running];
    for (int t = 0; t < Tasks; t++) require(s.task[t].state != ESC_READY || need[t] <= runs, "priority inversion: a less urgent task runs");
}

} // namespace esc
