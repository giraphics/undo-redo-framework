// Tests for the undo library. Links ONLY undo::undo - no reflection, no JSON, no UI. That is the
// proof the library is genuinely standalone, so please keep it that way.
//
// No test framework on purpose: a zero-dependency library should be testable without pulling in a
// dependency to test it.

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include <undo/undo.hpp>

// Most users will do exactly this.
namespace undo = giraphics::undo;

namespace {

int g_failures = 0;
int g_checks   = 0;

void check(bool condition, const char* what, int line)
{
    ++g_checks;
    if (!condition)
    {
        ++g_failures;
        std::printf("  FAIL (line %d): %s\n", line, what);
    }
}

#define CHECK(cond) check((cond), #cond, __LINE__)

// The command type a property editor would actually use: a float behind a setter, keyed by path.
using set_fn = std::function<void(const float&)>;
using cmd    = undo::value_command<float, set_fn>;
using history = undo::stack<cmd>;

cmd edit(const std::string& key, float before, float after, float& target)
{
    return cmd(key, before, after, [&target](const float& v) { target = v; });
}

// A command with no merge(), to prove the detection idiom degrades gracefully.
struct plain_cmd
{
    int* target;
    int  before;
    int  after;

    void apply () { *target = after;  }
    void revert() { *target = before; }
};

static_assert(undo::has_merge_v<cmd>,        "value_command must be mergeable");
static_assert(!undo::has_merge_v<plain_cmd>, "plain_cmd has no merge(), detection is wrong");
static_assert(undo::has_label_v<cmd>,        "value_command must expose a label");
static_assert(!undo::has_label_v<plain_cmd>, "plain_cmd has no label(), detection is wrong");

//--------------------------------------------------------------------------------------------

void test_push_undo_redo()
{
    std::printf("push / undo / redo\n");

    float  fov = 60.f;
    history h;

    CHECK(!h.can_undo());
    CHECK(!h.can_redo());

    h.push(edit("fov", 60.f, 75.f, fov));
    CHECK(fov == 75.f);          // push applies
    CHECK(h.size() == 1);
    CHECK(h.index() == 1);
    CHECK(h.can_undo());
    CHECK(!h.can_redo());

    CHECK(h.undo());
    CHECK(fov == 60.f);          // exact restore
    CHECK(h.index() == 0);
    CHECK(h.can_redo());

    CHECK(h.redo());
    CHECK(fov == 75.f);
    CHECK(h.index() == 1);

    CHECK(!h.redo());            // nothing left
    CHECK(h.undo());
    CHECK(!h.undo());            // nothing left
    CHECK(fov == 60.f);
}

void test_push_applied_does_not_reapply()
{
    std::printf("push_applied\n");

    float  fov = 60.f;
    history h;

    // Immediate-mode pattern: the widget already wrote the value.
    fov = 90.f;
    h.push_applied(edit("fov", 60.f, 90.f, fov));

    CHECK(fov == 90.f);
    CHECK(h.size() == 1);
    CHECK(h.undo());
    CHECK(fov == 60.f);
}

void test_drag_coalescing()
{
    std::printf("drag coalescing\n");

    float  fov = 60.f;
    history h;

    // One drag: many frames, one history entry, and undo returns to the PRE-DRAG value.
    h.begin_interaction();
    h.push(edit("fov", 60.f, 61.f, fov));
    h.push(edit("fov", 61.f, 68.f, fov));
    h.push(edit("fov", 68.f, 75.f, fov));
    h.end_interaction();

    CHECK(fov == 75.f);
    CHECK(h.size() == 1);
    CHECK(h.undo());
    CHECK(fov == 60.f);          // not 68.f - the whole drag is one step
}

void test_no_coalescing_across_keys_or_outside_interaction()
{
    std::printf("coalescing boundaries\n");

    float  fov  = 60.f;
    float  near = 0.1f;
    history h;

    // Different keys must not merge even while the interaction flag is up.
    h.begin_interaction();
    h.push(edit("fov",  60.f, 70.f, fov));
    h.push(edit("near", 0.1f, 0.5f, near));
    h.end_interaction();
    CHECK(h.size() == 2);

    // Outside an interaction, consecutive edits to the SAME key stay separate - two deliberate
    // typed values should be two undo steps.
    history h2;
    float v = 0.f;
    h2.push(edit("fov", 0.f, 1.f, v));
    h2.push(edit("fov", 1.f, 2.f, v));
    CHECK(h2.size() == 2);
}

void test_transaction_collapses()
{
    std::printf("transactions\n");

    float x = 1.f, y = 2.f, z = 3.f;
    history h;

    {
        auto tx = h.scoped_transaction("Reset transform");
        h.push(edit("x", 1.f, 0.f, x));
        h.push(edit("y", 2.f, 0.f, y));
        h.push(edit("z", 3.f, 0.f, z));
    }

    CHECK(h.size() == 1);
    CHECK(h.label_at(0) == "Reset transform");
    CHECK(x == 0.f && y == 0.f && z == 0.f);

    CHECK(h.undo());
    CHECK(x == 1.f && y == 2.f && z == 3.f);   // all three restored by one undo

    CHECK(h.redo());
    CHECK(x == 0.f && y == 0.f && z == 0.f);
}

void test_nested_and_empty_transactions()
{
    std::printf("nested / empty transactions\n");

    float x = 1.f, y = 2.f;
    history h;

    {
        auto outer = h.scoped_transaction("outer");
        h.push(edit("x", 1.f, 9.f, x));
        {
            auto inner = h.scoped_transaction("inner");
            h.push(edit("y", 2.f, 8.f, y));
        }
        CHECK(h.size() == 0);   // nothing committed until the OUTER scope closes
    }
    CHECK(h.size() == 1);
    CHECK(h.undo());
    CHECK(x == 1.f && y == 2.f);

    // An empty transaction must leave no trace, or every no-op interaction pollutes the history.
    const std::size_t before = h.size();
    {
        auto tx = h.scoped_transaction("nothing happened");
    }
    CHECK(h.size() == before);
}

void test_capacity_drops_oldest()
{
    std::printf("bounded history\n");

    float  v = 0.f;
    history h(3);

    for (int i = 0; i < 5; ++i)
        h.push(edit("v", static_cast<float>(i), static_cast<float>(i + 1), v));

    CHECK(v == 5.f);
    CHECK(h.size() == 3);        // capped
    CHECK(h.index() == 3);

    // Only the last three steps remain undoable: 5->4->3->2, and then no further.
    CHECK(h.undo()); CHECK(v == 4.f);
    CHECK(h.undo()); CHECK(v == 3.f);
    CHECK(h.undo()); CHECK(v == 2.f);
    CHECK(!h.undo());
    CHECK(v == 2.f);             // the first two steps are gone, not silently reapplied
}

void test_jump_to()
{
    std::printf("history scrubbing\n");

    float  v = 0.f;
    history h;
    for (int i = 0; i < 5; ++i)
        h.push(edit("v", static_cast<float>(i), static_cast<float>(i + 1), v));

    CHECK(h.size() == 5);
    CHECK(v == 5.f);

    CHECK(h.jump_to(0));
    CHECK(v == 0.f);
    CHECK(h.index() == 0);

    CHECK(h.jump_to(3));
    CHECK(v == 3.f);
    CHECK(h.index() == 3);

    CHECK(h.jump_to(5));
    CHECK(v == 5.f);

    CHECK(!h.jump_to(6));        // out of range
    CHECK(v == 5.f);             // and nothing moved
}

void test_push_discards_redo_tail()
{
    std::printf("redo tail discarded on new edit\n");

    float  v = 0.f;
    history h;
    h.push(edit("v", 0.f, 1.f, v));
    h.push(edit("v", 1.f, 2.f, v));
    h.push(edit("v", 2.f, 3.f, v));

    CHECK(h.undo());
    CHECK(h.undo());
    CHECK(v == 1.f);
    CHECK(h.size() == 3);
    CHECK(h.can_redo());

    h.push(edit("v", 1.f, 42.f, v));
    CHECK(v == 42.f);
    CHECK(h.size() == 2);        // the two-entry tail was discarded
    CHECK(!h.can_redo());
}

void test_dirty_tracking()
{
    std::printf("dirty tracking\n");

    float  v = 0.f;
    history h;

    CHECK(!h.is_dirty());

    h.push(edit("v", 0.f, 1.f, v));
    CHECK(h.is_dirty());

    h.mark_saved();
    CHECK(!h.is_dirty());

    h.push(edit("v", 1.f, 2.f, v));
    CHECK(h.is_dirty());

    // Undoing back to the saved point reports clean again.
    CHECK(h.undo());
    CHECK(!h.is_dirty());

    // Redoing away from it is dirty once more.
    CHECK(h.redo());
    CHECK(h.is_dirty());
}

void test_dirty_when_saved_point_is_discarded()
{
    std::printf("dirty when the saved point is unreachable\n");

    // Saved point lost to the redo tail.
    {
        float  v = 0.f;
        history h;
        h.push(edit("v", 0.f, 1.f, v));
        h.push(edit("v", 1.f, 2.f, v));
        h.mark_saved();              // saved at index 2
        CHECK(h.undo());             // now at index 1
        h.push(edit("v", 1.f, 9.f, v));   // discards the tail containing index 2
        CHECK(h.is_dirty());         // that saved state can never be returned to
    }

    // Trimming that does NOT lose the saved point. Dropping entry 0 renumbers position 1 to
    // position 0, and that position still holds the saved state, so clean must still be reportable.
    {
        float  v = 0.f;
        history h(2);
        h.push(edit("v", 0.f, 1.f, v));
        h.mark_saved();              // the saved document is v == 1
        h.push(edit("v", 1.f, 2.f, v));
        h.push(edit("v", 2.f, 3.f, v));   // trims entry 0
        CHECK(h.is_dirty());
        CHECK(h.jump_to(0));
        CHECK(v == 1.f);             // still exactly the saved document
        CHECK(!h.is_dirty());
    }

    // Trimming that DOES lose it: saved with an empty history, then entries scroll past that point.
    {
        float  v = 0.f;
        history h(2);
        h.mark_saved();              // the saved document is v == 0
        h.push(edit("v", 0.f, 1.f, v));
        h.push(edit("v", 1.f, 2.f, v));
        h.push(edit("v", 2.f, 3.f, v));   // trims entry 0; position 0 now means v == 1
        CHECK(h.is_dirty());
        CHECK(h.jump_to(0));
        CHECK(v == 1.f);             // the saved v == 0 is unreachable forever
        CHECK(h.is_dirty());         // so clean must never be claimed again
    }
}

void test_non_mergeable_command_type()
{
    std::printf("command type without merge()\n");

    int n = 0;
    undo::stack<plain_cmd> h;

    h.begin_interaction();           // even with the flag up, nothing can coalesce
    h.push(plain_cmd{&n, 0, 1});
    h.push(plain_cmd{&n, 1, 2});
    h.end_interaction();

    CHECK(n == 2);
    CHECK(h.size() == 2);
    CHECK(h.undo());
    CHECK(n == 1);
    CHECK(h.label_at(0).empty());    // no label() on this type, and that is fine
}

void test_clear()
{
    std::printf("clear\n");

    float  v = 0.f;
    history h;
    h.push(edit("v", 0.f, 1.f, v));
    h.mark_saved();
    h.push(edit("v", 1.f, 2.f, v));

    h.clear();
    CHECK(h.size() == 0);
    CHECK(h.index() == 0);
    CHECK(!h.can_undo());
    CHECK(!h.can_redo());
    CHECK(!h.is_dirty());
    CHECK(v == 2.f);                 // clear forgets history, it does not revert the document
}

}  // namespace

int main()
{
    test_push_undo_redo();
    test_push_applied_does_not_reapply();
    test_drag_coalescing();
    test_no_coalescing_across_keys_or_outside_interaction();
    test_transaction_collapses();
    test_nested_and_empty_transactions();
    test_capacity_drops_oldest();
    test_jump_to();
    test_push_discards_redo_tail();
    test_dirty_tracking();
    test_dirty_when_saved_point_is_discarded();
    test_non_mergeable_command_type();
    test_clear();

    std::printf("\n%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
