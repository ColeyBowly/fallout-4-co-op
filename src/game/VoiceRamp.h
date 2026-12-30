#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>

// A friend's voice starting from silence (VoiceSound's Talker): the device had run out of what to play, either because they
// began to talk or because their next piece came late (an underrun mid-word). The piece's first sample was played
// straight after silence, a step the speaker turns into a click; with a piece every 20-40 ms and a late one now and
// then, a friend talking (or an open mic) clicked over and over. The first RAMP of such a piece now fades in, and the last
// one before silence fades out. Kept free of the game so it can be tested.
namespace VoiceRamp
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	inline constexpr std::size_t RAMP_SAMPLES = 96;  // 4 ms at 24 kHz: no click, too short to hear as a fade
	// Pieces handed to the device and none of them played for this long: the device is gone (unplugged, or its driver
	// restarted), and Windows never says they are done. A new one is opened then.
	inline constexpr auto STUCK_AFTER = 2s;

	constexpr bool Stuck(std::size_t a_queued, Clock::duration a_sincePlayed)
	{
		return a_queued != 0 && a_sincePlayed >= STUCK_AFTER;
	}

	// Fades the first samples in, from silence to their own level.
	inline void FadeIn(std::span<std::int16_t> a_samples, std::size_t a_ramp = RAMP_SAMPLES)
	{
		const std::size_t n = a_samples.size() < a_ramp ? a_samples.size() : a_ramp;
		for (std::size_t i = 0; i < n; ++i) {
			a_samples[i] = static_cast<std::int16_t>(static_cast<std::int32_t>(a_samples[i]) * static_cast<std::int32_t>(i) / static_cast<std::int32_t>(n));
		}
	}

	// And the last samples out, to silence: there is nothing after them.
	inline void FadeOut(std::span<std::int16_t> a_samples, std::size_t a_ramp = RAMP_SAMPLES)
	{
		const std::size_t n = a_samples.size() < a_ramp ? a_samples.size() : a_ramp;
		for (std::size_t i = 0; i < n; ++i) {
			auto& sample = a_samples[a_samples.size() - 1 - i];
			sample = static_cast<std::int16_t>(static_cast<std::int32_t>(sample) * static_cast<std::int32_t>(i) / static_cast<std::int32_t>(n));
		}
	}
}
