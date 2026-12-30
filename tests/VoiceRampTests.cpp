#include "Test.h"

#include "game/VoiceRamp.h"

#include <cstdlib>
#include <vector>

using namespace std::chrono_literals;

TEST("VoiceRamp: a piece after silence starts at silence and rises to its own level, with no step")
{
	std::vector<std::int16_t> piece(800, 20000);
	VoiceRamp::FadeIn(piece);
	CHECK(piece[0] == 0);
	for (std::size_t i = 1; i < VoiceRamp::RAMP_SAMPLES; ++i) {
		CHECK(piece[i] >= piece[i - 1]);
		CHECK(std::abs(piece[i] - piece[i - 1]) <= 20000 / static_cast<int>(VoiceRamp::RAMP_SAMPLES) + 1);
	}
	for (std::size_t i = VoiceRamp::RAMP_SAMPLES; i < piece.size(); ++i) {
		CHECK(piece[i] == 20000);  // the rest untouched
	}
	std::vector<std::int16_t> negative(200, -32768);
	VoiceRamp::FadeIn(negative);
	CHECK(negative[0] == 0);
	CHECK(negative[VoiceRamp::RAMP_SAMPLES] == -32768);
}

TEST("VoiceRamp: a piece shorter than the ramp is faded over its own length")
{
	std::vector<std::int16_t> piece(10, 1000);
	VoiceRamp::FadeIn(piece);
	CHECK(piece[0] == 0);
	CHECK(piece[9] == 900);
	std::vector<std::int16_t> none;
	VoiceRamp::FadeIn(none);  // nothing to do, nothing read
	CHECK(none.empty());
}

TEST("VoiceRamp: the last piece before silence sinks to it, the rest of it untouched")
{
	std::vector<std::int16_t> piece(800, -20000);
	VoiceRamp::FadeOut(piece);
	CHECK(piece.back() == 0);
	CHECK(piece[800 - VoiceRamp::RAMP_SAMPLES - 1] == -20000);
	for (std::size_t i = 800 - VoiceRamp::RAMP_SAMPLES; i < piece.size(); ++i) {
		CHECK(piece[i] >= piece[i - 1]);
		CHECK(std::abs(piece[i] - piece[i - 1]) <= 20000 / static_cast<int>(VoiceRamp::RAMP_SAMPLES) + 1);
	}
	std::vector<std::int16_t> few(10, 1000);
	VoiceRamp::FadeOut(few);
	CHECK(few[0] == 900);
	CHECK(few[9] == 0);
}
