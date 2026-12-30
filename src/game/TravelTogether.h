#pragma once

#include "Protocol.h"

#include <chrono>
#include <cstdint>
#include <optional>

// Fast travel as a group. A friend who fast travels tells the others as their loading screen comes (LoadingNotice.h). Those
// who stood with them are offered to go along, and holding the teleport key while a friend still loads, for whatever
// reason, waits for them to arrive: their last state until then is the place they left. Kept free of the game so it can be tested.
namespace TravelTogether
{
	using Clock = std::chrono::steady_clock;

	// Whether a friend's load is worth asking about. a_apart: how far they were from our player, none in another place.
	[[nodiscard]] inline bool Offers(std::uint8_t a_kind, std::optional<float> a_apart)
	{
		constexpr float WITH_US = 6000.0f;  // units: together, as for a quest's move (StageRules::NEAR_FRIEND)
		return a_kind == Protocol::LoadingKind::kFastTravel && a_apart && *a_apart <= WITH_US;
	}

	// Our player's wish to go where a friend is going.
	class Follow
	{
	public:
		enum class Step
		{
			kNone,
			kGo,      // they are there: the teleport goes now
			kGiveUp,  // they never arrived, or left the session
		};

		void Want(std::uint32_t a_player, Clock::time_point a_now)
		{
			player = a_player;
			since = a_now;
			there.reset();
		}

		void Reset() { player = 0; }

		// The player it waits for, or 0.
		[[nodiscard]] std::uint32_t For() const { return player; }

		// Every frame. a_here: they are in the session. a_loading: their game loads still.
		Step Frame(bool a_here, bool a_loading, Clock::time_point a_now)
		{
			if (player == 0) {
				return Step::kNone;
			}
			if (!a_here || a_now - since > LIMIT) {
				player = 0;
				return Step::kGiveUp;
			}
			if (a_loading) {
				there.reset();
				return Step::kNone;
			}
			if (!there) {
				there = a_now;
			}
			if (a_now - *there < SETTLE) {
				return Step::kNone;
			}
			player = 0;
			return Step::kGo;
		}

		static constexpr std::chrono::seconds      LIMIT{ 90 };
		static constexpr std::chrono::milliseconds SETTLE{ 1000 };  // their first states after a load can still be falling into place

	private:
		std::uint32_t                    player = 0;
		Clock::time_point                since{};
		std::optional<Clock::time_point> there;
	};
}
