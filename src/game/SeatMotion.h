#pragma once

#include "game/StandInSeat.h"

#include <numbers>

// The two short parts either side of StandInSeat's ordinary snap. Nobody owns a marker during either file.
namespace SeatMotion
{
	using Clock = std::chrono::steady_clock;
	using Act = StandInSeat::Act;
	constexpr float PI = std::numbers::pi_v<float>;

	struct Root
	{
		float x = 0, y = 0, heading = 0;
	};

	struct Files
	{
		const char* folder = nullptr;
		float       in = 0, out = 0;  // seconds
		Root        approach, leave;
	};

	// Fallout4.esm, HumanRaceSubGraphData (STKD, SAPT). Ordinary adult poses only. Measured in Animations.ba2,
	// EnterFromStand / ExitToStand: hkaSplineCompressedAnimation.duration and the last minus the first sample of
	// hkaDefaultAnimatedReferenceFrame (30 Hz, forward +Y, vertical drift below 0.001). Havok's positive turn about
	// +Z decreases the game's heading. A stool turns on exit, the others on entry.
	constexpr Files For(std::string_view a_keyword, bool a_female)
	{
		if (a_keyword == "AnimFurnChairSitAnims") {
			return a_female ?
				Files{ "Chair\\Female", 3.5f, 68 / 30.f, { 0.622f, 84.137f, -PI }, { 0.622f, 58.262f } } :
				Files{ "Chair\\Neutral", 3.5f, 68 / 30.f, { -1.982f, 53.107f, -PI }, { 0.357f, 60.139f } };
		}
		if (a_keyword == "AnimFurnCouch") {
			return a_female ?
				Files{ "Couch\\Female", 3.5f, 68 / 30.f, { -4.220f, 56.131f, -PI }, { 0.036f, 64.346f } } :
				Files{ "Couch", 3.5f, 68 / 30.f, { 0, 56.284f, -PI }, { 2.345f, 63.694f } };
		}
		if (a_keyword == "AnimFurnBarStool" || a_keyword == "AnimFurnStoolWithBar") {
			return { a_female ? "BarStool\\Neutral\\Female" : "BarStool\\Neutral", 115 / 30.f, 157 / 30.f,
				{ 31.635f, 24.652f }, { -33.036f, -38.890f, -PI } };
		}
		return {};
	}

	// Fit the travel and turn separately: e.g. the neutral chair turns in the first 21 frames, then backs up
	// until frame 76. The held puppet has no locomotion. Place it absolutely each step, never add to whatever
	// movement its graph applied. On entry start at marker * inverse(final root), so the end is exactly the marker.
	// On exit the first sample is zero and the anchor is the actual seated pose before StopInteractingQuick.
	inline Root At(Root a_anchor, const Files& a_files, bool a_in, float a_seconds)
	{
		const auto ease = [frame = a_seconds * 30](float a_first, float a_last) {
			const float u = std::clamp((frame - a_first) / (a_last - a_first), 0.f, 1.f);
			return u * u * (3 - 2 * u);
		};
		const auto  delta = a_in ? a_files.approach : a_files.leave;
		const std::string_view folder = a_files.folder;
		const bool stool = folder.starts_with("BarStool");
		const bool couch = folder.starts_with("Couch");
		float x, y, turn;
		// Smooth fits to the reference frames, within 3.4 units in the plane across the six pairs.
		if (stool) {
			x = delta.x * (a_in ? ease(3, 18) - 1 : ease(40, 91));
			y = delta.y * (a_in ? ease(3, 18) - 1 : ease(57, 106));
			turn = ease(26, 74);
		} else if (a_in) {
			float travel;
			if (couch) {
				travel = ease(0, folder == "Couch" ? 83.f : 88.f);
				turn = ease(2, 45);
			} else if (folder == "Chair\\Neutral") {
				travel = ease(0, 76);
				turn = ease(0, 21);
			} else {
				travel = 1 - std::pow(1 - std::clamp(a_seconds / 2.8f, 0.f, 1.f), 1.85f);
				turn = ease(3, 44);
			}
			x = delta.x * (travel - 1);
			y = delta.y * (travel - 1);
			if (couch) {
				x += folder == "Couch" ? -4 * (ease(3, 32) - ease(32, 56)) : 4 * (travel - ease(61, 90));
			}
		} else {
			float travel = 0.75f * ease(21, 68) + 0.25f * ease(46, 68);
			if (couch) {
				travel = 0.08f * ease(0, 26) + 0.92f * travel;
			}
			x = delta.x * travel;
			if (folder == "Couch\\Female") {
				x -= 5 * (ease(0, 30) - ease(50, 68));
			}
			y = delta.y * travel;
			turn = 0;
		}
		const float base = a_anchor.heading - (a_in ? delta.heading : 0);
		return { a_anchor.x + x * std::cos(base) + y * std::sin(base),
			a_anchor.y - x * std::sin(base) + y * std::cos(base), base + turn * delta.heading };
	}

