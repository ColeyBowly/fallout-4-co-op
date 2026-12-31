#pragma once

#include <chrono>
#include <optional>

// A puppet's crouch, told until its graph has it. "sneakStart" and "sneakStop" went out once, as its friend's state changed, and a
// graph that was busy just then (a draw, a landing, a get-up, a search of a box) refused it: the stand-in then walked upright
// beside a crouched friend, or crouched on after they stood up, until they changed again. The graph says whether it sneaks
// itself (its own output, IsSneaking); while that is not what its friend does, it is told again a few times. Kept free of the
// game so it can be tested.
namespace StanceTell
{
	using Clock = std::chrono::steady_clock;

	// A crouch takes this long to show in the graph's own word: not asked sooner.
	inline constexpr auto CHECK_AFTER = std::chrono::milliseconds(500);
	// Times it is told again for one change. A graph that never says it sneaks (a creature's, one in a pose of ours) is left.
	inline constexpr int MAX_AGAIN = 6;

	struct Track  // per puppet
	{
		Clock::time_point checkAt{};  // none: nothing to check
		int               again = 0;
	};

	// Each update. a_changed: its friend crouched or stood up just now (or it is told anew for another reason); a_wanted: whether they
	// crouch; a_says: what its graph says, none when it has no such word. Whether to tell it now.
	[[nodiscard]] inline bool Next(Track& a_track, bool a_changed, bool a_wanted, std::optional<bool> a_says, Clock::time_point a_now)
	{
		if (a_changed) {
			a_track = { a_now + CHECK_AFTER, 0 };
			return true;
		}
		if (a_track.checkAt == Clock::time_point{} || a_now < a_track.checkAt) {
			return false;
		}
		if (!a_says || *a_says == a_wanted || a_track.again >= MAX_AGAIN) {
			a_track.checkAt = {};
			return false;
		}
		++a_track.again;
		a_track.checkAt = a_now + CHECK_AFTER;
		return true;
	}
}
