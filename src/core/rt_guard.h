#pragma once

#include <atomic>
#include <cstdint>

// Realtime allocation guard (PLAN.md §6.2). In builds with PHOS_RT_GUARD (Debug), the global
// operator new/delete are replaced; any allocation or deallocation on a thread that is inside an
// rt::Scope counts as a violation and, by default, aborts with a message on stderr.
namespace phos::rt {

// True when the guard is compiled in (Debug builds).
bool guard_enabled() noexcept;

// Violations seen since start (all threads).
std::uint64_t violations() noexcept;

// Abort on the first violation (default true). Tests turn it off to observe the counter.
void set_abort_on_violation(bool abort) noexcept;

// Marks the current thread as realtime for the lifetime of the scope. Nestable.
class Scope {
public:
    Scope() noexcept;
    ~Scope();
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
};

// True while the current thread is inside an rt::Scope.
bool in_realtime() noexcept;

// A call into foreign code (an external plugin, M10, ADR 0002) from realtime code. While it lasts,
// allocations and deallocations on this thread are counted into `counter` instead of being
// violations: a plugin may allocate and PHOSPHOR cannot change that, but it can measure and show it.
// PHOSPHOR's own code never runs inside one. Nestable; costs a pointer swap when the guard is off.
class ForeignScope {
public:
    explicit ForeignScope(std::atomic<std::uint32_t>& counter) noexcept;
    ~ForeignScope();
    ForeignScope(const ForeignScope&) = delete;
    ForeignScope& operator=(const ForeignScope&) = delete;

private:
    std::atomic<std::uint32_t>* previous_;
};

} // namespace phos::rt
