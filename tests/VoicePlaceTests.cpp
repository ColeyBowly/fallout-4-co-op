#include "Test.h"

#include "game/VoicePlace.h"

#include <cmath>

using namespace std::chrono_literals;

namespace
{
	const VoicePlace::Clock::time_point T0 = VoicePlace::Clock::time_point{} + 1h;

	bool Near(float a_a, float a_b) { return std::abs(a_a - a_b) < 0.01f; }
}

TEST("voice place: full within 8 m, fading to nothing at the range")
{
	CHECK(VoicePlace::Nearby(0.0f, 60.0f) == 1.0f);
	CHECK(VoicePlace::Nearby(8.0f, 60.0f) == 1.0f);
	CHECK(Near(VoicePlace::Nearby(34.0f, 60.0f), 0.5f));
	CHECK(VoicePlace::Nearby(60.0f, 60.0f) == 0.0f);
	CHECK(VoicePlace::Nearby(500.0f, 60.0f) == 0.0f);
	CHECK(VoicePlace::Nearby(8.0f, 5.0f) == 1.0f);  // a range inside the full 8 m: a meter past them
	CHECK(VoicePlace::Nearby(9.0f, 5.0f) == 0.0f);
}

TEST("voice place: a friend to the right is to the right, whichever way we look, and behind us behind")
{
	const VoicePlace::Vec ear{ 1000.0f, 2000.0f, 100.0f };
	const VoicePlace::Vec north{ 0.0f, 1.0f, 0.0f };
	const VoicePlace::Vec east{ 1.0f, 0.0f, 0.0f };
	const VoicePlace::Vec eastOf{ 1700.0f, 2000.0f, 100.0f };
	const auto            right = VoicePlace::BearingOf(ear, north, eastOf);
	CHECK(Near(right.side, 1.0f) && Near(right.behind, 0.0f));
	const auto ahead = VoicePlace::BearingOf(ear, east, eastOf);
	CHECK(Near(ahead.side, 0.0f) && Near(ahead.behind, 0.0f));
	const auto left = VoicePlace::BearingOf(ear, { 0.0f, -1.0f, 0.0f }, eastOf);
	CHECK(Near(left.side, -1.0f) && Near(left.behind, 0.0f));
	const auto behind = VoicePlace::BearingOf(ear, { -1.0f, 0.0f, 0.0f }, eastOf);
	CHECK(Near(behind.side, 0.0f) && Near(behind.behind, 1.0f));
	// Looking down at the ground beside us, the same way round.
	const auto down = VoicePlace::BearingOf(ear, { 0.0f, 0.3f, -0.95f }, eastOf);
	CHECK(Near(down.side, 1.0f));
	// Two floors above: hardly to a side.
	CHECK(VoicePlace::BearingOf(ear, north, { 1100.0f, 2000.0f, 800.0f }).side < 0.2f);
}

TEST("voice place: somebody on top of us, or a camera looking straight down, is in the middle")
{
	const VoicePlace::Vec ear{};
	CHECK(std::abs(VoicePlace::BearingOf(ear, { 0.0f, 1.0f, 0.0f }, { 7.0f, 0.0f, 0.0f }).side) <= 0.11f);
	const auto same = VoicePlace::BearingOf(ear, { 0.0f, 1.0f, 0.0f }, ear);
	CHECK(same.side == 0.0f && same.behind == 0.0f);
	const auto down = VoicePlace::BearingOf(ear, { 0.0f, 0.0f, -1.0f }, { 700.0f, 0.0f, 0.0f });
	CHECK(down.side == 0.0f && down.behind == 0.0f);
	const auto none = VoicePlace::BearingOf(ear, { std::nanf(""), 1.0f, 0.0f }, { 700.0f, 0.0f, 0.0f });
	CHECK(none.side == 0.0f && none.behind == 0.0f);
}

TEST("voice place: the radio takes over near the range's end and keeps it until well inside")
{
	VoicePlace::Radio radio;
	const auto        at = [](float a_meters) { return VoicePlace::Nearby(a_meters, 60.0f); };
	CHECK(!radio.Update(true, at(20.0f), T0));
	CHECK(!radio.Update(true, at(50.0f), T0 + 2s));
	CHECK(radio.Update(true, at(53.0f), T0 + 4s));
	CHECK(radio.Update(true, at(50.0f), T0 + 8s));  // back over the edge: still the radio
	CHECK(radio.Update(true, at(43.0f), T0 + 12s));
	CHECK(!radio.Update(true, at(41.0f), T0 + 16s));
}

TEST("voice place: walking along the edge, or a door between two places, doesn't switch the radio to and fro")
{
	VoicePlace::Radio radio;
	int               changes = 0;
	bool              was = radio.Update(true, VoicePlace::Nearby(49.0f, 60.0f), T0);
	for (int i = 1; i < 6000; ++i) {  // a minute at 100 fps, 6 m to and fro each second
		const float meters = 49.0f + 6.0f * std::sin(static_cast<float>(i) * 0.0628f);
		const bool  now = radio.Update(true, VoicePlace::Nearby(meters, 60.0f), T0 + i * 10ms);
		changes += now != was;
		was = now;
	}
	CHECK(changes == 1);

	VoicePlace::Radio door;
	was = door.Update(true, 1.0f, T0);
	changes = 0;
	for (int i = 1; i < 60; ++i) {  // in and out of a door ten times in 3 s
		const bool now = door.Update(i / 3 % 2 == 0, 1.0f, T0 + i * 50ms);
		changes += now != was;
		was = now;
	}
	CHECK(changes <= 2);
	// Heard for the first time, it is what it is at once.
	VoicePlace::Radio other;
	CHECK(other.Update(false, 0.0f, T0));
}

TEST("voice place: buildings, doors and the ground dull a voice, people and furniture don't")
{
	CHECK(VoicePlace::Dulls(1) && VoicePlace::Dulls(2) && VoicePlace::Dulls(3) && VoicePlace::Dulls(13) && VoicePlace::Dulls(17));
	CHECK(!VoicePlace::Dulls(8) && !VoicePlace::Dulls(30) && !VoicePlace::Dulls(9) && !VoicePlace::Dulls(4) && !VoicePlace::Dulls(26) && !VoicePlace::Dulls(12));
	CHECK(VoicePlace::WallOf(false, true, true) == 0.0f);  // the mouth is in sight
	CHECK(VoicePlace::WallOf(true, false, true) == 0.5f);
	CHECK(VoicePlace::WallOf(true, true, true) == 1.0f);
}
