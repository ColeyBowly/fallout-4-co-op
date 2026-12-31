#pragma once

#include "Protocol.h"

#include <cstdint>
#include <string>
#include <vector>

// Carries out SceneFollow: tells the others how far the shared quests' scenes are whose NPCs our game runs, and brings our
// copy of a scene to where another game had it once we run its NPCs. All on the main thread.
namespace SceneSync
{
	// Each frame in a session with the game going on: what to tell, reliably.
	[[nodiscard]] std::vector<Protocol::ScenePhase> Frame();

	void Hear(const Protocol::ScenePhase& a_word);

	// Dev (scenes of <scene>): a scene as this game has it, and why it is followed or not.
	[[nodiscard]] std::string Describe(std::uint32_t a_scene);

	// Another world, or the session ended.
	void Reset();
}
