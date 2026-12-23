// The host's side of the comparison, and the source of random scripts.
//
//   host walk SEED EVENTS LIMIT LENGTH                a random script, checked against the specification on the way
//   host replay LIMIT LENGTH SHOW BINARY < SCRIPT     what the image should print; and BINARY, the script for it
//   host where OFFSET                                 the name of a byte in struct esc_kernel
//
// LIMIT is that of all semaphores, LENGTH that of all queues.

// This is the explorer itself. What an event does, which ones are possible and how they are called is defined there, and must
// not be something else here.
#define main explorer_main
#include "../../check/explore.cpp"
#undef main

#include <cstddef>
#include <random>

#include "script.h"

namespace esc {
namespace {

static_assert(int(Kind::Lock) == LOCK && int(Kind::Send) == SEND && int(Kind::Exit) == EXIT && int(Kind::Give) == GIVE && int(Kind::Stop) == STOP);
static_assert(sizeof(Event) == sizeof(script_event) && offsetof(Event, timeout) == offsetof(script_event, timeout));

const char *const Results[] = {"ok", "waits", "timeout", "owner died", "deadlock", "not owner", "full", "invalid"};

bool of_running_task(Kind kind) { return kind < Kind::Give; }

/// Something the kernel should refuse, or a sleep that is none or has no end. The explorer leaves these out, and the
/// specification does not know all of them.
Event unusual(const esc_kernel &k, std::uint64_t random) {
    std::vector<Event> all;
    if (k.running != ESC_NONE) {
        all = {{Kind::Lock, Id(Locks), 0, 1}, {Kind::Unlock, Id(Locks + 3)}, {Kind::Take, Id(Semaphores), 0, 1}, {Kind::Send, Id(Queues), 1, 1},
               {Kind::Receive, 200, 0, 1}, {Kind::SetPriority, Id(Tasks), 1}, {Kind::SetPriority, k.running, Id(Priorities)},
               {Kind::Sleep, 0, 0, 0}, {Kind::Sleep, 0, 0, 255}};
    }
    all.push_back({Kind::Give, Id(Semaphores)});
    all.push_back({Kind::Start, Id(Tasks), 1});
    all.push_back({Kind::Stop, 254});
    for (int t = 0; t < Tasks; t++) {
        if (k.task[t].state != ESC_DORMANT) {
            all.push_back({Kind::Start, Id(t), 1});
        } else {
            all.push_back({Kind::Stop, Id(t)});
            if (k.running != ESC_NONE) all.push_back({Kind::SetPriority, Id(t), 1});
        }
    }
    return all[random % all.size()];
}

int walk(std::uint64_t seed, int count, Options o) {
    // In the order of Kind. Starting is common and stopping rare, so that most of the time several tasks are there.
    const int weight[] = {12, 8, 6, 6, 6, 4, 2, 4, 1, 4, 14, 16, 1};
    std::mt19937_64 random(seed);
    o.stop = o.interrupts = o.yield = o.sleep = true;
    o.timeouts = {0, 1, 2, 3, 7, 255};
    for (int p = 0; p < Priorities; p++) o.set.push_back(p);
    esc_kernel k = initial(o);
    std::printf("# random walk %llu\n# event object value timeout\n", (unsigned long long)seed);
    for (int i = 0; i < count; i++) {
        for (int &p : o.priorities) p = int(random() % Priorities);
        Event e;
        if (random() % 20 == 0) {
            e = unusual(k, random());
            apply(k, e);
            enum esc_result r;
            std::uint32_t m;
            esc_collect(&k, &r, &m);
        } else {
            std::vector<Event> all = events(k, o);
            int total = 0;
            std::array<int, std::size(weight)> have{};
            for (Event x : all) have[int(x.kind)] = weight[int(x.kind)];
            for (int w : have) total += w;
            int pick = int(random() % total), kind = 0;
            while (pick >= have[kind]) pick -= have[kind++];
            std::erase_if(all, [&](Event x) { return int(x.kind) != kind; });
            e = all[random() % all.size()];
            Answer answer;
            k = step(k, view(k), e, false, answer);
        }
        std::printf("%s %d %d %d\n", Names[int(e.kind)], e.object, e.value, e.timeout);
    }
    return 0;
}

int replay(const Options &o, std::uint32_t show, const char *binary) {
    std::vector<Event> all;
    for (std::string line; std::getline(std::cin, line);) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream in(line);
        std::string name;
        int object, value, timeout;
        in >> name >> object >> value >> timeout;
        auto kind = std::ranges::find(Names, name);
        if (!in || kind == std::end(Names) || all.size() == SCRIPT_EVENTS) throw std::runtime_error("not an event, or too many: " + line);
        all.push_back({Kind(kind - Names), Id(object), std::uint8_t(value), std::uint8_t(timeout)});
    }
    auto out = std::make_unique<script>();
    out->events = std::uint32_t(all.size());
    out->limit = std::uint32_t(o.limit);
    out->length = std::uint32_t(o.length);
    out->show = show;
    std::memcpy(out->event, all.data(), all.size() * sizeof(Event));
    std::ofstream(binary, std::ios::binary).write(reinterpret_cast<const char *>(out.get()), std::streamsize(offsetof(script, event) + all.size() * sizeof(Event)));

