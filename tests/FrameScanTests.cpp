#include "Test.h"

#include "game/FrameScan.h"
#include "game/FriendMapPlace.h"
#include "game/HavokNan.h"

#include <map>

using namespace std::chrono_literals;

TEST("frame scan: finish one slow item, stop at the deadline or cap, then start afresh")
{
	using namespace FrameScan;
	const auto start = Clock::time_point{} + 1s;
	Budget slow{ start };
	CHECK(slow.Take(start + 1ms));
	CHECK(!slow.Take(start + 1ms));
	Budget frame{ start };
	CHECK(frame.Take(start));
	CHECK(frame.Take(start + BUDGET - 1us));
	CHECK(!frame.Take(start + BUDGET));
	Budget fast{ start };
	for (std::size_t i = 0; i < PER_FRAME; ++i) {
		CHECK(fast.Take(start));
	}
	CHECK(!fast.Take(start));
	Times times;
	times.Note(start, start + 501us);
	times.Note(start, start + 70us);
	CHECK(times.last.load() == 70);
	CHECK(times.most.load() == 501);
}

TEST("frame scan: the unread part of a cell is taken afresh, even when it shrank or changed")
{
	FrameScan::Cells cells;
	CHECK(cells.Batch(10, 100) == FrameScan::CELL_BATCH);
	cells.Read(5, 100);
	CHECK(cells.from == 5);
	CHECK(cells.Batch(10, 7) == 2);
	CHECK(cells.Batch(11, 7) == 7);
	CHECK(cells.from == 0);
	cells.Read(5, 7);
	CHECK(cells.Batch(11, 4) == 0);
	cells.Read(0, 4);
	CHECK(cells.slot == 1 && cells.from == 0);
	cells.Read(0, 0);
	CHECK(cells.slot == 2);
}

TEST("frame scan: deep takes over at once, later cuts are still owed and a cancelled look costs no try")
{
	using namespace HavokNan;
	Looks plan;
	Look look;
	const auto start = Looks::Clock::time_point{} + 10s;
	CHECK(look.Start(plan.Plan(0, start), 0));
	look.refs = 10;
	CHECK(!look.Start(plan.Plan(0, start), 0));
	CHECK(look.refs == 10);
	CHECK(look.Start(plan.Plan(1, start), 1));
	CHECK(look.scan == Scan::kDeep && look.refs == 0);
	look.bad = BAD_LIMIT;
	CHECK(look.Full());
	CHECK(!look.Start(plan.Plan(2, start), 2));
	CHECK(look.count == 1);
	plan.Looked(look.scan, look.count, false, start);
	CHECK(plan.Tries() == 1);
	look = {};
	CHECK(look.Start(plan.Plan(2, start + 1s), 2));
	look.refs = REF_LIMIT;
	CHECK(look.Full());
	look = {};  // save before it ends
	CHECK(look.Start(plan.Plan(2, start + 2s), 2));
	CHECK(plan.Tries() == 1);
	CHECK(!look.Full());
}

TEST("frame scan: many batches, new storage each frame, doors keep their order and a later shorter exit wins")
{
	using namespace FrameScan;
	using FriendMapPlace::Door;
	std::map<std::uint32_t, Door> forms;
	for (std::uint32_t id = 0; id < FORM_BATCH * 2 + 1; ++id) {
		forms[id] = {};
	}
	forms[0] = { 1, 2 };
	forms[1] = { 2, 0, 3 };
	forms[FORM_BATCH] = { 1, 0, 4 };
	forms[FORM_BATCH + 1] = { 1, 0, 5 };
	Forms cursor;
	FriendMapPlace::Doors doors;
	std::uint32_t seen = 0;
	auto step = Step::kMore;
	for (int i = 0; i < 5 && step == Step::kMore; ++i) {
		const auto copy = forms;
		step = cursor.Read(copy, [&](std::uint32_t a_id, const Door& a_door) {
			CHECK(a_id == seen++);
			doors.Add(a_door);
			return true;
		}, [i] { return i != 0; });
		if (i == 0) {
			CHECK(seen == CHECK_FORMS);
			CHECK(step == Step::kMore);
		}
	}
	CHECK(step == Step::kDone);
	CHECK(seen == forms.size());
	CHECK(doors.Count() == 4);
	const auto out = doors.ExteriorOf(1);
	REQUIRE(out);
	CHECK(out->worldspace == 4);
	CHECK(!doors.Discard(1));  // the cached way out
	CHECK(doors.Count() == 4);
	CHECK(!doors.Discard(1));
	CHECK(doors.Interiors() == 1);
	CHECK(doors.Discard(1));
	CHECK(doors.Count() == 0);
}

TEST("frame scan: a missing or moved bookmark discards the unfinished read")
{
	using namespace FrameScan;
	std::map<unsigned, int> map{ { 1, 0 }, { 2, 0 }, { 4, 0 }, { 5, 0 } };
	const auto visit = [](unsigned a_id, int) { return a_id != 2; };
	const auto more = [] { return true; };
	Forms cursor;
	CHECK(cursor.Read(map, visit, more) == Step::kMore);
	auto changed = map;
	changed.erase(2);
	CHECK(cursor.Read(changed, visit, more) == Step::kRestart);
	changed = map;
	changed.erase(4);
	CHECK(cursor.Read(changed, visit, more) == Step::kRestart);
	changed = map;
	changed.emplace(3, 0);
	CHECK(cursor.Read(changed, visit, more) == Step::kRestart);
	map.emplace(6, 0);
	CHECK(cursor.Read(map, visit, more) == Step::kDone);
	map.clear();
	CHECK(Forms{}.Read(map, visit, more) == Step::kDone);
}

TEST("frame scan: no fallback world or location while doors are pending, both work once read")
{
	using namespace FriendMapPlace;
	int asked = 0;
	const auto location = [&](std::uint32_t a_cell) -> std::optional<Spot> {
		++asked;
		if (a_cell == 1) {
			return Spot{ 2 };
		}
		return std::nullopt;
	};
	const auto pending = WayOut(nullptr, 1, location);
	CHECK(!pending.out && pending.World(7) == 0);
	CHECK(asked == 0);
	Doors doors;
	CHECK(WayOut(&doors, 1, location).World(7) == 2);
	CHECK(WayOut(&doors, 3, location).World(7) == 7);
	doors.Add({ 1, 0, 4 });
	CHECK(WayOut(&doors, 1, location).World(7) == 4);
	CHECK(asked == 2);
}
