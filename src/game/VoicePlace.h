#pragma once

#include "game/VoiceSound.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>

// Where a friend's voice comes from: how loud by distance, to which side of the camera and whether behind it, and when it is
// a radio call instead (VoiceSound makes the sound of it). No game types: tests/VoicePlaceTests.cpp.
namespace VoicePlace
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	inline constexpr float FULL_VOLUME_METERS = 8.0f;

	// 1 up close, fading to 0 at the range.
	inline float Nearby(float a_meters, float a_range)
	{
		if (a_meters <= FULL_VOLUME_METERS) {
			return 1.0f;
		}
		return std::clamp(1.0f - (a_meters - FULL_VOLUME_METERS) / (std::max)(a_range - FULL_VOLUME_METERS, 1.0f), 0.0f, 1.0f);
	}

	struct Vec
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;
	};

	struct Bearing
	{
		float side = 0.0f;    // -1 left, 1 right
		float behind = 0.0f;  // 1 straight behind
	};

	// Which way a_mouth lies from a_ear, looking along a_look (the engine's axes: x east, y north, z up). Somebody right on
	// top of us is in the middle: so close, a step would throw their voice from ear to ear.
	inline Bearing BearingOf(const Vec& a_ear, const Vec& a_look, const Vec& a_mouth)
	{
		constexpr float CLOSE = 70.0f;  // 1 m
		const float     flat = std::hypot(a_look.x, a_look.y);
		const Vec       way{ a_mouth.x - a_ear.x, a_mouth.y - a_ear.y, a_mouth.z - a_ear.z };
		const float     away = std::hypot(way.x, way.y, way.z);
		if (!(flat > 1e-3f) || !(away > 1e-3f) || !std::isfinite(flat) || !std::isfinite(away)) {
			return {};  // straight up or down: neither side is one
		}
		const float share = (std::min)(away / CLOSE, 1.0f) / away / flat;
		const float ahead = (way.x * a_look.x + way.y * a_look.y) * share;
		return { std::clamp((way.x * a_look.y - way.y * a_look.x) * share, -1.0f, 1.0f), std::clamp(-ahead, 0.0f, 1.0f) };
	}

	// Whether a friend is heard over the radio: too far, or in another place. It takes over while their voice is still just
	// there, and lets go only well inside the range and not at once, so walking along the edge doesn't switch it to and fro.
	class Radio
	{
	public:
		static constexpr float TAKES = 0.15f;  // of Nearby: 52 m of a range of 60
		static constexpr float LETS_GO = 0.35f;  // 42 m
		static constexpr auto  STAY = 1500ms;

		bool Update(bool a_here, float a_nearby, Clock::time_point a_now)
		{
			const bool want = !a_here || a_nearby <= (on.value_or(false) ? LETS_GO : TAKES);
			if (!on) {
				on = want;
				changed = a_now - STAY;
			} else if (*on != want && a_now - changed >= STAY) {
				on = want;
				changed = a_now;
			}
			return *on;
		}

		void Forget() { on.reset(); }

	private:
		std::optional<bool> on;
		Clock::time_point   changed{};
	};

	// What stands between our ear and their mouth, by the collision layer (the engine's COL_LAYER) a ray met: buildings, doors, glass and
	// the ground dull a voice. People, furniture, a tree or a railing don't.
	constexpr bool Dulls(std::uint32_t a_layer)
	{
		switch (a_layer) {
		case 1:   // static
		case 2:   // animated static (a door)
		case 3:   // transparent (glass)
		case 13:  // terrain
		case 17:  // ground
			return true;
		default:
			return false;
		}
	}

	// How much of a wall it is: a post or a door's edge hides the mouth itself, but not both sides of it.
	constexpr float WallOf(bool a_mouth, bool a_left, bool a_right)
	{
		return !a_mouth ? 0.0f : a_left && a_right ? 1.0f : 0.5f;
	}
	inline constexpr float WALL_SIDES = 35.0f;  // half a meter to each side
	inline constexpr auto  WALL_EVERY = 250ms;  // how often one friend is looked for
}
