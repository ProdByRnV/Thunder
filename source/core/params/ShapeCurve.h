#pragma once

#include "Enums.h"

#include <array>
#include <cstddef>

// The Shape module's drawn shape (PRD FR-SHAPE-005): the level over one cycle
// as points joined by lines that can be bent. It belongs to the sound like a
// parameter value (it travels in ParamSnapshot), but hosts don't see it: the
// switch `shapeCustom` chooses between it and the six built-in shapes.

namespace thunder::params
{

struct ShapeCurve
{
    static constexpr int kMinPoints = 2;
    static constexpr int kMaxPoints = 32;

    struct Point
    {
        float at = 0.0f;    // where in the cycle, 0 … 1
        float level = 1.0f; // 0 (silent) … 1 (full)

        // How the line from this point to the next is bent: 0 is straight, +1
        // moves at once and settles, −1 waits and then moves. Either way it
        // only ever moves towards the next point.
        float bend = 0.0f;
    };

    // In order of `at`; the first is at 0 and the last at 1. Two points at the
    // same place make a step. New instances duck on the beat and are back by
    // the middle of the cycle.
    int count = 3;
    std::array<Point, kMaxPoints> points{{{0.0f, 0.0f, 0.6f}, {0.5f, 1.0f, 0.0f}, {1.0f, 1.0f, 0.0f}}};

    // Whether the points are in order, in range and finite.
    bool isValid() const noexcept;

    bool operator== (const ShapeCurve& other) const noexcept;

    // The level at `phase` (0 … 1), before Depth and Smooth.
    float levelAt (double phase) const noexcept;

    // How far along a bent line is at `t` (both 0 … 1), and the area under it
    // from 0 to `t`.
    static double bent (double bend, double t) noexcept;
    static double bentArea (double bend, double t) noexcept;

    // ---- Drawing. Everything stays in order and in range; positions and
    // levels are kept in steps of 1/10000, so text holds them exactly.

    // A new point, or −1 when there is no room. On a line it doesn't bend the rest.
    int add (float at, float level) noexcept;

    // The first and last point can't be removed.
    bool remove (int index) noexcept;

    // Between its neighbours; the first and last stay at the ends.
    void move (int index, float at, float level) noexcept;

    void setBend (int index, float bend) noexcept;

    // The line from `index` on passes through `level` at its middle. Nothing
    // happens on a level line.
    void bendThrough (int index, float level) noexcept;

    // One of the built-in shapes, to draw on from.
    static ShapeCurve from (ShapeType shape) noexcept;
};

} // namespace thunder::params
