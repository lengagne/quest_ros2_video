#pragma once

#include <array>

void publish_quest_joy(unsigned hand, const std::array<float, 2> &axes,
                       const std::array<int, 3> &buttons);
