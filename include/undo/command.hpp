#pragma once

// undo::command - the contract a command must satisfy, plus a ready-made command for the
// overwhelmingly common "this one value changed" case.
//
// The contract is duck-typed rather than a virtual base class on purpose: commands are stored by
// value in a std::vector inside undo::stack, so a virtual base would force every command to be
// heap-allocated and the stack to hold pointers. A concrete Cmd type keeps the whole history in one
// contiguous allocation.
//
// REQUIRED on any Cmd:
//      void apply ()                       // do / redo
//      void revert()                       // undo
//
// OPTIONAL, detected at compile time:
//      bool        merge(const Cmd& next)  // absorb `next`; return true if absorbed
//      std::string label() const           // human-readable, for a history list
//
// A Cmd with no merge() simply never coalesces - undo::stack checks for it with the detection
// idiom below and skips that path entirely.

#include <string>
#include <type_traits>
#include <utility>

namespace giraphics::undo {

namespace detail {

// void_t detection idiom. C++20 concepts would be tidier, but this header is deliberately C++17 so
// it drops into codebases that have not moved yet - RasterEngine is still C++17.
template <class...>
using void_t = void;

template <class C, class = void>
struct has_merge : std::false_type {};

template <class C>
struct has_merge<C, void_t<decltype(std::declval<C&>().merge(std::declval<const C&>()))>>
    : std::true_type {};

template <class C, class = void>
struct has_label : std::false_type {};

template <class C>
struct has_label<C, void_t<decltype(std::declval<const C&>().label())>>
    : std::true_type {};

}  // namespace detail

/// True when Cmd offers `bool merge(const Cmd&)`, i.e. consecutive edits can coalesce.
template <class Cmd>
constexpr bool has_merge_v = detail::has_merge<Cmd>::value;

/// True when Cmd offers `std::string label() const`.
template <class Cmd>
constexpr bool has_label_v = detail::has_label<Cmd>::value;

/// Returns Cmd's label if it has one, otherwise an empty string. Lets undo::stack build history
/// labels without requiring every command type to provide them.
template <class Cmd>
std::string label_of(const Cmd& cmd)
{
    if constexpr (detail::has_label<Cmd>::value)
        return cmd.label();
    else
        return std::string{};
}

//--------------------------------------------------------------------------------------------
// value_command
//--------------------------------------------------------------------------------------------
//
// Stores a before/after pair and a callable that writes a value back into wherever it lives.
// Undo writes `before`, redo writes `after`.
//
// `key` is the merge identity: two value_commands coalesce only when their keys match, so dragging
// one slider produces one history entry while alternating between two sliders produces two. In a
// property editor the key is naturally the property path.
//
//      auto set = [&doc](const float& v) { doc.camera.fov = v; };
//      stack.push(undo::value_command<float, decltype(set)>{"Camera/fov", 60.f, 75.f, set});
//
template <class T, class Apply>
class value_command
{
public:
    using value_type = T;

    value_command(std::string key, T before, T after, Apply apply)
        : m_key   (std::move(key))
        , m_before(std::move(before))
        , m_after (std::move(after))
        , m_apply (std::move(apply))
    {}

    void apply () { m_apply(m_after);  }
    void revert() { m_apply(m_before); }

    // Absorb a later edit to the same key: keep our `before` (the value the user started from) and
    // take their `after`. That is what makes a whole drag collapse into a single undo step which
    // returns to the pre-drag value rather than to the previous frame's value.
    bool merge(const value_command& next)
    {
        if (next.m_key != m_key) return false;
        m_after = next.m_after;
        return true;
    }

    std::string label() const { return m_key; }

    const std::string& key   () const { return m_key;    }
    const T&           before() const { return m_before; }
    const T&           after () const { return m_after;  }

private:
    std::string m_key;
    T           m_before;
    T           m_after;
    Apply       m_apply;
};

/// Deduction helper, so callers need not spell out the lambda's type.
template <class T, class Apply>
value_command<T, std::decay_t<Apply>> make_value_command(std::string key, T before, T after, Apply&& apply)
{
    return value_command<T, std::decay_t<Apply>>(
        std::move(key), std::move(before), std::move(after), std::forward<Apply>(apply));
}

}  // namespace giraphics::undo
