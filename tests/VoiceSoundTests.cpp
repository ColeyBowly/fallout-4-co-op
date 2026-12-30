#include "Test.h"

#include "game/VoicePlace.h"
#include "game/VoiceSound.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <numbers>

using VoiceSound::BLOCK;
using VoiceSound::Place;
using VoiceSound::Samples;
using VoiceSound::Talker;

namespace
{
	constexpr float PI = std::numbers::pi_v<float>;

	std::vector<std::int16_t> Tone(float a_hz, int a_ms, float a_level = 0.5f)
	{
		std::vector<std::int16_t> samples(Samples(a_ms));
		for (std::size_t i = 0; i < samples.size(); ++i) {
			samples[i] = static_cast<std::int16_t>(32767.0f * a_level * std::sin(2.0f * PI * a_hz * static_cast<float>(i) / VoiceSound::RATE));
		}
		return samples;
	}

	// Like speech: a buzz at a voice's pitch with a few formants, in syllables of 180 ms and pauses of 60 ms.
	std::vector<std::int16_t> Speech(int a_ms, float a_level = 0.35f)
	{
		std::vector<std::int16_t> samples(Samples(a_ms));
		double                    phase = 0.0;
		for (std::size_t i = 0; i < samples.size(); ++i) {
			const double t = static_cast<double>(i) / VoiceSound::RATE;
			const double pitch = 120.0 + 25.0 * std::sin(2.0 * PI * 0.7 * t);
			phase += pitch / VoiceSound::RATE;
			double sum = 0.0;
			for (int h = 1; h <= 40; ++h) {
				const double hz = pitch * h;
				const double shift = 150.0 * std::sin(2.0 * PI * 1.9 * t);
				const auto   peak = [&](double a_at, double a_wide, double a_gain) { return a_gain * std::exp(-std::pow((hz - a_at) / a_wide, 2.0)); };
				sum += (peak(550.0 + shift, 200.0, 1.0) + peak(1500.0 - shift, 300.0, 0.5) + peak(2600.0, 400.0, 0.3) + peak(4000.0, 700.0, 0.12)) * std::sin(2.0 * PI * h * phase);
			}
			const double in = std::fmod(t, 0.24);
			const double loud = in < 0.18 ? std::pow(std::sin(PI * in / 0.18), 0.5) : 0.0;
			samples[i] = static_cast<std::int16_t>(std::clamp(sum * loud * a_level * 0.45, -1.0, 1.0) * 32767.0);
		}
		return samples;
	}

	struct Sound
	{
		std::vector<float> left;
		std::vector<float> right;

		static float Rms(const std::vector<float>& a_ear, std::size_t a_from, std::size_t a_to)
		{
			double sum = 0.0;
			for (std::size_t i = a_from; i < a_to; ++i) {
				sum += static_cast<double>(a_ear[i]) * a_ear[i];
			}
			return static_cast<float>(std::sqrt(sum / static_cast<double>(a_to - a_from)));
		}
		float Left(int a_fromMs, int a_toMs) const { return Rms(left, Samples(a_fromMs), Samples(a_toMs)); }
		float Right(int a_fromMs, int a_toMs) const { return Rms(right, Samples(a_fromMs), Samples(a_toMs)); }

		float Peak() const
		{
			float peak = 0.0f;
			for (const auto& ear : { left, right }) {
				for (const float sample : ear) {
					peak = (std::max)(peak, std::abs(sample));
				}
			}
			return peak;
		}

		// The sharpest bend between samples: a click is one, whatever plays.
		float Sharpest() const
		{
			float sharpest = 0.0f;
			for (const auto& ear : { left, right }) {
				for (std::size_t i = 2; i < ear.size(); ++i) {
					sharpest = (std::max)(sharpest, std::abs(ear[i] - 2.0f * ear[i - 1] + ear[i - 2]));
				}
			}
			return sharpest;
		}
	};

