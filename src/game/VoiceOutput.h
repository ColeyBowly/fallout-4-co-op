#pragma once

#include "game/VoiceSound.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

// Plays friends' voices: one stereo output for all of them, on a thread of its own that mixes 10 ms at a time (VoiceSound's Talker
// for each), so a voice follows a turn of the head within some 90 ms, a long frame doesn't tear it, and opening a sound
// device never holds the game up. The game's thread only hands over what came and where each friend is. Any thread may
// call these; none waits for the device.
namespace VoiceOutput
{
	// A piece of a_id's voice.
	void Push(std::uint32_t a_id, std::span<const std::int16_t> a_samples);

	// Where a_id is heard from, from now on. Someone unheard yet is remembered by it.
	void SetPlace(std::uint32_t a_id, const VoiceSound::Place& a_place);

	// a_id is gone: what is playing of theirs fades out.
	void Drop(std::uint32_t a_id);

	// Everyone is gone, and the device is closed.
	void Close();

	// The device to play on, by name ("" = the system's default): from the next 10 ms on.
	void SetDevice(const std::string& a_name);

	// The output devices there are, by name.
	[[nodiscard]] std::vector<std::string> Names();

	// Anything playing or about to.
	[[nodiscard]] bool Playing();

	struct Counts
	{
		std::uint32_t blocks = 0;      // 10 ms each, handed to a device
		std::uint32_t starts = 0;      // voices that began from silence
		std::uint32_t underruns = 0;   // ... that ran out in the middle
		std::uint32_t skipped = 0;     // blocks of them passed over to catch up
		std::uint32_t starved = 0;     // the device itself ran out before the next 10 ms came
		std::uint32_t starvedMs = 0;   // how long, all together
		std::uint32_t waitingMs = 0;   // what the voice furthest behind has waiting now
		std::uint32_t opened = 0;
		std::uint32_t failed = 0;      // it could not be opened
		std::uint32_t stuck = 0;       // it stopped playing and was opened again
		bool          open = false;
	};
	[[nodiscard]] Counts Count();

	// How loud each ear has been in the last moment, before the volume setting: for tests, which play at volume 0.
	struct Heard
	{
		std::uint32_t id = 0;
		float         left = 0.0f;
		float         right = 0.0f;
	};
	[[nodiscard]] std::vector<Heard> Levels();
}
