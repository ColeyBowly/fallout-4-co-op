#include "Test.h"

#include "game/ReachTell.h"
#include "game/StandInWork.h"

using namespace std::chrono_literals;
using Protocol::MenuKind::kLooting;
using Protocol::MenuKind::kNone;

namespace
{
	ReachTell::Clock::time_point T(int a_ms) { return ReachTell::Clock::time_point{} + 1h + std::chrono::milliseconds(a_ms); }
}

TEST("reach: something taken with no menu open is told for a moment, and a take after it goes on with it")
{
	ReachTell::Tell tell;
	CHECK(!tell.Now(kNone, 0.0f, T(0)));
	tell.Reached(T(100));
	CHECK(tell.Now(kNone, 0.0f, T(110)));
	CHECK(tell.Now(kNone, 0.0f, T(1600)));
	tell.Reached(T(1650));  // the next item of the same box
	CHECK(tell.Now(kNone, 0.0f, T(1690)));
	CHECK(tell.Now(kNone, 0.0f, T(3200)));
	CHECK(!tell.Now(kNone, 0.0f, T(3260)));
	CHECK(!tell.Now(kNone, 0.0f, T(9000)));
}

TEST("reach: walking on ends it, and one made on the run is not told as they stop")
{
	ReachTell::Tell tell;
	tell.Reached(T(0));
	CHECK(tell.Now(kNone, 0.0f, T(10)));
	CHECK(!tell.Now(kNone, 300.0f, T(500)));
	CHECK(!tell.Now(kNone, 0.0f, T(600)));
	tell.Reached(T(700));
	CHECK(!tell.Now(kNone, 300.0f, T(710)));
	CHECK(!tell.Now(kNone, 0.0f, T(720)));
}

TEST("reach: a box closed within a moment is told on, so the search is seen, and one looked into for long is not")
{
	ReachTell::Tell tell;
	CHECK(!tell.Now(kLooting, 0.0f, T(0)));  // the menu says it itself
	tell.Reached(T(200));                    // taken in the menu
	CHECK(!tell.Now(kLooting, 0.0f, T(300)));
	CHECK(tell.Now(kNone, 0.0f, T(400)));
	CHECK(!tell.Now(kNone, 0.0f, T(1700)));
	CHECK(!tell.Now(kLooting, 0.0f, T(5000)));
	CHECK(!tell.Now(kLooting, 0.0f, T(9000)));
	CHECK(!tell.Now(kNone, 0.0f, T(9010)));
	// In another menu: nothing, and nothing after it.
	tell.Reached(T(10000));
	CHECK(!tell.Now(Protocol::MenuKind::kPipboy, 0.0f, T(10010)));
	CHECK(!tell.Now(kNone, 0.0f, T(10020)));
}

TEST("reach: the pace is measured over the ground between looks")
{
	ReachTell::Pace pace;
	CHECK(pace.Of(0.0f, 0.0f, T(0)) == 0.0f);
	const float walk = pace.Of(10.0f, 0.0f, T(100));
	CHECK(walk > 99.0f && walk < 101.0f);
	CHECK(pace.Of(10.0f, 0.0f, T(110)) == walk);  // too soon to tell
	CHECK(pace.Of(10.0f, 0.0f, T(200)) == 0.0f);
}

TEST("reach: the stand-in begins at once and gets up as its friend walks on, where a menu's search waits and holds")
{
	using namespace StandInWork;
	const auto files = FilesOf(Work::kSearch, false);
	Track      reach, menu;
	const auto step = [&](Track& a_track, bool a_free, bool a_still, float a_now) {
		return a_track.Step({ .files = files, .standIn = 1, .ready = true, .still = a_still, .free = a_free }, a_now);
	};
	static_cast<void>(step(reach, true, false, 0.0f));  // walking up to it
	static_cast<void>(step(menu, false, false, 0.0f));
	CHECK(step(reach, true, true, 0.2f).file == files.in);
	CHECK(step(menu, false, true, 0.2f).file == nullptr);
	CHECK(step(menu, false, true, 0.6f).file == files.in);
	CHECK(step(reach, true, false, 0.7f).stop);
	CHECK(!step(menu, false, false, 0.7f).stop);
}

TEST("reach: pressing a terminal's button turns into the work at it, and a box reached into goes on as its search")
{
	using namespace StandInWork;
	Track      bench, box;
	const auto step = [](Track& a_track, Work a_work, bool a_free, float a_now) {
		return a_track.Step({ .files = FilesOf(a_work, false), .standIn = 1, .ready = true, .free = a_free }, a_now);
	};
	CHECK(step(bench, Work::kSearch, true, 1.0f).file != nullptr);
	CHECK(step(bench, Work::kArmor, false, 1.3f).stop);
	CHECK(step(bench, Work::kArmor, false, 1.4f).file == FilesOf(Work::kArmor, false).in);
	CHECK(step(box, Work::kSearch, true, 1.0f).file != nullptr);
	CHECK(!step(box, Work::kSearchLow, false, 1.3f).stop);
	CHECK(box.Begun() == 1);
}
