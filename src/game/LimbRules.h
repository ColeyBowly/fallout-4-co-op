#pragma once

#include "Protocol.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

// Limbs shot off and heads burst, in every game (Limbs.cpp runs this; free of the game, so it can be tested).
//
// The engine rolls for it as a hit lands, in the game where it lands, so a raider lost its head for the player who shot it and
// lay whole in every other game. The engine keeps what an actor has lost in the actor's own data (ExtraDismemberedLimbs: a bit a
// limb for one that is gone, another for one that burst), so an NPC that was just hit, or that just died, is looked at a moment
// after, and what is new is told. The other games take the same limb off their copy with the engine's own Dismember.
namespace LimbRules
{
	using Clock = std::chrono::steady_clock;

	// The engine's own names of the limbs a bit can say (BGSBodyPartDefs::LIMB_ENUM; the table at +2F06C40), for Dismember.
	inline constexpr std::array<const char*, 16> NAMES{ "Torso", "Head1", "Eye", "LookAt", "Fly Grab", "Head2", "LeftArm1", "LeftArm2", "RightArm1", "RightArm2",
		"LeftLeg1", "LeftLeg2", "LeftLeg3", "RightLeg1", "RightLeg2", "RightLeg3" };
	inline constexpr std::size_t TORSO = 0;

	constexpr auto WATCH_FOR = std::chrono::seconds(3);       // after a hit or a death
	constexpr auto LOOK_EVERY = std::chrono::milliseconds(100);
	constexpr auto TRY_AGAIN = std::chrono::seconds(2);
	constexpr std::uint32_t TRIES = 3;  // a race's own rules can keep a limb on (a creature with no such part)

	struct Lost
	{
		std::uint16_t gone = 0;
		std::uint16_t burst = 0;

		[[nodiscard]] constexpr std::uint16_t Off() const { return gone | burst; }

		bool operator==(const Lost&) const = default;
	};

	// Whether a limb lost by a living NPC is told. One of a race that breaks in pieces (the robots) is not: theirs mend, and
	// nothing would put the limb back on the copy.
	constexpr bool Tells(bool a_dead, bool a_breaksInPieces)
	{
		return a_dead || !a_breaksInPieces;
	}

	// Whether our copy may lose what the session says: once it lies dead as well, or when the NPC lived on without it (a ghoul).
	constexpr bool Applies(bool a_deadHere, bool a_livedOn, bool a_breaksInPieces)
	{
		return a_deadHere || (a_livedOn && !a_breaksInPieces);
	}

	struct Cut
	{
		std::size_t limb = 0;
		bool        burst = false;

		bool operator==(const Cut&) const = default;
	};

	// What our copy still has and the session's has not. The torso last: a body that burst has no limbs left to take off.
	inline std::vector<Cut> Missing(const Lost& a_session, const Lost& a_here, std::uint16_t a_refused = 0)
	{
		std::vector<Cut> cuts;
		const auto       wanted = static_cast<std::uint16_t>(a_session.Off() & ~a_here.Off() & ~a_refused);
		for (std::size_t i = 1; i <= NAMES.size(); ++i) {
			const auto limb = i % NAMES.size();
			if ((wanted >> limb) & 1) {
				cuts.push_back({ limb, ((a_session.burst >> limb) & 1) != 0 });
			}
		}
		return cuts;
	}

	// What the session knows of each NPC, by the id it goes by there.
	class Book
	{
	public:
		struct Entry
		{
			Lost              lost;
			bool              livedOn = false;
			std::uint16_t     refused = 0;  // of them, those our copy won't lose
			std::uint32_t     tries = 0;
			Clock::time_point nextTry{};
		};

		// Our NPC as it is: what to tell, all it has lost, when a limb is off that the session doesn't know of.
		std::optional<Protocol::NpcLimbs> Look(std::uint32_t a_id, const Lost& a_here, bool a_dead)
		{
			if (a_here.Off() == 0) {
				return std::nullopt;
			}
			const auto it = known.find(a_id);
			if (it != known.end() && (a_here.Off() & ~it->second.lost.Off()) == 0) {
				return std::nullopt;
			}
			auto& entry = it != known.end() ? it->second : known[a_id];
			entry.lost.gone |= a_here.gone;
			entry.lost.burst |= a_here.burst;
			entry.livedOn = entry.livedOn || !a_dead;
			return Protocol::NpcLimbs{ .refId = a_id, .gone = a_here.gone, .burst = a_here.burst, .alive = !a_dead };
		}

		// The session's word. Whole: it lives again, and nothing is known of it.
		void Heard(const Protocol::NpcLimbs& a_limbs)
		{
			if (a_limbs.Whole()) {
				known.erase(a_limbs.refId);
				return;
			}
			auto& entry = known[a_limbs.refId];
			entry.lost.gone |= a_limbs.gone;
			entry.lost.burst |= a_limbs.burst;
			entry.livedOn = entry.livedOn || a_limbs.alive;
			entry.tries = 0;
			entry.nextTry = {};
		}

		// What to take off our copy now. Those still on after TRIES tries are left on for good.
		std::vector<Cut> Try(std::uint32_t a_id, const Lost& a_here, Clock::time_point a_now)
		{
			const auto it = known.find(a_id);
			if (it == known.end() || a_now < it->second.nextTry) {
				return {};
			}
			auto& entry = it->second;
			auto  cuts = Missing(entry.lost, a_here, entry.refused);
			if (cuts.empty()) {
				return {};
			}
			if (entry.tries >= TRIES) {
				entry.refused |= static_cast<std::uint16_t>(entry.lost.Off() & ~a_here.Off());
				entry.tries = 0;
				return {};
			}
			++entry.tries;
			entry.nextTry = a_now + TRY_AGAIN;
			return cuts;
		}

		// Whether anything is left to do for it, told by the ids alone.
		[[nodiscard]] const std::unordered_map<std::uint32_t, Entry>& All() const { return known; }

		// A save was loaded: our copies are others now.
		void Afresh()
		{
			for (auto& [id, entry] : known) {
				entry.refused = 0;
				entry.tries = 0;
				entry.nextTry = {};
			}
		}

		void Forget(std::uint32_t a_id) { known.erase(a_id); }

		void Clear() { known.clear(); }

	private:
		std::unordered_map<std::uint32_t, Entry> known;
	};
}
