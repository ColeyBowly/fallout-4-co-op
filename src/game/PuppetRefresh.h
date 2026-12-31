#pragma once

#include <chrono>
#include <cstddef>

// Mirrored NPCs often register together. Their periodic do-nothing packages are made
// by the engine one at a time (Puppets.cpp, +C69BF0). Spread those calls, never the
// initial package, a player's refresh or the return from running the actor's own AI.
namespace PuppetRefresh
{
	using Clock = std::chrono::steady_clock;
	inline constexpr auto        INTERVAL = std::chrono::seconds(2);
	inline constexpr auto        GRACE = std::chrono::milliseconds(150);
	inline constexpr std::size_t PER_FRAME = 2;

	// One batch per Tick. Leave a deferred deadline untouched on the registration
	// itself: next frame checks the live roster, holds and AI afresh. After a long
	// frame or in a very large crowd, service overdue actors even over budget.
	class Batch
	{
	public:
		explicit Batch(Clock::time_point a_now) : now(a_now) {}

		bool Take(Clock::time_point& a_due, Clock::time_point a_aiUntil, bool a_held, bool a_npc)
		{
			if (now < a_due || now < a_aiUntil || a_held) {
				return false;
			}
			if (a_npc && a_aiUntil < a_due) {
				if (taken >= PER_FRAME && now < a_due + GRACE) {
					return false;
				}
				++taken;
			}
			a_due = now + INTERVAL;
			return true;
		}

	private:
		Clock::time_point now;
		std::size_t       taken = 0;
	};
}
