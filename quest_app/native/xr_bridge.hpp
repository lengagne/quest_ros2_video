#pragma once

#include <array>

void publish_quest_joy(unsigned hand, const std::array<float, 4> &axes,
                       const std::array<int, 3> &buttons);

void publish_quest_twist(unsigned hand, const std::array<float, 3> &linear,
                         const std::array<float, 3> &angular);

enum QuestFeature : unsigned {
  QuestJoy = 1u << 0,
  QuestHeadPose = 1u << 1,
  QuestHandPose = 1u << 2,
  QuestTwist = 1u << 3,
  QuestCaptureLeft = 1u << 4,
  QuestDisplay = 1u << 5,
  QuestCaptureRight = 1u << 6,
};

bool take_quest_pose_reset(unsigned hand);
void publish_quest_pose(unsigned index, const std::array<float, 3> &position,
                        const std::array<float, 4> &orientation);