	// Even the longest approach is under 85 units. Reject a discontinuity between the two observed spots
	// separately: two points on opposite sides can each be close enough to the marker.
	constexpr float NEAR = 144;
	constexpr bool Near(float a_before, float a_now, float a_change)
	{
		return a_before <= NEAR && a_now <= NEAR && a_change <= 96;
	}

	enum class Phase { kNone, kIn, kOut };
	struct Place
	{
		std::uint32_t ref = 0;
		std::uint8_t  marker = Protocol::Seat::NO_MARKER;
		bool operator==(const Place&) const = default;
	};
	struct Facts
	{
		Act   act = Act::kFollow;  // today's choice if there is no file to play
		bool  allowed = false;     // same healthy, ready figure, no menu, combat, load or armor
		bool  wanted = false;
		bool  standing = false;
		bool  occupied = false;
		bool  loading = false;     // the dynamic idle is still being fetched
		bool  near = false;        // both the previous and current spot are near this marker
		bool  available = false;   // still loaded, place free (or occupied by us at stand-up)
		Place place;
		Files files;
	};
	struct Step
	{
		bool start = false;  // on the way out, stand up before starting
		bool stop = false;   // stop the file and resume the ordinary choice this same frame
		bool wait = false;   // multi-place seat named just ahead of its marker
		bool snap = false;   // place at the marker before handing over to the ordinary entry
		float seconds = 0;
	};

	struct Track
	{
		Phase             phase = Phase::kNone;
		Place             place;
		Files             files;
		Clock::time_point last{}, asked{}, began{};
		bool              stood = false;
		bool              seated = false;  // observed in this place after our snap
		Clock::time_point confirmBy{};
		Clock::time_point markerBy{};
		std::uint32_t     waitingFor = 0;

		Step Frame(const Facts& a, Clock::time_point now)
		{
			using namespace std::chrono_literals;
			const bool smooth = now >= last && now - last <= 125ms;
			last = now;
			const bool waiting = waitingFor && waitingFor == a.place.ref && now < markerBy;
			const bool start = (stood || waiting) && smooth;
			stood = smooth && a.allowed && a.standing && !a.wanted && a.act == Act::kFollow && phase == Phase::kNone;
			const bool ok = smooth && a.allowed && a.near && a.available && a.place.ref && a.place.marker < Protocol::Seat::MARKERS;
			const bool same = ok && a.place == place;
			if (phase != Phase::kNone) {
				const bool in = phase == Phase::kIn;
				// No travel before the file arrives. Even a permanently pending load is bounded.
				if (a.loading) {
					began = now;
				}
				const float elapsed = std::chrono::duration<float>(now - began).count();
				const bool keep = same && began - asked <= 500ms && (in ? a.wanted && a.act == Act::kEnter : !a.wanted && a.act == Act::kFollow);
				if (keep && elapsed < (in ? files.in : files.out)) {
					return { .seconds = elapsed };
				}
				if (keep && in) {
					confirmBy = now + StandInSeat::ENTRY_WAIT;
				}
				phase = Phase::kNone;
				return { .stop = true, .snap = keep && in };
			}
			if (same && a.occupied && a.wanted && a.act == Act::kHold && (seated || (confirmBy != Clock::time_point{} && now <= confirmBy))) {
				seated = true;
				confirmBy = {};
				return {};
			}
			const bool out = seated && same && !a.wanted && a.act == Act::kStand;
			seated = false;
			// The marker can show taken before the process reports its occupant. Give the same snap
			// its ordinary entry wait, without extending it or arming an exit on mere occupancy.
			if (!smooth || !a.allowed || !a.near || a.place != place || !a.wanted || now > confirmBy) {
				confirmBy = {};
			}
			// A status can name the couch before it names the place. Allow one status gap (250 ms)
			// plus a little delivery time. Never guess a place or extend the deadline on repeated news.
			const bool first = start && a.allowed && a.standing && a.wanted && a.near && a.place.ref && a.act == Act::kEnter && a.files.folder;
			if (first && a.place.marker == Protocol::Seat::NO_MARKER) {
				if (!waiting) {
					markerBy = now + 400ms;
				}
				waitingFor = a.place.ref;
				return { .wait = true };
			}
			waitingFor = 0;
			if (ok && first) {
				files = a.files;
				place = a.place;
				phase = Phase::kIn;
			} else if (out) {
				phase = Phase::kOut;
			} else {
				return {};
			}
			asked = began = now;
			return { .start = true };
		}
	};
}
