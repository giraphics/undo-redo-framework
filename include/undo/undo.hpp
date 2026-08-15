#pragma once

// undo - a header-only, dependency-free undo/redo history for C++17.
//
//      #include <undo/undo.hpp>
//
//      namespace undo = giraphics::undo;   // if you prefer the short spelling
//
//      float fov = 60.f;
//      undo::stack<undo::value_command<float, std::function<void(const float&)>>> history;
//
// Everything lives in namespace giraphics::undo. See stack.hpp for the model and command.hpp for
// the command contract.

#include "command.hpp"
#include "stack.hpp"
