# undo-redo-framework

[![CI](https://github.com/giraphics/undo-redo-framework/actions/workflows/ci.yml/badge.svg)](https://github.com/giraphics/undo-redo-framework/actions/workflows/ci.yml)

A header-only undo/redo history for C++17. No dependencies — not even on the project it was
written for.

There is no widely adopted standalone C++ undo library. Qt has `QUndoStack`, but it pulls in QtGui
and cannot be shared with a non-Qt front-end. Everyone else hand-rolls a `vector<Command>` and then
discovers they also need drag coalescing, transactions, a history list, and dirty tracking. That is
what this is.

```cpp
#include <undo/undo.hpp>

namespace undo = giraphics::undo;   // everything lives in giraphics::undo

float fov = 60.0f;

using cmd     = undo::value_command<float, std::function<void(const float&)>>;
using history = undo::stack<cmd>;

history h;
h.push(cmd("Camera/fov", 60.0f, 75.0f, [&](const float& v) { fov = v; }));

h.undo();   // fov == 60
h.redo();   // fov == 75
```

## What it gives you

| | |
|---|---|
| **Drag coalescing** | A slider dragged across 200 frames is *one* undo step, back to the pre-drag value |
| **Transactions** | RAII scope; N edits collapse into one entry with one label |
| **History scrubbing** | `jump_to(i)` moves the document anywhere in history in one call |
| **Bounded history** | `set_capacity(n)` drops the oldest entries |
| **Dirty tracking** | `mark_saved()` / `is_dirty()`, correct across undo, redo, and trimming |
| **Inspection** | `size()`, `index()`, `at(i)`, `label_at(i)` — enough to render a history panel |

## The command contract

Duck-typed, not a virtual base — commands are stored **by value** in one contiguous vector, so
there is no per-command heap allocation.

```cpp
struct MyCommand {
    void apply ();                      // required: do / redo
    void revert();                      // required: undo

    bool        merge(const MyCommand&);  // optional: coalescing
    std::string label() const;            // optional: history labels
};
```

The optional members are detected at compile time. A command without `merge()` simply never
coalesces, and costs nothing for the check.

`undo::value_command<T, Apply>` implements all four for the common "one value changed" case. Its
merge identity is a string key — two commands coalesce only when their keys match, so dragging one
slider is one entry while alternating between two sliders is two.

## Coalescing needs one signal from you

The library cannot know when a user is still holding a widget, so you tell it:

```cpp
h.begin_interaction();                    // ImGui: ImGui::IsItemActive()
h.push(...);                              // Qt:    editor still has focus
h.end_interaction();
```

Only pushes made between those calls can merge. Outside them, two edits to the same property stay
two undo steps — which is what you want for two deliberately typed values.

## Transactions

```cpp
{
    auto tx = h.scoped_transaction("Reset transform");
    h.push(setX); h.push(setY); h.push(setZ);
}   // committed here as ONE entry

h.undo();   // all three restored together
```

Nested transactions commit only when the outermost scope closes. An empty transaction leaves no
trace.

## Build

Standalone:

```bash
cmake -B build -S . && cmake --build build && ctest --test-dir build
```

In your project, via FetchContent:

```cmake
include(FetchContent)
FetchContent_Declare(undo
    GIT_REPOSITORY https://github.com/giraphics/undo-redo-framework.git
    GIT_TAG        main
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(undo)

target_link_libraries(YourTarget PRIVATE giraphics::undo)
```

Or from a local checkout:

```cmake
add_subdirectory(path/to/undo-redo-framework)
target_link_libraries(YourTarget PRIVATE giraphics::undo)
```

Being header-only, copying `include/undo/` into your tree works too — the CMake target only adds
the include path and the C++17 requirement.

## Portability

Pure C++17 standard library, no platform code, no compiler extensions. Specifically avoided:
Annex-K functions (`sprintf_s`), `#pragma warning`, `__inline`/`__forceinline`, and reliance on
MSVC's relaxed two-phase lookup — every dependent name carries its `template`/`typename`
disambiguator. Those are the exact portability traps that stop other reflection/property libraries
from compiling on clang and GCC.

CI builds and runs the test suite with **warnings as errors** on every push:

| Platform | Compiler |
|---|---|
| Ubuntu | GCC |
| Ubuntu | Clang |
| macOS | AppleClang |
| Windows | MSVC (`/W4 /permissive-`) |

`/permissive-` matters: without it MSVC accepts two-phase-lookup mistakes that clang and GCC reject,
which is exactly how a header-only library ends up quietly MSVC-only.

A second job compiles each header **on its own** in an empty translation unit, so no header can come
to depend on another having been included first.

Verified locally on Apple clang 21: zero warnings, 100 assertions passing.

## Tests

`tests/undo_tests.cpp` links **only** `giraphics::undo` — no reflection, no JSON, no UI. That is the
proof the library is genuinely standalone; please keep it that way.
