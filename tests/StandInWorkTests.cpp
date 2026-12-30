// A friend at a workbench, a terminal, a box or a lock: what their stand-in plays meanwhile, and when it ends
// (game/StandInWork.h).

#include "Test.h"

#include "game/StandInWork.h"

#include <set>
#include <string>

namespace
{
	using namespace StandInWork;
	namespace MK = Protocol::MenuKind;

	constexpr std::uint32_t FIGURE = 0xFF000900;

	Facts At(Work a_work, bool a_ready = true, std::uint32_t a_figure = FIGURE)
	{
		return { .files = FilesOf(a_work, false), .standIn = a_figure, .ready = a_ready };
	}

	std::string_view File(const Do& a_do) { return a_do.file ? a_do.file : ""; }
}

TEST("stand-in work: the menu and the furniture beside them say what they do")
{
	CHECK(Of(MK::kCrafting, Work::kWeapons, 0) == Work::kWeapons);
	CHECK(Of(MK::kCrafting, Work::kFire, -80) == Work::kFire);
	CHECK(Of(MK::kTerminal, Work::kWall, 0) == Work::kWall);
	// None found beside them, or one of the other kind: nothing is made up.
	CHECK(Of(MK::kCrafting, Work::kNone, 0) == Work::kNone);
	CHECK(Of(MK::kCrafting, Work::kDesk, 0) == Work::kNone);
	CHECK(Of(MK::kTerminal, Work::kArmor, 0) == Work::kNone);
	CHECK(Of(MK::kTerminal, Work::kNone, 0) == Work::kNone);
	// A box and a lock need no furniture; one low down is bent to.
	CHECK(Of(MK::kLooting, Work::kNone, 0) == Work::kSearch);
	CHECK(Of(MK::kLooting, Work::kNone, LOOKS_DOWN) == Work::kSearchLow);
	CHECK(Of(MK::kLock, Work::kNone, 0) == Work::kLock);
	CHECK(Of(MK::kLock, Work::kNone, -60) == Work::kLockLow);
	for (const auto menu : { MK::kNone, MK::kPipboy, MK::kPaused, MK::kTalking, MK::kOther, MK::kBuilding, MK::kTrading }) {
		CHECK(Of(menu, Work::kWeapons, -60) == Work::kNone);
	}
	CHECK(AtFurniture(MK::kCrafting));
	CHECK(AtFurniture(MK::kTerminal));
	CHECK(!AtFurniture(MK::kLooting));
}

TEST("stand-in work: furniture is known by its keywords, a terminal by the one that says most")
{
	CHECK(OfKeyword("AnimFurnWorkbenchChemistryA") == Work::kChemistry);
	CHECK(OfKeyword("PowerArmorWorkbenchKeyword") == Work::kPowerArmor);
	CHECK(OfKeyword("AnimFurnChair") == Work::kNone);
	CHECK(OfKeyword("") == Work::kNone);
	CHECK(Better(OfKeyword("AnimFurnDeskTerminal"), OfKeyword("AnimFurnDeskTerminalWithChair")) == Work::kDeskChair);
	CHECK(Better(OfKeyword("AnimFurnWallTerminal"), Work::kNone) == Work::kWall);
}

TEST("stand-in work: every work has something that goes round, and a way in and out have their lengths")
{
	std::set<std::string> held;
	for (int i = static_cast<int>(Work::kWeapons); i <= static_cast<int>(Work::kLockLow); ++i) {
		for (const bool female : { false, true }) {
			const auto files = FilesOf(static_cast<Work>(i), female);
			CHECK(files.held != nullptr);
			CHECK((files.in != nullptr) == (files.inFor > AHEAD));
			CHECK((files.out != nullptr) == (files.outFor > 0.0f));
			if (!female) {
				CHECK(held.insert(files.held).second);  // no two alike
			}
		}
	}
	CHECK(FilesOf(Work::kNone, false).held == nullptr);
}

TEST("stand-in work: a way in, what goes round, and a way out, each once")
{
	Track track;
	CHECK(track.Step(At(Work::kNone), 0.0f) == Do{});
	auto now = track.Step(At(Work::kArmor), 10.0f);
	CHECK(File(now).ends_with(R"(WorkbenchArmorA\EnterFromStand.hkx)"));
	CHECK(!now.loop);
	CHECK(track.On());
	CHECK(track.Step(At(Work::kArmor), 13.0f) == Do{});
	now = track.Step(At(Work::kArmor), 13.45f);  // a moment before the way in ends
	CHECK(File(now).ends_with(R"(WorkbenchArmorA\PoseA_Idle1.hkx)"));
	CHECK(now.loop);
	CHECK((track.Step(At(Work::kArmor), 14.0f) == Do{ .hands = Hands::kTake }));  // the hammer
	CHECK(track.Step(At(Work::kArmor), 500.0f) == Do{});
	now = track.Step(At(Work::kNone), 501.0f);
	CHECK(File(now).ends_with(R"(WorkbenchArmorA\ExitToStand.hkx)"));
	CHECK(!now.loop);
	CHECK(track.On());
	now = track.Step(At(Work::kNone), 502.0f);  // it ends by itself
	CHECK((now == Do{ .hands = Hands::kPutAway }));
	CHECK(!track.On());
	CHECK(track.Begun() == 1);
}

