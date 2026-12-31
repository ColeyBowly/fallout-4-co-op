#pragma once

#include "Protocol.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <utility>

// Whether our player is seen reaching for something: an item picked up or taken in the quick loot window, a door, a button,
// a plant. None of those opens a menu, so nothing in our status said so and friends saw our stand-in just stand there as
// things vanished in front of it. And a box looked into and closed again within the second it takes a stand-in to bend down
// was over before it was seen: our looting is told on for a moment too. The stand-in then goes through its search, down and up
// again (StandInWork). Kept free of the game so it can be tested; Party reads it for our status.
namespace ReachTell
{
	using Clock = std::chrono::steady_clock;

	// How long one reach is told: the way down (1 s, the file's own), and a moment there.
	inline constexpr auto SHOWN = std::chrono::milliseconds(1600);
	// Faster than this (units a second) they walk on: a stand-in bent over a box would slide.
	inline constexpr float WALKS = 20.0f;

	// How fast our player moves over the ground, from where they were at the last look (one a frame).
	class Pace
	{
	public:
		[[nodiscard]] float Of(float a_x, float a_y, Clock::time_point a_now)
		{
			const float seconds = std::chrono::duration<float>(a_now - when).count();
			if (seconds >= 0.05f) {
				speed = when == Clock::time_point{} ? 0.0f : std::hypot(a_x - x, a_y - y) / seconds;
				x = a_x;
				y = a_y;
				when = a_now;
			}
			return speed;
		}

	private:
		Clock::time_point when{};
		float             x = 0.0f;
		float             y = 0.0f;
		float             speed = 0.0f;
	};

	class Tell
	{
	public:
		// An item came to our player from the world or a box, or they pressed something. Any thread.
		void Reached(Clock::time_point a_now) { at.store(a_now.time_since_epoch().count(), std::memory_order_relaxed); }

		// Each status: whether they are told as reaching. a_menu: the menu kind they are in (MenuKind), told as ever.
		[[nodiscard]] bool Now(std::uint8_t a_menu, float a_speed, Clock::time_point a_now)
		{
			const auto reached = at.load(std::memory_order_relaxed);
			if (a_menu == Protocol::MenuKind::kLooting) {
				if (!looting) {
					looting = true;
					lootingFrom = a_now;
				}
				return false;  // the menu says it
			}
			const bool looted = std::exchange(looting, false);
			if (a_menu != Protocol::MenuKind::kNone || a_speed > WALKS) {
				until = {};
				seen = reached;  // walked on, or in something else: not told late
				return false;
			}
			if (looted) {
				until = lootingFrom + SHOWN;
				seen = reached;  // what they took in the menu
			}
			if (reached != seen) {
				seen = reached;
				until = (std::max)(until, Clock::time_point{ Clock::duration{ reached } } + SHOWN);
			}
			return a_now < until;
		}

		void Clear()
		{
			until = {};
			looting = false;
			seen = at.load(std::memory_order_relaxed);
		}

	private:
		std::atomic<Clock::rep> at{ 0 };
		Clock::rep              seen = 0;
		Clock::time_point       until{};
		Clock::time_point       lootingFrom{};
		bool                    looting = false;
	};
}
