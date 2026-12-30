#include "Test.h"

#include "game/VoiceMicGate.h"

#include <cmath>
#include <numbers>
#include <random>

using namespace std::chrono_literals;

namespace
{
	const VoiceMicGate::Clock::time_point T0 = VoiceMicGate::Clock::time_point{} + 1h;

	// A microphone at 20 ms a piece: a room's noise, with speech over it when told so.
	struct Mic
	{
		VoiceMicGate::Gate                gate;
		std::mt19937                      random{ 7 };
		VoiceMicGate::Clock::time_point   now = T0;
		std::uint8_t                      number = 0;
		int                               sent = 0;  // pieces
		std::vector<std::uint8_t>         last;      // the numbers of the pieces that went out with the latest one

		static float Amplitude(float a_db) { return 32768.0f * std::pow(10.0f, a_db / 20.0f); }

		std::vector<std::int16_t> Noise(float a_db)
		{
			std::normal_distribution<float> spread{ 0.0f, Amplitude(a_db) };
			std::vector<std::int16_t>       samples(VoiceSound::Samples(20));
			for (auto& sample : samples) {
				sample = static_cast<std::int16_t>(std::clamp(spread(random), -32768.0f, 32767.0f));
			}
			return samples;
		}

		bool Hear(const std::vector<std::int16_t>& a_samples)
		{
			now += 20ms;
			last.clear();
			const std::vector<std::uint8_t> piece{ ++number };
			for (const auto& out : gate.Add(piece, a_samples, now)) {
				last.push_back(out.at(0));
			}
			sent += static_cast<int>(last.size());
			return !last.empty();
		}

		// How many of a_ms of it went out.
		int Room(float a_db, int a_ms)
		{
			const int before = sent;
			for (int i = 0; i < a_ms / 20; ++i) {
				Hear(Noise(a_db));
			}
			return sent - before;
		}
	};
}

TEST("open mic: the room alone never goes out, a quiet one or a loud fan's")
{
	for (const float room : { -120.0f, -75.0f, -60.0f, -48.0f, -42.0f }) {
		Mic mic;
		mic.Room(room, 1000);  // it is learned in the first moment
		CHECK(mic.Room(room, 60000) == 0);
		CHECK(!mic.gate.OpenAt(mic.now));
	}
}

TEST("open mic: a voice opens it at once, and what came just before goes first and in order")
{
	Mic mic;
	mic.Room(-60.0f, 3000);
	CHECK(mic.sent == 0);
	CHECK(mic.Hear(mic.Noise(-25.0f)));  // within the first 20 ms piece of it
	// 200 ms of the room before it, then the piece itself, none missing between.
	CHECK(mic.last.size() == 11);
	for (std::size_t i = 1; i < mic.last.size(); ++i) {
		CHECK(static_cast<std::uint8_t>(mic.last[i - 1] + 1) == mic.last[i]);
	}
	CHECK(mic.last.back() == mic.number);
	CHECK(mic.gate.OpenAt(mic.now));
	CHECK(mic.Hear(mic.Noise(-25.0f)));
	CHECK(mic.last.size() == 1);  // from here each as it comes
}

TEST("open mic: a pause inside a sentence stays open, 400 ms after the last word it closes")
{
	Mic mic;
	mic.Room(-60.0f, 3000);
	mic.Room(-25.0f, 500);
	CHECK(mic.Room(-60.0f, 300) == 15);  // all of the pause
	mic.Room(-25.0f, 500);
	CHECK(mic.Room(-60.0f, 5000) == 19);  // under 400 ms, then nothing
	CHECK(!mic.gate.OpenAt(mic.now));
	CHECK(mic.gate.Openings() == 1);
}

TEST("open mic: a short word after a short closing loses nothing and repeats nothing")
{
	Mic mic;
	mic.Room(-60.0f, 3000);
	mic.Room(-25.0f, 200);
	mic.Room(-60.0f, 480);  // closed for 100 ms of it
	const auto before = mic.number;
	CHECK(mic.Hear(mic.Noise(-25.0f)));
	CHECK(mic.last.front() == static_cast<std::uint8_t>(before - static_cast<int>(mic.last.size()) + 2));
	CHECK(mic.last.size() < 8);  // only what had not gone out
	CHECK(mic.sent == 10 + 10 + 24 + 1);  // everything from just before the first word on
}

TEST("open mic: a key's click doesn't open it, a fan that starts does so only until it is learned")
{
	Mic mic;
	mic.Room(-60.0f, 3000);
	for (int i = 0; i < 50; ++i) {
		auto click = mic.Noise(-60.0f);
		for (std::size_t k = 60; k < 140; ++k) {  // 3 ms
			click[k] = static_cast<std::int16_t>(k % 2 ? 9000 : -9000);
		}
		CHECK(!mic.Hear(click));
		mic.Room(-60.0f, 200);
	}
	CHECK(mic.sent == 0);
	mic.Room(-42.0f, 6000);
	CHECK(mic.Room(-42.0f, 10000) == 0);
	CHECK(mic.Hear(mic.Noise(-22.0f)));  // and over the fan they are still heard
}

TEST("open mic: in the loudest room a voice still goes out, and talking on and on doesn't close it")
{
	Mic mic;
	mic.Room(-20.0f, 10000);
	CHECK(mic.gate.Opens() <= VoiceMicGate::HIGHEST);
	CHECK(mic.Hear(mic.Noise(-20.0f)));

	// Ten seconds of syllables, 200 ms on and 60 ms off.
	Mic talker;
	talker.Room(-55.0f, 2000);
	talker.Hear(talker.Noise(-24.0f));
	const int before = talker.sent;
	int       pieces = 0;
	for (int i = 0; i < 38; ++i) {
		talker.Room(-24.0f, 200);
		talker.Room(-50.0f, 60);
		pieces += 13;
	}
	CHECK(talker.sent - before == pieces);
}

TEST("open mic: started again, it is closed and holds nothing of before")
{
	Mic mic;
	mic.Room(-60.0f, 3000);
	mic.Room(-25.0f, 100);
	mic.gate.Restart();
	CHECK(!mic.gate.OpenAt(mic.now));
	CHECK(!mic.Hear(mic.Noise(-60.0f)));
	CHECK(mic.Hear(mic.Noise(-25.0f)));
	CHECK(mic.last.size() == 2);
	// Pieces too short or empty to measure are kept with the rest, and don't break it.
	mic.gate.Restart();
	CHECK(!mic.Hear({}));
	CHECK(!mic.Hear(std::vector<std::int16_t>(100, 20000)));
}
