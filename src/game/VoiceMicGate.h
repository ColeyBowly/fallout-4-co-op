#pragma once

#include "game/VoiceLevel.h"
#include "game/VoiceSound.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <vector>

// The open microphone: only what is said goes out, not the room. It learns how loud the room is by itself (the quietest
// 10 ms of the last seconds), opens within 20 ms of something clearly louder, and closes 400 ms after the last of it. What came just before
// it opened is sent first, so a word keeps its beginning: Steam's compressed pieces are kept whole and go out in the order they came in. Push to
// talk doesn't pass here. No game types: tests/VoiceMicGateTests.cpp.
namespace VoiceMicGate
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	inline constexpr float ABOVE_ROOM = 12.0f;  // dB over the room to open
	inline constexpr float STAYS = 6.0f;        // dB less than that keep it open: the end of a word is softer
	inline constexpr float LOWEST = -55.0f;     // a silent room (or a mic that gives nothing between words) opens at this
	inline constexpr float HIGHEST = -30.0f;    // and however loud the room, a voice this loud goes out
	inline constexpr float UNKNOWN = -45.0f;    // until the room is known
	inline constexpr auto  HOLD = 400ms;
	inline constexpr auto  BEFORE = 200ms;      // what is kept from before it opened
	inline constexpr int   LEARN = 30;          // 10 ms each: the room is known after this many
	inline constexpr int   WINDOW = 100;        // the quietest is kept for each second...
	inline constexpr int   WINDOWS = 4;         // ...of the last four

	inline constexpr std::size_t KEPT = 32;     // pieces at most, should they decode to nothing

	using Piece = std::vector<std::uint8_t>;

	class Gate
	{
	public:
		// One of Steam's pieces and what it decodes to. What goes out now, in order: nothing while the gate is closed.
		std::vector<Piece> Add(std::span<const std::uint8_t> a_piece, std::span<const std::int16_t> a_samples, Clock::time_point a_now)
		{
			const bool wasOpen = OpenAt(a_now);
			for (std::size_t at = 0; at + VoiceSound::BLOCK <= a_samples.size(); at += VoiceSound::BLOCK) {
				Listen(VoiceLevel::Dbfs(a_samples.subspan(at, VoiceSound::BLOCK)), wasOpen, a_now);
			}
			std::vector<Piece> out;
			if (OpenAt(a_now)) {
				openings += !wasOpen;
				for (auto& early : kept) {
					out.push_back(std::move(early.piece));
				}
				Forget();
				out.emplace_back(a_piece.begin(), a_piece.end());
				return out;
			}
			keptSamples += a_samples.size();
			kept.push_back({ { a_piece.begin(), a_piece.end() }, a_samples.size() });
			while (keptSamples - kept.front().samples >= VoiceSound::Samples(static_cast<int>(BEFORE.count())) || kept.size() > KEPT) {
				keptSamples -= kept.front().samples;
				kept.pop_front();
			}
			return out;
		}

		// Whether our voice goes out now.
		[[nodiscard]] bool OpenAt(Clock::time_point a_now) const { return lastHeard && a_now - *lastHeard < HOLD; }

		// The room's level, and what opens the gate, in dB.
		[[nodiscard]] float Room() const { return *std::ranges::min_element(quietest); }
		[[nodiscard]] float Opens() const { return listened < LEARN ? UNKNOWN : std::clamp(Room() + ABOVE_ROOM, LOWEST, HIGHEST); }
		[[nodiscard]] std::uint32_t Openings() const { return openings; }

		// The microphone started: what was before it is nobody's word now. The room is still the room.
		void Restart()
		{
			Forget();
			lastHeard.reset();
			loudInARow = 0;
		}

	private:
		struct Kept
		{
			Piece       piece;
			std::size_t samples = 0;
		};

		void Forget()
		{
			kept.clear();
			keptSamples = 0;
		}

		void Listen(float a_db, bool a_open, Clock::time_point a_now)
		{
			const bool loud = a_db >= Opens() - (a_open ? STAYS : 0.0f);
			loudInARow = loud ? loudInARow + 1 : 0;
			if (loudInARow >= (a_open ? 1 : 2)) {  // two in a row to open: a key's click is shorter
				lastHeard = a_now;
			}
			auto& now = quietest[static_cast<std::size_t>(listened / WINDOW % WINDOWS)];
			now = listened % WINDOW == 0 ? a_db : (std::min)(now, a_db);
			++listened;
		}

		std::deque<Kept>                 kept;
		std::size_t                      keptSamples = 0;
		std::optional<Clock::time_point> lastHeard;
		int                              loudInARow = 0;
		std::int64_t                     listened = 0;
		std::uint32_t                    openings = 0;
		std::array<float, WINDOWS>       quietest{ 0.0f, 0.0f, 0.0f, 0.0f };
	};
}
