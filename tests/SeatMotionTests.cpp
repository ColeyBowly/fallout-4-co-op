#include "Test.h"
#include "game/SeatMotion.h"

using namespace std::chrono_literals;

namespace
{
	using namespace SeatMotion;

	constexpr auto chair = For("AnimFurnChairSitAnims", false);
	constexpr auto couch = For("AnimFurnCouch", true);
	constexpr auto stool = For("AnimFurnBarStool", false);
	constexpr Facts standing{ .allowed = true, .standing = true };
	constexpr Facts sit{ .act = Act::kEnter, .allowed = true, .wanted = true, .standing = true, .near = true,
		.available = true, .place = { 100, 1 }, .files = couch };

	struct Scene
	{
		Track track;
		Clock::time_point now{ 10s };

		Step Frame(Facts a, Clock::duration gap = 50ms) { return track.Frame(a, now += gap); }

		void Approach()
		{
			Frame(standing);
			Frame(standing);
			CHECK(Frame(sit).start);
			CHECK(track.phase == Phase::kIn);
		}

		void Sit()
		{
			Approach();
			for (int i = 1; i < 70; ++i) {
				const auto step = Frame(sit);
				CHECK(!step.start && !step.stop);
			}
			CHECK(Frame(sit).stop);
			CHECK(track.phase == Phase::kNone);
			auto held = sit;
			held.act = Act::kHold;
			held.standing = false;
			held.available = false;  // marker taken, actor's process has yet to name it
			Frame(held);
			CHECK(!track.seated);
			held.available = true;
			held.occupied = true;
			Frame(held);
			CHECK(track.seated);
		}
	};

	constexpr Facts rise{ .act = Act::kStand, .allowed = true, .near = true, .available = true, .place = sit.place };
	constexpr Facts walking{ .allowed = true, .standing = true, .near = true, .available = true, .place = sit.place };
}

TEST("stand-in seat motion: verified files and measured root endpoints line up even on a rotated couch")
{
	using namespace SeatMotion;
	CHECK(!For("AnimFurnBed", false).folder);
	CHECK(!For("AnimFurnChairWithRadio", true).folder);
	CHECK(std::string_view(couch.folder) == "Couch\\Female");
	CHECK(std::string_view(For("AnimFurnStoolWithBar", true).folder) == "BarStool\\Neutral\\Female");
	const Root place{ 70, 80, PI / 2 };
	for (auto files : { chair, For("AnimFurnChairSitAnims", true), couch, For("AnimFurnCouch", false), stool, For("AnimFurnBarStool", true) }) {
		const auto end = At(place, files, true, files.in);
		const auto start = At(place, files, false, 0);
		for (auto point : { end, start }) {
			CHECK(std::abs(point.x - place.x) < 0.001f);
			CHECK(std::abs(point.y - place.y) < 0.001f);
			CHECK(std::abs(point.heading - place.heading) < 0.001f);
		}
		const auto left = At(place, files, false, files.out);
		CHECK(std::abs(left.x - place.x - files.leave.y) < 0.001f);
		CHECK(std::abs(left.y - place.y + files.leave.x) < 0.001f);
	}
	const auto from = At(place, chair, true, 0);
	CHECK(std::abs(from.x - 123.107f) < 0.001f);
	CHECK(std::abs(from.y - 81.982f) < 0.001f);
	CHECK(std::abs(from.heading - 1.5f * PI) < 0.001f);
	CHECK(std::abs(At(place, stool, true, 0).x - 45.348f) < 0.001f);
	CHECK(std::abs(At(place, stool, false, stool.out).heading + PI / 2) < 0.001f);
}

TEST("stand-in seat motion: only a fresh nearby change from standing gets a file, never a retry")
{
	Scene fresh;
	CHECK(!fresh.Frame(sit).start);
	CHECK(!fresh.Frame(sit).start);
	for (int i = 0; i < 8; ++i) {
		Scene s;
		s.Frame(standing);
		s.Frame(standing);
		auto f = sit;
		switch (i) {
		case 0: f.near = false; break;
		case 1: f.available = false; break;
		case 2: f.allowed = false; break;
		case 3: f.files = {}; break;
		case 4: f.place.marker = Protocol::Seat::MARKERS; break;
		case 5: f.standing = false; break;
		case 6: f.act = Act::kHold; break;
		}
		CHECK(!s.Frame(f, i == 7 ? 200ms : 50ms).start);
		CHECK(!s.Frame(sit).start);
		CHECK(!s.Frame(rise).start);
	}
}

