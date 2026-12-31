#include "Test.h"
#include "game/PuppetRefresh.h"

#include <array>
#include <chrono>

namespace
{
	using namespace std::chrono_literals;
	using namespace PuppetRefresh;
	constexpr auto start = Clock::time_point{} + INTERVAL;
}

TEST("puppet refresh: a group registered together spreads out and stays spread on the next round")
{
	std::array<Clock::time_point, 3 * PER_FRAME> due;
	due.fill(start);
	for (int round = 0; round < 2; ++round) {
		for (int frame = 0; frame < 3; ++frame) {
			const auto now = start + round * INTERVAL + frame * 20ms;
			Batch batch{ now };
			std::size_t taken = 0;
			for (auto& when : due) {
				if (batch.Take(when, {}, false, true)) {
					CHECK(when == now + INTERVAL);
					++taken;
				}
			}
			CHECK(taken == PER_FRAME);
		}
	}
}

TEST("puppet refresh: the deadline wins under continuous pressure, players and AI resumes never queue")
{
	auto delayed = start;
	for (const auto now : { start, start + GRACE - 1ms, start + GRACE }) {
		Batch batch{ now };
		for (std::size_t i = 0; i < PER_FRAME; ++i) {
			auto due = now;
			CHECK(batch.Take(due, {}, false, true));
		}
		auto player = start;
		CHECK(batch.Take(player, {}, false, false));
		auto climb = start;
		CHECK(!batch.Take(climb, now + 1ms, false, true));
		CHECK(batch.Take(climb, now, false, true));
		const bool overdue = now == start + GRACE;
		CHECK(batch.Take(delayed, {}, false, true) == overdue);
		CHECK(delayed == (overdue ? now + INTERVAL : start));
	}
}

TEST("puppet refresh: recheck a deferred NPC after a hold, an AI turn or replacement")
{
	Batch first{ start };
	for (std::size_t i = 0; i < PER_FRAME; ++i) {
		auto due = start;
		CHECK(first.Take(due, {}, false, true));
	}
	auto due = start;
	CHECK(!first.Take(due, {}, false, true));
	const auto later = start + 1s;
	Batch next{ later };
	CHECK(!next.Take(due, {}, true, true));
	CHECK(!next.Take(due, later + 1ms, false, true));
	CHECK(due == start);
	auto replacement = later + INTERVAL;  // the old registration was dropped
	CHECK(!next.Take(replacement, {}, false, true));
	Batch resumed{ later + 1ms };
	CHECK(resumed.Take(due, later + 1ms, false, true));
	CHECK(!resumed.Take(due, {}, false, true));
}
