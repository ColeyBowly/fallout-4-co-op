#pragma once

#include "Protocol.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

// A quest's scene goes on where it was when another game takes its people over. Kept free of the game so it can be tested
// (tests/SceneFollowTests.cpp); SceneSync does what it says.
//
// A scene of a shared quest starts in every game, but only the game that runs its NPCs plays it: the others' copies have no AI,
// so the scene there stands in its first phase. When those NPCs leave the area round the player whose game ran them and another
// player is still near, that player's game takes them over, and sent them back to the start of its own copy: on the walk from
// Concord to Sanctuary, Preston's people turned round and walked back towards Concord.
//
// So the game that runs an NPC of a scene tells the others which phase the scene is in, and when it is over. They keep the
// latest word on each scene, and use it once their own game runs one of its NPCs: a copy that is over is stopped, one that is
// behind is moved on to that phase, and one that never started here (the walk is several scenes, each starting the next)
// starts there. Never back: whoever is further is right, so two games that each run some of a scene's NPCs keep together.
namespace SceneFollow
{
	using Clock = std::chrono::steady_clock;

	constexpr auto        EVERY = std::chrono::seconds(1);        // the scenes are looked at this often
	constexpr auto        AGAIN = std::chrono::seconds(10);       // a scene that goes on is told again, for whoever joined since
	constexpr auto        ENDED_HERE = std::chrono::seconds(15);  // a word sent before the others heard ours was over starts it no more
	constexpr std::size_t MOST = 64;                              // words kept

	// A scene as our game has it. phase: the one it is in, or is about to be moved to.
	struct Ours
	{
		bool          running = false;  // its quest
		bool          active = false;
		std::uint16_t phase = 0;
		bool          played = false;  // our game runs one of its NPCs
	};

	struct Seen
	{
		std::uint32_t scene = 0;
		std::uint16_t phase = 0;
	};

	struct Act
	{
		enum class Kind : std::uint8_t
		{
			kStop,
			kMove,
			kStart
		};
		Kind          kind = Kind::kStop;
		std::uint32_t scene = 0;
		std::uint16_t phase = 0;

		friend bool operator==(const Act&, const Act&) = default;
	};

	class Book
	{
	public:
		// Every EVERY, before Apply. a_playing: the scenes that go on here with an NPC our game runs in them. a_ours: a scene as
		// it is now. A scene whose NPCs we no longer run is told no more, whatever becomes of it here: only one that ended with
		// them still ours is over (a load or a long trip ends or leaves scenes too).
		template <class F>
		[[nodiscard]] std::vector<Protocol::ScenePhase> Tell(const std::vector<Seen>& a_playing, F&& a_ours, Clock::time_point a_now)
		{
			std::vector<Protocol::ScenePhase> out;
			for (auto it = told.begin(); it != told.end();) {
				if (std::ranges::any_of(a_playing, [&](const Seen& a_seen) { return a_seen.scene == it->first; })) {
					++it;
					continue;
				}
				const Ours ours = a_ours(it->first);
				if (ours.running && !ours.active && ours.played) {
					out.push_back({ .scene = it->first, .phase = it->second.phase, .over = true });
					ended[it->first] = { it->second.phase, a_now };
				}
				it = told.erase(it);
			}
			for (const auto& seen : a_playing) {
				const auto [it, fresh] = told.try_emplace(seen.scene, Told{ seen.phase, a_now });
				if (fresh || it->second.phase != seen.phase || a_now - it->second.at >= AGAIN) {
					it->second = { seen.phase, a_now };
					out.push_back({ .scene = seen.scene, .phase = seen.phase });
				}
			}
			std::erase_if(ended, [&](const auto& a_one) { return a_now - a_one.second.at >= ENDED_HERE; });
			return out;
		}

		void Hear(const Protocol::ScenePhase& a_word, Clock::time_point a_now)
		{
			if (const auto it = ended.find(a_word.scene); !a_word.over && it != ended.end() && a_now - it->second.at < ENDED_HERE && a_word.phase <= it->second.phase) {
				return;
			}
			if (words.size() >= MOST && !words.contains(a_word.scene)) {
				words.erase(std::ranges::min_element(words, {}, [](const auto& a_one) { return a_one.second.at; }));
			}
			words[a_word.scene] = { a_word.phase, a_word.over, a_now };
		}

		// What to do with our copies now, each once; the ones to stop come first, as one scene ends by starting the next.
		template <class F>
		[[nodiscard]] std::vector<Act> Apply(F&& a_ours)
		{
			std::vector<Act> out;
			for (auto it = words.begin(); it != words.end();) {
				const auto& [scene, word] = *it;
				const Ours ours = a_ours(scene);
				if (word.over ? !ours.active : ours.active && ours.phase >= word.phase) {
					it = words.erase(it);  // as far as they are, or further
					continue;
				}
				if (!ours.running || !ours.played) {
					++it;
					continue;
				}
				out.push_back({ word.over ? Act::Kind::kStop : ours.active ? Act::Kind::kMove : Act::Kind::kStart, scene, word.phase });
				it = words.erase(it);
			}
			std::ranges::stable_sort(out, {}, &Act::kind);
			return out;
		}

		// Another world, or no session.
		void Clear()
		{
			told.clear();
			ended.clear();
			words.clear();
		}

	private:
		struct Told
		{
			std::uint16_t     phase = 0;
			Clock::time_point at{};
		};
		struct Word
		{
			std::uint16_t     phase = 0;
			bool              over = false;
			Clock::time_point at{};
		};
		std::map<std::uint32_t, Told> told;   // by us, still going on
		std::map<std::uint32_t, Told> ended;  // by us, lately
		std::map<std::uint32_t, Word> words;  // theirs, not used yet
	};
}
