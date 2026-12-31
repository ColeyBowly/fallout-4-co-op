#pragma once

#include <chrono>

// When a puppet's graph is told its friend left the ground or landed (Puppets: jumpStart, jumpFall, jumpLand). The rig's
// legsprobe (2026-12-08, standing and running on the flat at Vault 111's platform) caught a friend's game flipping its
// character state in and out of kInAir several times a second where nothing left the ground: the stand-in was sent a
// jumpFall and a jumpLand every 30 to 300 ms (86 of each in one take). Its graph took every one (JumpDown came out), but each
// new pair came before the landing's jumpEnd (about 1 s), so the graph never left the jump: it slid through whole legs arms
// out, refusing every moveStart and run event (public tracker: a stand-in holds a landing pose). The same take never saw a
// jumpStart: a jump's kJumping state lasts under one of our 30 Hz samples, so a real jump came as kInAir alone, and played
// the fall.
//
// The flickers are no matter of time: in that take 65 of the 87 spans in the air were under 150 ms, but 22 ran 150 to 606 ms
// with the friend's height unchanged. So what is told goes by height: a fall once its friend has dropped FALL_DROP since they
// left the ground by their states, a jump once they have risen RISE (or the state says kJumping), and a landing only after
// one of those was told. A flicker on the flat, however long, is told nothing. A graph that refuses the jump or the fall (busy
// with a draw, a reload, a pose) is told again while its friend is still up (Answer): told once, it slid through the air upright.
// The height they left the ground at is the last one they stood at: their first state in the air is already some way up.
// Receiving side: a friend on any build is
// drawn so. Kept free of the game so it can be tested.
namespace JumpTell
{
	using Clock = std::chrono::steady_clock;

	// Dropped this far since its friend left the ground by their states: a fall (off a ledge). Over a stair's step; a drop off
	// a kerb plays no fall, as the engine's own often does not.
	inline constexpr float FALL_DROP = 32.0f;
	// Risen this far since then: a jump (about 0.1 s into one). Over a stair's step, so a flicker running up stairs is none.
	inline constexpr float RISE = 32.0f;

	// A stand on the ground older than this says nothing of where they left it (a teleport, a load between).
	inline constexpr auto GROUND_FRESH = std::chrono::milliseconds(300);
	// Refused: told again after this, so many times in one jump. A landing refused so often is let be: the graph left the jump itself.
	inline constexpr auto AGAIN = std::chrono::milliseconds(80);
	inline constexpr int  MAX_TRIES = 6;
	inline constexpr int  MAX_LAND_TRIES = 3;

	enum class Tell
	{
		kNone,
		kStart,  // jumpStart
		kFall,   // jumpFall
		kLand,   // jumpLand
	};

	struct Air  // per puppet
	{
		bool              in = false;  // its friend in the air by the last state seen
		Clock::time_point since{};     // when they left the ground
		float             fromZ = 0.0f;  // the height they left it at
		Clock::time_point groundAt{};    // when they last stood, and the height they did at
		float             groundZ = 0.0f;
		int               refused = 0;   // in a row, by the graph
		Clock::time_point nextTry{};
	};

	// Each update: whether the state it is drawn from says its friend is in the air (a_inAir) and jumping (a_jumping), the
	// height it is drawn at, and whether a jump or fall was told and not landed (a_told: the graph rebuilt since, it was not).
	// What to tell the graph now.
	[[nodiscard]] inline Tell Next(Air& a_air, bool a_told, bool a_inAir, bool a_jumping, float a_z, Clock::time_point a_now)
	{
		if (!a_inAir) {
			if (a_air.in) {
				a_air.refused = 0;
				a_air.nextTry = {};
			}
			a_air.in = false;
			a_air.groundAt = a_now;
			a_air.groundZ = a_z;
			return a_told && a_now >= a_air.nextTry ? Tell::kLand : Tell::kNone;
		}
		if (!a_air.in) {
			const bool fresh = a_air.groundAt != Clock::time_point{} && a_now - a_air.groundAt <= GROUND_FRESH;
			a_air.in = true;
			a_air.since = a_now;
			a_air.fromZ = fresh ? a_air.groundZ : a_z;
			a_air.refused = 0;
			a_air.nextTry = {};
		}
		if (a_told || a_air.refused >= MAX_TRIES || a_now < a_air.nextTry) {
			return Tell::kNone;
		}
		if (a_jumping || a_z - a_air.fromZ >= RISE) {
			return Tell::kStart;
		}
		if (a_air.fromZ - a_z >= FALL_DROP) {
			return Tell::kFall;
		}
		return Tell::kNone;
	}

	// What the graph said of a_tell (a_taken: it took it, or is in a jump by its own word). Whether a jump or fall counts as told
	// from here on (Next's a_told): a refused one is not, and is told again; a refused landing still is, a few times.
	[[nodiscard]] inline bool Answer(Air& a_air, Tell a_tell, bool a_told, bool a_taken, Clock::time_point a_now)
	{
		if (a_tell == Tell::kNone) {
			return a_told;
		}
		if (a_taken) {
			a_air.refused = 0;
			a_air.nextTry = {};
			return a_tell != Tell::kLand;
		}
		++a_air.refused;
		a_air.nextTry = a_now + AGAIN;
		return a_tell == Tell::kLand && a_air.refused < MAX_LAND_TRIES;
	}
}
