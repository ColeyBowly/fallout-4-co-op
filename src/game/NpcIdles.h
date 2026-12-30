#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace RE
{
	class Actor;
}

// The idles the engine is asked to play on actors, seen at the two functions they all go through (36 callers of the one: idle
// markers, packages, scenes, scripts, spoken lines; 33 of the other), and the same played on our copies (NpcIdleRules.h).
namespace NpcIdles
{
	// At plugin load. False when 1.11.240's code isn't there (another plugin's patch): NPCs' idles aren't shared then.
	bool Install();

	struct Seen
	{
		std::uint32_t actor = 0;  // its form ID here
		std::uint32_t idle = 0;   // 0: stopped
	};
	// What began and stopped on actors other than our player since the last call, oldest first, without what we played. Main thread.
	[[nodiscard]] std::vector<Seen> Take();

	// On a copy. Main thread.
	bool Play(RE::Actor* a_copy, std::uint32_t a_idle);
	void Stop(RE::Actor* a_copy);
}
