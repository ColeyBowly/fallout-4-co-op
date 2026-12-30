#pragma once

#include <array>
#include <cstdint>

// The game's tutorial boxes that come up in a fight. Each is a message of Fallout4.esm that the Tutorials quest shows once,
// as a box over the screen with an OK button. Alone the game stops behind it. In a session it doesn't: a player stood there
// being shot, unable to move, until the box was closed. In a session these are shown as the game's plain notices instead
// (the message's own box flag, taken off and put back after; nothing is saved). With bHideTutorials, like the hints.
//
// The boxes for a lock, a terminal, a bench or the workshop stay boxes: the player has just opened that, and has time.
// Free of the game, so it is unit tested; RealTime.cpp does it.
namespace TutorialBoxes
{
	inline constexpr std::uint32_t BOX = 1;  // DNAM's first bit: a box rather than a notice

	inline constexpr std::array<std::uint32_t, 10> IN_A_FIGHT{
		0x19FFB9,  // PlayerDeathMessage: "Your health is low! ..."
		0x1DF646,  // TutorialCaution01: "Enemies are currently searching for you. ..."
		0x0523AF,  // TutorialCripple01_Head: "Your head has been crippled! ..."
		0x0523B0,  // TutorialCripple01_Arm
		0x0523B1,  // TutorialCripple01_Leg
		0x0523B3,  // TutorialCripple01_Torso
		0x0523B4,  // TutorialCripple01_Arm_NoStim
		0x0523B5,  // TutorialCripple01_Leg_NoStim
		0x0523B6,  // TutorialCripple01_Torso_NoStim
		0x0523B7,  // TutorialCripple01_Head_NoStim
	};

	// Whether a message is made a notice: a plain box. One with buttons of its own (a mod's change) asks something, and stays.
	constexpr bool MakeNotice(std::uint32_t a_flags, bool a_hasButtons)
	{
		return (a_flags & BOX) != 0 && !a_hasButtons;
	}
}
