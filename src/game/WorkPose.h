#pragma once

#include "game/StandInWork.h"
#include "game/TogetherPose.h"

#include <string_view>

namespace RE
{
	class Actor;
	class bhkCharacterController;
	class NiAVObject;
	class NiPoint3;
}

// Plays what StandInWork and NpcWork name on a figure: a friend's stand-in at a workbench, our copy of an NPC at its work spot.
// Main thread, once a frame while it is loaded.
namespace WorkPose
{
	class Pose
	{
	public:
		// a_spot: where it stands in the game it is run by. It is kept right there meanwhile. a_now: seconds.
		// a_free: nothing holds the one it is run by there, so walking on ends it (a reach, StandInWork::Facts::free).
		void Frame(RE::Actor* a_actor, const StandInWork::Files& a_files, bool a_ready, bool a_still, const RE::NiPoint3& a_spot, float a_now, bool a_free = false);

		// The figure is let go to its own AI: at once out of what plays. Only for one that is still there.
		void End(RE::Actor* a_actor);

		[[nodiscard]] bool             On() const { return track.On(); }
		[[nodiscard]] std::string_view What() const { return track.What(); }
		[[nodiscard]] std::uint32_t    Begun() const { return track.Begun(); }

		// Shared with SeatPose while it plays a file on this figure in place of Frame.
		void Rest(RE::Actor* a_actor, bool a_on);

	private:
		StandInWork::Track                track;
		TogetherPose::StopAgain           stop;            // a file that came in late
		const RE::NiAVObject*             figure = nullptr;  // its 3D (only compared)
		const RE::bhkCharacterController* body = nullptr;  // its controller, told to stay out of it (only compared)
	};
}