	// Plays a voice that comes in 20 ms pieces as it would from a friend, for a_ms, a_place told what it is now before each 10 ms.
	Sound Play(std::span<const std::int16_t> a_voice, int a_ms, const std::function<Place(int)>& a_place, Talker* a_talker = nullptr)
	{
		Talker                             own;
		auto&                              talker = a_talker ? *a_talker : own;
		Sound                              sound;
		std::size_t                        given = 0;
		std::array<float, BLOCK * 2>       mix{};
		for (int ms = 0; ms < a_ms; ms += 10) {
			if (ms % 20 == 0 && given < a_voice.size()) {
				const auto count = (std::min)(Samples(20), a_voice.size() - given);
				talker.Push(a_voice.subspan(given, count));
				given += count;
			}
			talker.SetPlace(a_place(ms));
			mix.fill(0.0f);
			talker.Render(mix);
			for (std::size_t i = 0; i < BLOCK; ++i) {
				sound.left.push_back(static_cast<float>(VoiceSound::ToSample(mix[i * 2])) / 32767.0f);
				sound.right.push_back(static_cast<float>(VoiceSound::ToSample(mix[i * 2 + 1])) / 32767.0f);
			}
		}
		return sound;
	}

	std::function<Place(int)> Still(const Place& a_place)
	{
		return [a_place](int) { return a_place; };
	}

	float Db(float a_ratio) { return 20.0f * std::log10((std::max)(a_ratio, 1e-9f)); }
}

TEST("voice sound: plain, a voice comes out as it went in, the same in both ears")
{
	const auto tone = Tone(500.0f, 1000);
	const auto sound = Play(tone, 1200, Still({}));
	CHECK(std::abs(Db(sound.Left(300, 900) / (0.5f / std::numbers::sqrt2_v<float>))) < 0.2f);
	CHECK(sound.left == sound.right);
	CHECK(sound.Left(0, 60) == 0.0f);  // held back at its start until there are 80 ms of it
	CHECK(sound.Left(1150, 1200) < 1e-4f);
}

TEST("voice sound: to a side it is louder in that ear, never gone from the other, and as loud in all")
{
	const auto tone = Tone(500.0f, 1000);
	for (const float side : { -1.0f, -0.5f, 0.0f, 0.3f, 1.0f }) {
		const auto  sound = Play(tone, 1000, Still({ .side = side }));
		const float left = sound.Left(300, 900);
		const float right = sound.Right(300, 900);
		CHECK(std::abs(Db(std::sqrt((left * left + right * right) / 2.0f) / (0.5f / std::numbers::sqrt2_v<float>))) < 0.3f);
		CHECK(std::abs(Db(left / right)) < 13.0f);
		if (side != 0.0f) {
			CHECK((right > left) == (side > 0.0f));
		}
	}
	const auto most = Play(tone, 1000, Still({ .side = 1.0f }));
	CHECK(Db(most.Right(300, 900) / most.Left(300, 900)) > 10.0f);
}

TEST("voice sound: behind us it is a little duller and quieter, through a wall more so")
{
	const auto loss = [](float a_hz, const Place& a_place) {
		const auto tone = Tone(a_hz, 1000);
		return Db(Play(tone, 1000, Still(a_place)).Left(300, 900) / Play(tone, 1000, Still({})).Left(300, 900));
	};
	const Place behind{ .behind = 1.0f };
	const Place wall{ .wall = 1.0f };
	CHECK(loss(300.0f, behind) > -2.5f && loss(300.0f, behind) < -1.5f);
	CHECK(loss(6000.0f, behind) < -4.0f);
	CHECK(loss(300.0f, wall) > -4.0f && loss(300.0f, wall) < -2.5f);
	CHECK(loss(3000.0f, wall) < -15.0f);
	CHECK(loss(300.0f, { .wall = 0.5f }) > loss(300.0f, wall));
}

