#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>

#include "Protocol.h"

// The server's book of the limbs NPCs have lost (Protocol::NpcLimbs): what every game told of each, put together, told to the
// others as it grows and to a joiner. An NPC that comes back alive has them all again. Never saved with the session: a corpse in
// a game's own save has lost what it had. Kept free of the server's loop so it can be tested.
namespace NpcLimbs
{
	// NPCs with a limb lost at once, at most. One past it is not told on.
	inline constexpr std::size_t MAX_KEPT = 4096;

	class Book
	{
	public:
		// What of a report is news: all that is known of the NPC now, or none when nothing was new (or no room is left).
		std::optional<Protocol::NpcLimbs> Add(const Protocol::NpcLimbs& a_report)
		{
			if (a_report.Whole()) {
				return std::nullopt;  // only the server says that one is whole again
			}
			const auto it = kept.find(a_report.refId);
			if (it == kept.end()) {
				if (kept.size() >= MAX_KEPT) {
					return std::nullopt;
				}
				kept.emplace(a_report.refId, a_report);
				return a_report;
			}
			auto& known = it->second;
			if (((a_report.gone | a_report.burst) & ~(known.gone | known.burst)) == 0) {
				return std::nullopt;
			}
			// How a limb went is the word of the game that told of it first: it is off in the others by then.
			const auto fresh = static_cast<std::uint16_t>(~(known.gone | known.burst));
			known.gone |= a_report.gone & fresh;
			known.burst |= a_report.burst & fresh;
			known.alive = known.alive || a_report.alive;
			known.playerId = a_report.playerId;
			return known;
		}

		// It lives again, or another NPC has its id: whether any was kept.
		bool Forget(std::uint32_t a_refId) { return kept.erase(a_refId) != 0; }

		// What a joiner is told.
		[[nodiscard]] const std::unordered_map<std::uint32_t, Protocol::NpcLimbs>& All() const { return kept; }

		void Clear() { kept.clear(); }

	private:
		std::unordered_map<std::uint32_t, Protocol::NpcLimbs> kept;
	};
}