TEST("stand-in seat motion: exactly one file each way around a confirmed snap, including a long sit")
{
	Scene s;
	s.Sit();
	auto held = sit;
	held.act = Act::kHold;
	held.occupied = true;
	for (int i = 0; i < 200; ++i) {
		CHECK(!s.Frame(held).start);
	}
	CHECK(s.Frame(rise).start);
	CHECK(s.track.phase == Phase::kOut);
	for (int i = 1; i <= 45; ++i) {
		CHECK(!s.Frame(walking).stop);
	}
	CHECK(s.Frame(walking).stop);
	CHECK(s.track.phase == Phase::kNone);
	CHECK(!s.Frame(walking).stop);
}

TEST("stand-in seat motion: getting up early, another marker, a blocked figure, a slow frame or unload cancels immediately")
{
	for (bool out : { false, true }) {
		for (int i = 0; i < 7; ++i) {
			Scene s;
			if (out) {
				s.Sit();
				CHECK(s.Frame(rise).start);
			} else {
				s.Approach();
			}
			auto f = out ? walking : sit;
			switch (i) {
			case 0: f = out ? sit : standing; break;
			case 1: ++f.place.marker; break;
			case 2: ++f.place.ref; break;
			case 3: f.available = false; break;
			case 4: f.allowed = false; break;
			case 5: f.near = false; break;
			}
			CHECK(s.Frame(f, i == 6 ? 250ms : 50ms).stop);
			CHECK(s.track.phase == Phase::kNone);
			CHECK(!s.Frame(sit).start);
			CHECK(!s.Frame(rise).start);
		}
	}
}

TEST("stand-in seat motion: a delayed file starts at zero, a missing file yields to the existing snap")
{
	Scene s;
	s.Approach();
	auto pending = sit;
	pending.loading = true;
	for (int i = 0; i < 10; ++i) {
		const auto step = s.Frame(pending);
		CHECK(!step.stop && step.seconds == 0);
	}
	const auto timedOut = s.Frame(pending);
	CHECK(timedOut.stop && !timedOut.snap);
	CHECK(s.track.phase == Phase::kNone);
	CHECK(!s.Frame(sit).start);

	Scene late;
	late.Approach();
	late.Frame(pending);
	CHECK(late.Frame(sit).seconds == 0.05f);
	for (int i = 2; i < 70; ++i) {
		CHECK(!late.Frame(sit).stop);
	}
	CHECK(late.Frame(sit).snap);
	// No confirmed occupancy within the ordinary entry wait, so never play an exit for a later retry.
	auto held = sit;
	held.act = Act::kHold;
	for (int i = 0; i < 41; ++i) {
		late.Frame(held);
	}
	held.occupied = true;
	late.Frame(held);
	CHECK(!late.Frame(rise).start);
}

TEST("stand-in seat motion: the last two spots must be close to the marker and to each other")
{
	CHECK(SeatMotion::Near(85, 75, 10));
	CHECK(!SeatMotion::Near(160, 75, 85));
	CHECK(!SeatMotion::Near(75, 160, 85));
	CHECK(!SeatMotion::Near(75, 75, 150));
}

TEST("stand-in seat motion: one short wait when the couch is named before its marker")
{
	auto unknown = sit;
	unknown.place.marker = Protocol::Seat::NO_MARKER;
	unknown.available = false;
	Scene s;
	s.Frame(standing);
	s.Frame(standing);
	CHECK(s.Frame(unknown).wait);
	for (int i = 0; i < 4; ++i) {
		CHECK(s.Frame(unknown).wait);
	}
	CHECK(s.Frame(sit).start);
	Scene timeout;
	timeout.Frame(standing);
	timeout.Frame(standing);
	for (int i = 0; i < 8; ++i) {
		CHECK(timeout.Frame(unknown).wait);
	}
	CHECK(!timeout.Frame(unknown).wait);
	CHECK(!timeout.Frame(sit).start);
}