TEST("voice sound: a radio call has no low and no high tones, the same in both ears, and is quieter than a voice beside us")
{
	const Place radio{ .nearby = 0.0f, .side = 1.0f, .radio = 1.0f };
	const auto  level = [&](float a_hz) { return Play(Tone(a_hz, 1000, 0.1f), 1000, Still(radio)).Left(300, 900); };
	CHECK(Db(level(100.0f) / level(1200.0f)) < -15.0f);
	CHECK(Db(level(7000.0f) / level(1200.0f)) < -15.0f);
	const auto speech = Speech(3000);
	const auto call = Play(speech, 3000, Still(radio));
	const auto beside = Play(speech, 3000, Still({}));
	CHECK(call.left == call.right);
	const float under = Db(call.Left(500, 2900) / beside.Left(500, 2900));
	CHECK(under < -2.0f && under > -10.0f);
	CHECK(call.Peak() < 0.26f);  // it is pressed into its limit
	// However quietly they speak, it is closer to that level than their voice is.
	const auto quiet = Speech(3000, 0.05f);
	CHECK(Db(Play(quiet, 3000, Still(radio)).Left(500, 2900) / call.Left(500, 2900)) > Db(0.05f / 0.35f) + 3.0f);
}

TEST("voice sound: the radio opens and closes with a breath of noise, quietly, and a voice beside us with none")
{
	const std::vector<std::int16_t> silence(Samples(600), 0);
	const auto                      call = Play(silence, 1500, Still({ .nearby = 0.0f, .radio = 1.0f }));
	CHECK(call.Left(0, 60) > 0.001f);
	CHECK(call.Left(200, 600) < 1e-4f);
	CHECK(call.Left(680, 1200) > 0.001f);  // its end, 250 ms after the last of the voice
	CHECK(call.Left(1200, 1500) < 1e-4f);
	CHECK(call.Peak() < 0.05f);  // -26 dB
	CHECK(Play(silence, 1500, Still({})).Peak() == 0.0f);
	// Voice chat turned down turns it down too.
	CHECK(Play(silence, 1500, Still({ .nearby = 0.0f, .radio = 1.0f, .volume = 0.0f })).Peak() == 0.0f);
}

TEST("voice sound: turning the head, a wall, the radio and the volume never click")
{
	const auto  tone = Tone(400.0f, 4000, 0.3f);
	const float smooth = Play(tone, 3900, Still({})).Sharpest();
	const auto  worst = [&](const Place& a_one, const Place& a_other) {
		// From one to the other and back every 100 ms, the hardest it can be asked.
		return Play(tone, 3900, [&](int a_ms) { return a_ms / 100 % 2 ? a_one : a_other; }).Sharpest();
	};
	CHECK(worst({ .side = -1.0f }, { .side = 1.0f }) < smooth * 2.0f);
	CHECK(worst({ .side = -0.3f, .behind = 1.0f }, { .side = 0.3f }) < smooth * 2.0f);
	CHECK(worst({ .wall = 1.0f }, {}) < smooth * 2.0f);
	CHECK(worst({ .volume = 0.0f }, {}) < smooth * 2.0f);
	CHECK(worst({ .nearby = 0.0f }, {}) < smooth * 2.0f);
	CHECK(worst({ .nearby = 0.0f, .radio = 1.0f }, {}) < smooth * 3.0f);
	// Against a jump, which the same measure finds.
	auto jump = Play(tone, 3900, Still({}));
	for (std::size_t i = Samples(2000); i < jump.left.size(); ++i) {
		jump.left[i] *= 0.3f;
	}
	jump.left[Samples(2000)] += 0.1f;
	CHECK(jump.Sharpest() > smooth * 5.0f);
}