TEST("stand-in work: a box closed at once is left at once, and the next is begun after the way out")
{
	Track track;
	CHECK(File(track.Step(At(Work::kSearch), 0.0f)).contains("SearchStanding"));
	CHECK(File(track.Step(At(Work::kNone), 0.2f)).ends_with("ExitToStand.hkx"));
	CHECK(track.Step(At(Work::kSearchLow), 0.5f) == Do{});
	CHECK((track.Step(At(Work::kSearchLow), 1.2f) == Do{ .hands = Hands::kPutAway }));
	CHECK(File(track.Step(At(Work::kSearchLow), 1.21f)).contains("SearchCarTrunk"));
	CHECK(track.Begun() == 2);
}

TEST("stand-in work: looking up from the box does not begin it anew")
{
	Track track;
	CHECK(File(track.Step(At(Work::kSearchLow), 0.0f)).contains("SearchCarTrunk"));
	CHECK(File(track.Step(At(Work::kSearch), 0.8f)).ends_with(R"(SearchCarTrunk\PoseA_Idle1.hkx)"));
	CHECK(track.Step(At(Work::kSearch), 5.0f) == Do{});
	CHECK(File(track.Step(At(Work::kNone), 6.0f)).ends_with(R"(SearchCarTrunk\ExitToStand.hkx)"));
}

TEST("stand-in work: a lock has no way in or out: its end is a stop")
{
	Track track;
	const auto now = track.Step(At(Work::kLock), 0.0f);
	CHECK(File(now) == "LockPicking_MediumHeight.hkx");
	CHECK(now.loop);
	const auto end = track.Step(At(Work::kNone), 9.0f);
	CHECK(end.stop);
	CHECK(end.file == nullptr);
	CHECK(!track.On());
	CHECK(track.Step(At(Work::kNone), 9.1f) == Do{});
}

TEST("stand-in work: one that walks off, falls or sits down is stopped at once, and only once")
{
	Track track;
	(void)track.Step(At(Work::kStove), 0.0f);
	CHECK(track.Step(At(Work::kStove, false), 1.0f).stop);
	CHECK(track.Step(At(Work::kStove, false), 1.1f) == Do{});
	CHECK(File(track.Step(At(Work::kStove), 2.0f)).contains("WorkbenchCookingStove"));
	// In its way out as well: they walk away from the bench.
	(void)track.Step(At(Work::kNone), 3.0f);
	CHECK(track.Step(At(Work::kNone, false), 3.2f).stop);
}

TEST("stand-in work: moved onto the bench's marker in small steps, it begins once, as they stand")
{
	Track track;
	for (int i = 0; i < 20; ++i) {
		CHECK(track.Step(At(Work::kWeapons, i % 2 != 0), 0.1f * static_cast<float>(i)) == Do{});
	}
	CHECK(track.Step(At(Work::kWeapons), 2.2f) == Do{});
	CHECK(File(track.Step(At(Work::kWeapons), 2.31f)).contains("WorkbenchWeapons"));
	CHECK(track.Begun() == 1);
}

TEST("stand-in work: some speed while their menu is open ends nothing; walking off in the way out does")
{
	Track track;
	auto  moving = At(Work::kChemistry);
	moving.still = false;
	CHECK(track.Step(moving, 0.0f) == Do{});
	CHECK(File(track.Step(At(Work::kChemistry), 1.0f)).ends_with("EnterFromStand.hkx"));
	CHECK(track.Step(moving, 2.0f) == Do{});
	CHECK(File(track.Step(moving, 9.0f)).ends_with("PoseA_Idle1.hkx"));
	CHECK(File(track.Step(At(Work::kNone), 10.0f)).ends_with("ExitToStand.hkx"));
	moving.files = {};
	CHECK(track.Step(moving, 10.2f).stop);
	CHECK(track.Begun() == 1);
}

TEST("stand-in work: what they hold is given to them once in the pose, and never left in their hands")
{
	Track track;
	CHECK(FilesOf(Work::kFire, false).holds[0] == std::string_view{ "AnimObjectWoodenSpoon" });
	CHECK(track.Step(At(Work::kFire), 0.0f).hands == Hands::kNothing);
	CHECK(track.Holds()[0] == std::string_view{ "AnimObjectWoodenSpoon" });
	CHECK(track.Step(At(Work::kFire), 1.0f).hands == Hands::kNothing);
	CHECK(track.Step(At(Work::kFire), 3.6f).hands == Hands::kNothing);
	CHECK(track.Step(At(Work::kFire), 3.8f).hands == Hands::kNothing);
	CHECK((track.Step(At(Work::kFire), 4.01f) == Do{ .hands = Hands::kTake }));
	CHECK(track.Step(At(Work::kFire), 4.5f).hands == Hands::kNothing);
	CHECK(track.Step(At(Work::kNone), 5.0f).hands == Hands::kNothing);  // the way out puts it away itself
	CHECK(track.Step(At(Work::kNone), 9.2f).hands == Hands::kPutAway);  // and so do we
	CHECK(track.Step(At(Work::kNone), 9.3f).hands == Hands::kNothing);
	// Hit in the middle of it.
	(void)track.Step(At(Work::kFire), 10.0f);
	CHECK(track.Step(At(Work::kFire, false), 11.0f).hands == Hands::kPutAway);
	CHECK(track.Step(At(Work::kFire, false), 11.1f).hands == Hands::kNothing);
}

TEST("stand-in work: a stand-in made anew begins it again, and none is told nothing")
{
	Track track;
	(void)track.Step(At(Work::kDesk), 0.0f);
	CHECK(track.Step(At(Work::kDesk, false, 0), 1.0f) == Do{});
	CHECK(File(track.Step(At(Work::kDesk, true, FIGURE + 1), 2.0f)).ends_with(R"(Terminal\Neutral\EnterFromStand.hkx)"));
}
