#include "Test.h"

#include "game/StanceTell.h"

using namespace std::chrono_literals;

namespace
{
	StanceTell::Clock::time_point T(int a_ms) { return StanceTell::Clock::time_point{} + 1h + std::chrono::milliseconds(a_ms); }
}

TEST("stance: a crouch the graph takes is told once")
{
	StanceTell::Track track;
	CHECK(StanceTell::Next(track, true, true, std::nullopt, T(0)));
	CHECK(!StanceTell::Next(track, false, true, false, T(100)));  // still on its way down
	CHECK(!StanceTell::Next(track, false, true, true, T(500)));
	CHECK(!StanceTell::Next(track, false, true, false, T(5000)));  // checked, and done with
}

TEST("stance: a refused one is told again until the graph has it, and not for ever")
{
	StanceTell::Track track;
	CHECK(StanceTell::Next(track, true, true, std::nullopt, T(0)));
	CHECK(StanceTell::Next(track, false, true, false, T(500)));
	CHECK(!StanceTell::Next(track, false, true, false, T(600)));
	CHECK(StanceTell::Next(track, false, true, false, T(1000)));
	CHECK(!StanceTell::Next(track, false, true, true, T(1500)));

	StanceTell::Track never;
	int               told = 0;
	for (int t = 0; t < 60000; t += 33) {
		told += StanceTell::Next(never, t == 0, false, true, T(t)) ? 1 : 0;
	}
	CHECK(told == 1 + StanceTell::MAX_AGAIN);
}

TEST("stance: a graph with no word of its own is told once, and a new change starts over")
{
	StanceTell::Track track;
	CHECK(StanceTell::Next(track, true, true, std::nullopt, T(0)));
	CHECK(!StanceTell::Next(track, false, true, std::nullopt, T(600)));
	CHECK(!StanceTell::Next(track, false, true, false, T(700)));
	CHECK(StanceTell::Next(track, true, false, std::nullopt, T(800)));
	CHECK(StanceTell::Next(track, false, false, true, T(1300)));
}