TEST("voice sound: a voice that begins, ends or runs dry in the middle does so without a click")
{
	const auto  tone = Tone(400.0f, 3000, 0.3f);
	const float smooth = Play(tone, 2900, Still({})).Sharpest();
	Talker      talker;
	Sound       sound;
	std::size_t given = 0;
	std::array<float, BLOCK * 2> mix{};
	for (int ms = 0; ms < 3000; ms += 10) {
		const bool stalled = (ms >= 1000 && ms < 1160) || ms >= 2000;  // a late piece, then the end
		if (ms % 20 == 0 && !stalled) {
			talker.Push(std::span{ tone }.subspan(given, Samples(20)));
			given += Samples(20);
		}
		mix.fill(0.0f);
		talker.Render(mix);
		for (std::size_t i = 0; i < BLOCK; ++i) {
			sound.left.push_back(mix[i * 2]);
			sound.right.push_back(mix[i * 2 + 1]);
		}
	}
	CHECK(sound.Sharpest() < smooth * 2.0f);
	CHECK(talker.Count().starts == 1);
	CHECK(talker.Count().underruns == 1);
	CHECK(!talker.Active());
	CHECK(sound.Left(2500, 3000) < 1e-6f);
}

TEST("voice sound: a word shorter than the start's wait is still played, whole")
{
	Talker     talker;
	const auto tone = Tone(500.0f, 40);
	auto       sound = Play(tone, 600, Still({}), &talker);
	CHECK(sound.Left(0, 180) == 0.0f);
	CHECK(sound.Left(180, 220) > 0.25f);
	CHECK(sound.Left(230, 600) < 1e-4f);
	CHECK(!talker.Active());
}

TEST("voice sound: a device that takes 80 ms at once as it starts, and pieces that come at 60 frames a second, don't run it dry")
{
	Talker                       talker;
	const auto                   speech = Speech(6000);
	std::size_t                  given = 0;
	std::array<float, BLOCK * 2> mix{};
	int                          rendered = -80;
	for (int frame = 0; frame < 350; ++frame) {
		const int ms = frame * 50 / 3;
		if (static_cast<std::size_t>(ms) * 24 >= given) {
			talker.Push(std::span{ speech }.subspan(given, Samples(20)));
			given += Samples(20);
		}
		for (; rendered <= ms; rendered += 10) {
			talker.Render(mix);
		}
	}
	CHECK(talker.Count().starts == 1);
	CHECK(talker.Count().underruns == 0);
	CHECK(talker.Count().skipped == 0);
}

TEST("voice sound: far behind after a stall, pauses are passed over, and past a second what is old, with no click")
{
	// A second of the friend's voice comes at once.
	Talker     talker;
	const auto speech = Speech(900);
	talker.Push(speech);
	const auto sound = Play({}, 300, Still({}), &talker);
	CHECK(talker.Count().skipped > 0);

	Talker     stalled;
	const auto tone = Tone(400.0f, 5000, 0.3f);
	stalled.Push(tone);
	const auto caught = Play({}, 1000, Still({}), &stalled);
	CHECK(stalled.Count().skipped > 300);
	CHECK(!stalled.Active() || stalled.Waiting() == 0);
	CHECK(caught.Sharpest() < Play(tone, 900, Still({})).Sharpest() * 2.0f);
	CHECK(sound.Peak() > 0.1f);

	// Told to stop, it fades out in its next 10 ms and is done.
	Talker stopped;
	stopped.Push(tone);
	Play({}, 200, Still({}), &stopped);
	stopped.Stop();
	const auto end = Play({}, 400, Still({}), &stopped);
	CHECK(end.Left(20, 400) < 1e-4f);
	CHECK(!stopped.Active());
}

TEST("voice sound: loud voices together, or turned up to 200 %, bend instead of clipping")
{
	const auto loud = Play(Speech(2000, 1.0f), 2000, Still({ .side = 1.0f, .volume = 2.0f }));
	CHECK(loud.Peak() <= 1.0f);
	std::size_t flat = 0;  // samples cut off at the top, side by side
	for (std::size_t i = 1; i < loud.right.size(); ++i) {
		flat += std::abs(loud.right[i]) > 0.9999f && loud.right[i] == loud.right[i - 1];
	}
	CHECK(flat < 5);
	CHECK(VoiceSound::ToSample(0.5f) == 16383);
	CHECK(VoiceSound::ToSample(-0.5f) == -16383);
	CHECK(VoiceSound::ToSample(100.0f) > 32600);
	CHECK(VoiceSound::ToSample(-1e9f) >= -32767);
}

