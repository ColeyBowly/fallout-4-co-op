#pragma once

#include "Protocol.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Limbs shot off and heads burst show in every game (rules in src/game/LimbRules.h): an NPC that was hit or died here is looked
// at for a few seconds, what it lost is told (kReportLimbs), and what the session tells (kLimbs) is taken off our copy with the
// engine's own Dismember, gore and all, or none of it when the player's game shows no gore.
//
// Main thread only, but for Watch.
namespace Limbs
{
	// An NPC was hit here, or died (any thread; its form ID in our game).
	void Watch(std::uint32_t a_local);

	// Every frame while welcomed, in the world and out of the opening.
	void Frame();

	std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	// The session's word about one NPC.
	void Apply(const Protocol::NpcLimbs& a_limbs);

	// A new spawn goes by this id: what an earlier one lost is not its.
	void Forget(std::uint32_t a_id);

	void OnGameLoaded();
	void Reset();

	std::string Describe();

	// Dev: limbs [<refHex> | cut <refHex> <limb 0-15> [burst]].
	std::string Command(std::string_view a_args);
}
