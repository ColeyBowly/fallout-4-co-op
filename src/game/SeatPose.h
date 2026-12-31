#pragma once

#include "game/SeatMotion.h"
#include "game/WorkPose.h"

namespace SeatPose
{
	// Owned by one remote player. A file only borrows the puppet's hold and WorkPose's collision guard.
	class Pose
	{
	public:
		using Clock = SeatMotion::Clock;
		StandInSeat::Act Frame(RE::Actor* a_actor, RE::TESObjectREFR* a_target, RE::TESObjectREFR* a_in, std::uint8_t a_marker,
			const StandInSeat::Facts& a_facts, bool a_allowed, const RE::NiPoint3& a_spot, Clock::time_point a_now, WorkPose::Pose& a_work);
		void Cancel(RE::Actor* a_actor, WorkPose::Pose& a_work, bool a_keepHeld = false);
		[[nodiscard]] bool Playing() const { return track.phase != SeatMotion::Phase::kNone; }
		[[nodiscard]] std::string Describe() const;

	private:
		SeatMotion::Track track;
		RE::ObjectRefHandle seat;  // watched through the way out, after their status no longer names it
		const RE::NiAVObject* figure = nullptr;  // compared only
		RE::NiPoint3 previous{}, anchor{};
		float heading = 0;
	};
}
