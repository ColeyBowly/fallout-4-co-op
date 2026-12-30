// What an NPC does at a work spot, and who takes its files (game/NpcWork.h).

#include "Test.h"

#include "game/NpcWork.h"

#include <set>
#include <string>

TEST("npc work: every spot has its own keyword, a way in, what goes round, and a way out")
{
	std::set<std::string_view> keywords;
	for (const auto& spot : NpcWork::SPOTS) {
		CHECK(keywords.insert(spot.keyword).second);
		CHECK(spot.keyword.starts_with("AnimFurn"));
		CHECK(std::string_view{ spot.files.in }.ends_with("\\EnterFromStand.hkx"));
		CHECK(std::string_view{ spot.files.held }.ends_with("\\PoseA_Idle1.hkx"));
		CHECK(std::string_view{ spot.files.out }.ends_with("\\ExitToStand.hkx"));
		CHECK(spot.files.inFor > StandInWork::AHEAD);
		CHECK(spot.files.outFor > 0.0f);
	}
}

TEST("npc work: a settler's hoe, a guard's post, a cook's stove; nothing for a chair")
{
	CHECK(std::string_view{ NpcWork::Of("AnimFurnHoeMarker", false).held } == R"(Furniture\Hoe\Neutral\PoseA_Idle1.hkx)");
	CHECK(std::string_view{ NpcWork::Of("AnimFurnGuardPost", true).held }.contains("GuardPost"));
	// Workbenches and terminals are the friends' own (StandInWork), a woman's files among them.
	CHECK(std::string_view{ NpcWork::Of("AnimFurnWorkbenchCookingStove", false).held }.contains("WorkbenchCookingStove"));
	CHECK(std::string_view{ NpcWork::Of("AnimFurnWallTerminal", true).held }.contains("Female"));
	CHECK(NpcWork::Of("AnimFurnChairRelaxed", false).held == nullptr);
	CHECK(NpcWork::Of("", false).held == nullptr);
}

TEST("npc work: for people alone")
{
	CHECK(NpcWork::Human(R"(Actors\Character\DefaultProject.hkx)"));
	CHECK(!NpcWork::Human(R"(Actors\SuperMutant\SuperMutantProject.hkx)"));
	CHECK(!NpcWork::Human(""));
}