    esc_kernel k = initial(o);
    std::uint32_t answers = DIGEST_START;
    std::array<std::optional<Answer>, Tasks> pending; // a task takes note of an answer when it runs again
    auto report = [&](std::uint32_t after, const std::string &comment) {
        std::printf("%08x %08x\t%s\n", digest(DIGEST_START, &k, sizeof k), answers, comment.c_str());
        if (show == 0 || after != show) return;
        for (std::size_t i = 0; i < sizeof k; i++) std::printf("%02x", reinterpret_cast<const unsigned char *>(&k)[i]);
        std::printf("\n");
    };
    report(0, "beginning");
    for (std::uint32_t i = 0; i < all.size(); i++) {
        Event e = all[i];
        Id me = k.running;
        if (me == ESC_NONE && of_running_task(e.kind)) throw std::runtime_error("a call, but no task runs");
        if (me != ESC_NONE && pending[me]) {
            answers = answered(answers, me, pending[me]->result, pending[me]->message);
            pending[me].reset();
        }
        std::string comment = describe(k, e);
        if (me == ESC_NONE) comment += std::string("\twhile idle: ") + Names[int(e.kind)];
        Answer answer = apply(k, e);
        comment += std::string("\t") + Names[int(e.kind)] + ": " + Results[answer.result];
        if (!of_running_task(e.kind) && e.kind != Kind::Tick) answers = answered(answers, 255, answer.result, 0);
        if (e.kind == Kind::Exit) pending[me].reset();
        else if (e.kind == Kind::Stop && answer.result == ESC_OK) pending[e.object].reset();
        else if (of_running_task(e.kind) && answer.result != ESC_WAIT) pending[me] = answer;
        if (esc_collect(&k, &answer.result, &answer.message)) {
            pending[k.running] = answer;
            comment += std::string("\tafter waiting: ") + Results[answer.result];
        }
        report(i + 1, comment);
    }
    return 0;
}

/// A byte of the structure in words, for a message about a difference.
std::string where(std::size_t at) {
    using Lock = struct esc_lock; // which is also the name of a function
    struct Field {
        const char *name;
        std::size_t offset, size;
    };
#define FIELD(type, name) Field{#name, offsetof(type, name), sizeof(type::name)}
    auto in = [&](const char *array, std::size_t start, std::size_t size, std::vector<Field> fields) {
        std::size_t inside = (at - start) % size;
        std::string text = std::string(array) + "[" + std::to_string((at - start) / size) + "].";
        for (const Field &f : fields)
            if (inside >= f.offset && inside < f.offset + f.size) return text + f.name;
        return text + "(padding)";
    };
    if (at < offsetof(esc_kernel, lock))
        return in("task", 0, sizeof(esc_task), {FIELD(esc_task, delay), FIELD(esc_task, message), FIELD(esc_task, state), FIELD(esc_task, base), FIELD(esc_task, priority),
                  FIELD(esc_task, object), FIELD(esc_task, next), FIELD(esc_task, previous), FIELD(esc_task, later), FIELD(esc_task, earlier), FIELD(esc_task, held),
                  FIELD(esc_task, result), FIELD(esc_task, timed), FIELD(esc_task, woken)});
    if (at < offsetof(esc_kernel, semaphore))
        return in("lock", offsetof(esc_kernel, lock), sizeof(Lock), {FIELD(Lock, owner), FIELD(Lock, waiters), FIELD(Lock, next), FIELD(Lock, orphan)});
    if (at < offsetof(esc_kernel, queue))
        return in("semaphore", offsetof(esc_kernel, semaphore), sizeof(esc_semaphore), {FIELD(esc_semaphore, count), FIELD(esc_semaphore, limit), FIELD(esc_semaphore, waiters)});
    if (at < offsetof(esc_kernel, ready))
        return in("queue", offsetof(esc_kernel, queue), sizeof(esc_queue), {FIELD(esc_queue, message), FIELD(esc_queue, first), FIELD(esc_queue, count), FIELD(esc_queue, length),
                  FIELD(esc_queue, senders), FIELD(esc_queue, receivers)});
    if (at >= offsetof(esc_kernel, ready_list) && at < offsetof(esc_kernel, timers)) return "ready_list[" + std::to_string(at - offsetof(esc_kernel, ready_list)) + "]";
    for (const Field &f : {FIELD(esc_kernel, ready), FIELD(esc_kernel, timers), FIELD(esc_kernel, running)})
        if (at >= f.offset && at < f.offset + f.size) return f.name;
    return "(padding)";
#undef FIELD
}

} // namespace
} // namespace esc

int main(int argc, char **argv) {
    using namespace esc;
    std::string mode = argc > 1 ? argv[1] : "";
    Options o;
    o.priorities.assign(Tasks, 0);
    if (mode == "walk" && argc == 6) {
        o.limit = std::stoi(argv[4]);
        o.length = std::stoi(argv[5]);
        return walk(std::stoull(argv[2]), std::stoi(argv[3]), o);
    }
    if (mode == "replay" && argc == 6) {
        o.limit = std::stoi(argv[2]);
        o.length = std::stoi(argv[3]);
        return replay(o, std::uint32_t(std::stoul(argv[4])), argv[5]);
    }
    if (mode == "where" && argc == 3) {
        std::puts(where(std::stoul(argv[2])).c_str());
        return 0;
    }
    std::cerr << "see the top of tests/conformance/host.cpp\n";
    return 2;
}
