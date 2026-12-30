#pragma once

#include "Protocol.h"
#include "game/PlacingRules.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

// The mines a player has laid, seen by the others. A mine lies in the game of whoever laid it, alone; its blast was shared, but a
// friend walked into it without ever having seen it. So each game tells which mines of ours lie where, and the others hang the
// mine's model there (PlacingPreview): no reference, nothing to trip, nothing in a save. Free of the game.
namespace LaidMineRules
{
	using Clock = std::chrono::steady_clock;

	constexpr auto  RESTS = std::chrono::seconds(4);     // lying still this long: a mine. A grenade has gone off by then, and is seen as it flies
	constexpr float MOVED = 2.0f;                        // units: it was moved
	constexpr auto  AGAIN = std::chrono::seconds(10);    // said again while any lies, for whoever joined since
	constexpr auto  SILENCE = std::chrono::seconds(25);  // two of those missed: they are gone, or their game is

	// One of ours that lies now. handle: tells it from the others.
	struct Seen
	{
		std::uint32_t       handle = 0;
		Protocol::LaidMine  mine;
	};

	class Teller
	{
	public:
		// What to tell, reliably, if anything. A few times a second, with all of ours.
		[[nodiscard]] std::optional<Protocol::LaidMines> Take(const std::vector<Seen>& a_seen, Clock::time_point a_now)
		{
			std::erase_if(lying, [&](const auto& a_one) { return std::ranges::none_of(a_seen, [&](const Seen& a_mine) { return a_mine.handle == a_one.first; }); });
			for (const auto& seen : a_seen) {
				const auto [it, fresh] = lying.try_emplace(seen.handle, Lying{ seen.mine, a_now });
				if (!fresh && (it->second.mine.base != seen.mine.base || PlacingRules::Apart(it->second.mine.position, seen.mine.position) > MOVED)) {
					it->second = { seen.mine, a_now };
				}
			}
			std::vector<std::pair<Clock::time_point, Protocol::LaidMine>> still;
			for (const auto& [handle, one] : lying) {
				if (a_now - one.since >= RESTS && Protocol::IsSaneLaidMine(one.mine)) {
					still.emplace_back(one.since, one.mine);
				}
			}
			std::ranges::stable_sort(still, std::greater{}, [](const auto& a_one) { return a_one.first; });  // the newest, when there are too many
			Protocol::LaidMines now;
			for (std::size_t i = 0; i < std::min(still.size(), Protocol::MAX_LAID_MINES); ++i) {
				now.mines.push_back(still[i].second);
			}
			if (now.mines == said.mines && (now.mines.empty() || a_now - saidAt < AGAIN)) {
				return std::nullopt;
			}
			said = now;
			saidAt = a_now;
			return now;
		}

		// Another session, or none: nobody there was told.
		void Forget()
		{
			lying.clear();
			said = {};
		}

	private:
		struct Lying
		{
			Protocol::LaidMine mine;
			Clock::time_point  since{};
		};
		std::map<std::uint32_t, Lying> lying;
		Protocol::LaidMines            said;
		Clock::time_point              saidAt{};
	};

	// The others' mines.
	class Shown
	{
	public:
		void Hear(const Protocol::LaidMines& a_word, Clock::time_point a_now)
		{
			if (a_word.mines.empty()) {
				players.erase(a_word.playerId);
			} else {
				players[a_word.playerId] = { a_word.mines, a_now };
			}
		}

		// As what PlacingPreview shows. slot: from 1 (0 is the piece its player holds in workshop mode).
		[[nodiscard]] std::vector<PlacingRules::View> Now(Clock::time_point a_now) const
		{
			std::vector<PlacingRules::View> out;
			for (const auto& [player, theirs] : players) {
				if (a_now - theirs.heardAt >= SILENCE) {
					continue;
				}
				for (std::size_t i = 0; i < theirs.mines.size(); ++i) {
					const auto& mine = theirs.mines[i];
					out.push_back({ .playerId = player, .slot = static_cast<std::uint32_t>(i + 1), .base = mine.base, .cell = mine.cell, .worldspace = mine.worldspace,
						.pose = { mine.position, mine.rotation }, .fade = 1.0f });
				}
			}
			return out;
		}

		void Left(std::uint32_t a_player) { players.erase(a_player); }
		void Clear() { players.clear(); }

	private:
		struct Theirs
		{
			std::vector<Protocol::LaidMine> mines;
			Clock::time_point               heardAt{};
		};
		std::map<std::uint32_t, Theirs> players;
	};
}
