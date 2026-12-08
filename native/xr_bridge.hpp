#pragma once

#include <array>

void publish_quest_joy(unsigned hand, const std::array<float, 4> &axes,
                       const std::array<int, 3> &buttons);

void publish_quest_twist(unsigned hand, const std::array<float, 3> &linear,
                         const std::array<float, 3> &angular);