// Writes what the tests above measure as wav files, to be looked at or listened to: only when F4MP_VOICE_WAVS names a folder. A
// voice in it as speech.wav (24 kHz, mono, 16 bits) is used instead of the made one.
TEST("voice sound: samples for the ear, when asked for")
{
	char*       folder = nullptr;
	std::size_t length = 0;
#ifdef _WIN32
	if (_dupenv_s(&folder, &length, "F4MP_VOICE_WAVS") != 0 || !folder) {
		return;
	}
#else
	return;
#endif
	const std::filesystem::path out{ folder };
	std::free(folder);
	auto voice = Speech(12000);
	if (std::ifstream file{ out / "speech.wav", std::ios::binary }; file) {
		std::vector<char> bytes{ std::istreambuf_iterator<char>{ file }, {} };
		voice.assign((bytes.size() - 44) / 2, 0);
		std::memcpy(voice.data(), bytes.data() + 44, voice.size() * 2);
	}
	const int  ms = static_cast<int>(voice.size() * 1000 / VoiceSound::SAMPLE_RATE);
	const auto write = [&](const char* a_name, const std::function<Place(int)>& a_place) {
		const auto                sound = Play(voice, ms + 600, a_place);
		std::vector<std::int16_t> samples;
		for (std::size_t i = 0; i < sound.left.size(); ++i) {
			samples.push_back(static_cast<std::int16_t>(sound.left[i] * 32767.0f));
			samples.push_back(static_cast<std::int16_t>(sound.right[i] * 32767.0f));
		}
		std::ofstream file{ out / a_name, std::ios::binary };
		const auto    number = [&](std::uint32_t a_value, int a_bytes) { file.write(reinterpret_cast<const char*>(&a_value), a_bytes); };
		const auto    size = static_cast<std::uint32_t>(samples.size() * 2);
		file.write("RIFF", 4);
		number(size + 36, 4);
		file.write("WAVEfmt ", 8);
		number(16, 4);
		number(1, 2);
		number(2, 2);
		number(VoiceSound::SAMPLE_RATE, 4);
		number(VoiceSound::SAMPLE_RATE * 4, 4);
		number(4, 2);
		number(16, 2);
		file.write("data", 4);
		number(size, 4);
		file.write(reinterpret_cast<const char*>(samples.data()), size);
	};
	const auto share = [ms](int a_ms) { return static_cast<float>(a_ms) / static_cast<float>(ms); };
	write("1-plain.wav", Still({}));
	write("2-round-us.wav", [&](int a_ms) {
		const float turn = 2.0f * PI * share(a_ms);
		return Place{ .side = std::sin(turn), .behind = (std::max)(-std::cos(turn), 0.0f) };
	});
	write("3-head-shaken.wav", [](int a_ms) { return Place{ .side = a_ms / 300 % 2 ? 1.0f : -1.0f }; });
	write("4-wall-every-2s.wav", [](int a_ms) { return Place{ .nearby = 0.9f, .wall = a_ms / 2000 % 2 ? 1.0f : 0.0f }; });
	write("5-radio.wav", Still({ .nearby = 0.0f, .radio = 1.0f }));
	VoicePlace::Radio radio;
	write("6-walking-away-and-back.wav", [&](int a_ms) {
		const float meters = 70.0f * std::sin(PI * share(a_ms));
		const float nearby = VoicePlace::Nearby(meters, 60.0f);
		const bool  call = radio.Update(true, nearby, VoicePlace::Clock::time_point{} + std::chrono::milliseconds{ a_ms });
		return Place{ .nearby = nearby, .radio = call ? 1.0f : 0.0f };
	});
	write("7-turned-up-200.wav", Still({ .side = 0.5f, .volume = 2.0f }));
}
