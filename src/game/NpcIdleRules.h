#pragma once

#include "Protocol.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

// The idles NPCs play besides walking, fighting and sitting: thinking, looking through a shop's wares, cowering, hands up, a
// radstag grazing. A copy runs no AI, so it stood still through all of them. The game that runs the NPC sees each one the engine
// is asked for (NpcIdles.cpp) and tells it, and the others play the same idle on their copies. Free of the game.
namespace NpcIdleRules
{
	using Clock = std::chrono::steady_clock;

	// ---- the game that runs the NPC ----------------------------------------------------------------------------

	// One seen in our game, oldest first. idle 0: stopped.
	struct Seen
	{
		std::uint32_t ref = 0;  // the NPC's session id
		std::uint32_t idle = 0;
	};

	// Whether an idle asked for is told at all. What the engine makes as it runs (the lips of a spoken line, our own files) names
	// nothing in another game, and one played on two actors is a kill move or a grab (KillMoves.h, PlayerGrabs.h).
	constexpr bool Tells(std::uint32_t a_idle, bool a_began, bool a_onAnother) { return a_began && !a_onAnother && Protocol::IsDataFileForm(a_idle); }

	class Teller
	{
	public:
		static constexpr std::size_t MOST_A_SECOND = 12;  // from one game; a full market has about one
		static constexpr std::size_t MOST = 1024;         // NPCs whose last idle is remembered

		// What to send of what was seen since the last call.
		std::vector<Protocol::NpcIdle> Take(const std::vector<Seen>& a_seen, Clock::time_point a_now)
		{
			if (a_now - since >= std::chrono::seconds(1)) {
				since = a_now;
				sent = 0;
			}
			std::vector<Protocol::NpcIdle> out;
			for (std::size_t i = 0; i < a_seen.size(); ++i) {
				const auto& seen = a_seen[i];
				if (seen.idle == 0) {
					// The engine stops the last one before each next, and stops many that never were: only one told, and not
					// followed by another at once.
					bool next = false;
					for (std::size_t j = i + 1; j < a_seen.size() && !next; ++j) {
						next = a_seen[j].ref == seen.ref && a_seen[j].idle != 0;
					}
					if (next || told.erase(seen.ref) == 0) {
						continue;
					}
				} else if (sent >= MOST_A_SECOND) {
					++left;
					continue;
				} else if (told.size() < MOST || told.contains(seen.ref)) {
					told[seen.ref] = seen.idle;
				}
				++sent;
				out.push_back({ 0, seen.ref, seen.idle });
			}
			return out;
		}

		// Our game doesn't run it any more, or it is gone.
		void Forget(std::uint32_t a_ref) { told.erase(a_ref); }
		void Clear() { told.clear(); }
		[[nodiscard]] std::uint32_t Left() const { return left; }  // not told: too many in one second

	private:
		std::unordered_map<std::uint32_t, std::uint32_t> told;
		Clock::time_point                                since{};
		std::size_t                                      sent = 0;
		std::uint32_t                                    left = 0;
	};

	// ---- the other games ---------------------------------------------------------------------------------------

	// Our copy of the NPC this frame.
	struct Copy
	{
		const void* figure = nullptr;  // its 3D, none while it isn't loaded
		bool        ready = false;     // free to play it: alive, up, at no work spot of ours, in no scene or talk here
		bool        walks = false;     // its owner's copy goes somewhere
		bool        itself = false;    // this game's own script began the same one on it just now
	};

	enum class Do : std::uint8_t
	{
		kNothing,
		kPlay,
		kStop,
	};

	class Copies
	{
	public:
		static constexpr std::size_t MOST = 1024;
		static constexpr auto        LATE = std::chrono::seconds(3);     // a figure that couldn't play it by then lets it be
		static constexpr auto        STALE = std::chrono::minutes(10);  // one told before its figure was here: hands up lasts, a shrug doesn't matter
		static constexpr auto        SETS_OFF = std::chrono::milliseconds(1500);  // walking this long after it began: over (some idles allow a step)

		void On(std::uint32_t a_ref, std::uint32_t a_idle, Clock::time_point a_now)
		{
			const auto it = told.find(a_ref);
			if (a_idle == 0) {
				if (it != told.end()) {
					if (it->second.played) {
						it->second.stops = true;
					} else {
						told.erase(it);
					}
				}
				return;
			}
			if (it == told.end() && told.size() >= MOST) {
				std::erase_if(told, [&](const auto& a_one) { return a_now - a_one.second.at > STALE; });
				if (told.size() >= MOST) {
					return;
				}
			}
			told[a_ref] = { .idle = a_idle, .at = a_now };
		}

		// Once a frame for each copy: what to do with IdleOf(a_ref).
		Do Step(std::uint32_t a_ref, const Copy& a_copy, Clock::time_point a_now)
		{
			const auto it = told.find(a_ref);
			if (it == told.end() || !a_copy.figure) {
				return Do::kNothing;
			}
			auto& one = it->second;
			if (one.stops) {
				const bool on = one.played == a_copy.figure;
				told.erase(it);
				return on ? Do::kStop : Do::kNothing;
			}
			const auto age = a_now - one.at;
			if ((a_copy.walks && age > SETS_OFF) || (age > STALE && one.played != a_copy.figure)) {
				told.erase(it);  // over with it; Puppets ends whatever holds the figure as it walks
				return Do::kNothing;
			}
			if (one.played == a_copy.figure) {
				return Do::kNothing;
			}
			if (a_copy.itself) {
				one.played = a_copy.figure;
				return Do::kNothing;
			}
			if (!one.waits) {
				one.waits = a_now;  // the first frame of this figure
			}
			if (a_copy.ready) {
				one.played = a_copy.figure;
				one.waits.reset();
				return Do::kPlay;
			}
			if (a_now - *one.waits > LATE) {
				told.erase(it);
			}
			return Do::kNothing;
		}

		[[nodiscard]] std::uint32_t IdleOf(std::uint32_t a_ref) const
		{
			const auto it = told.find(a_ref);
			return it != told.end() ? it->second.idle : 0;
		}

		// Whether what it was told is what we began on this figure, and nobody has ended since.
		[[nodiscard]] bool PlaysOn(std::uint32_t a_ref, const void* a_figure) const
		{
			const auto it = told.find(a_ref);
			return a_figure && it != told.end() && it->second.played == a_figure;
		}

		// Our game runs it now, or it is dead.
		void Forget(std::uint32_t a_ref) { told.erase(a_ref); }
		void Clear() { told.clear(); }
		[[nodiscard]] std::size_t Size() const { return told.size(); }

	private:
		struct Told
		{
			std::uint32_t                    idle = 0;
			Clock::time_point                at{};
			const void*                      played = nullptr;  // the figure it was played on
			std::optional<Clock::time_point> waits;             // a figure can't play it yet, since then
			bool                             stops = false;
		};
		std::unordered_map<std::uint32_t, Told> told;
	};
}
