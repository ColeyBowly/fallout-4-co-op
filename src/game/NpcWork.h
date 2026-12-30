#pragma once

#include "game/StandInWork.h"

#include <array>
#include <string_view>

// An NPC at a work spot: hoeing, hammering, sweeping, behind a counter, warming its hands, on guard. The game that runs it says
// which furniture it is in (NpcSeatRules, as for a chair), and a copy plays that furniture's own animation files where it
// stands, as a friend's stand-in does at a workbench (StandInWork.h). No copy was ever seen to get into work furniture by the
// engine, and what it holds there (a hoe, a hammer, a broom) and its sounds come with the files. Free of the game.
//
// The table: each AnimFurn* keyword of the game's work spots with the folder HumanRaceSubGraphData (Fallout4.esm) names for it,
// where that folder has a way in, a pose and a way out, and how long the two ways last. Left out: seats and beds (the engine
// seats a copy in those), ambushes, and spots of a single quest's scene. For people alone: the files are theirs. Last, what they hold: see StandInWork::Files::holds.
namespace NpcWork
{
	struct Spot
	{
		std::string_view   keyword;
		StandInWork::Files files;
	};

#define COOP_WORK_SPOT(keyword, folder, in, out, ...) \
	Spot { keyword, { folder "\\EnterFromStand.hkx", in, folder "\\PoseA_Idle1.hkx", folder "\\ExitToStand.hkx", out, { __VA_ARGS__ } } }
	inline constexpr std::array SPOTS{
		COOP_WORK_SPOT("AnimFurnArtillery", "Furniture\\ArtilleryOperation", 1.50f, 1.50f),
		COOP_WORK_SPOT("AnimFurnBarShopKeep", "Furniture\\BarShopKeep\\Neutral", 2.67f, 1.33f),
		COOP_WORK_SPOT("AnimFurnBartender", "Furniture\\BarShopKeep\\Neutral", 2.67f, 1.33f),
		COOP_WORK_SPOT("AnimFurnBerryGathering", "Furniture\\BerryGathering", 1.67f, 2.70f),
		COOP_WORK_SPOT("AnimFurnBoxSearch", "Quest\\BoxSearch", 1.43f, 1.73f),
		COOP_WORK_SPOT("AnimFurnClipboardWithPen", "Furniture\\ClipboardWithPen", 2.77f, 2.77f, "AnimObjectClipboardLeftHand", "AnimObjectPen"),
		COOP_WORK_SPOT("AnimFurnCoffeeDrinking", "Furniture\\CoffeeDrinkStanding", 1.50f, 1.50f, "AnimObjectCoffeeCupMale"),
		COOP_WORK_SPOT("AnimFurnCookingGroundPot", "Furniture\\WorkbenchCookingB", 4.33f, 4.33f),
		COOP_WORK_SPOT("AnimFurnEatingNoodlesStanding", "Furniture\\EatingNoodlesStanding", 1.00f, 0.67f, "AnimObjectChopsticks"),
		COOP_WORK_SPOT("AnimFurnGroundSitAnims", "Furniture\\SittingOnFloor\\Neutral", 4.87f, 4.87f),
		COOP_WORK_SPOT("AnimFurnGroundSitSadAnims", "Furniture\\SittingOnFloor\\Shellshocked", 5.40f, 4.17f),
		COOP_WORK_SPOT("AnimFurnGuardPost", "Furniture\\GuardPost\\Neutral", 0.83f, 0.03f),
		COOP_WORK_SPOT("AnimFurnHandrailA", "Furniture\\HandRail\\PoseA", 5.33f, 4.47f),
		COOP_WORK_SPOT("AnimFurnHandrailB", "Furniture\\HandRail\\PoseB", 5.33f, 4.47f),
		COOP_WORK_SPOT("AnimFurnHandrailC", "Furniture\\HandRail\\PoseC", 0.93f, 2.27f),
		COOP_WORK_SPOT("AnimFurnHandrailD", "Furniture\\HandRail\\PoseD", 4.60f, 2.97f),
		COOP_WORK_SPOT("AnimFurnHoeMarker", "Furniture\\Hoe\\Neutral", 1.00f, 1.00f, "AnimObjectHoe"),
		COOP_WORK_SPOT("AnimFurnInsUVSweeperConstant", "Furniture\\PushBroom\\Neutral\\InstituteAnimProps", 1.00f, 1.00f),
		COOP_WORK_SPOT("AnimFurnInsUVSweeperMarker", "Furniture\\PushBroom\\Neutral\\InstituteAnimProps", 1.00f, 1.00f),
		COOP_WORK_SPOT("AnimFurnInspectWounded", "Furniture\\InspectWoundedPerson", 1.67f, 4.53f),
		COOP_WORK_SPOT("AnimFurnKickSafe", "Furniture\\KickSafe", 0.70f, 1.70f),
		COOP_WORK_SPOT("AnimFurnKneelHammerHorizontal", "Furniture\\FixFurniture\\Kneel_Hammer_Horizontal", 2.37f, 4.53f),
		COOP_WORK_SPOT("AnimFurnKneelHammerVertical", "Furniture\\FixFurniture\\Kneel_Hammer_Vertical", 2.37f, 4.53f),
		COOP_WORK_SPOT("AnimFurnKneelPrayingSit", "Furniture\\KneelPraying", 5.00f, 2.00f),
		COOP_WORK_SPOT("AnimFurnKneelSit", "Furniture\\KneelSit", 5.00f, 2.33f),
		COOP_WORK_SPOT("AnimFurnKneelWrenchHorizontal", "Furniture\\FixFurniture\\Kneel_Wrench_Horizontal", 2.10f, 4.83f),
		COOP_WORK_SPOT("AnimFurnKneelWrenchVertical", "Furniture\\FixFurniture\\Kneel_Wrench_Vertical", 2.37f, 4.53f),
		COOP_WORK_SPOT("AnimFurnMeleeMerchant", "Furniture\\MeleeMerchant", 3.90f, 1.53f),
		COOP_WORK_SPOT("AnimFurnMicroscope", "Furniture\\Microscope", 6.67f, 2.80f),
		COOP_WORK_SPOT("AnimFurnMortarOperation", "Furniture\\ArtilleryOperation", 1.50f, 1.50f),
		COOP_WORK_SPOT("AnimFurnNPCButcher", "Furniture\\Butcher", 1.17f, 3.63f),
		COOP_WORK_SPOT("AnimFurnNPCHandWarming", "Furniture\\WarmHands\\StandWarmhands", 4.17f, 3.50f),
		COOP_WORK_SPOT("AnimFurnNPCHandWarmingKneeling", "Furniture\\WarmHands\\KneelWarmHands", 5.33f, 4.50f),
		COOP_WORK_SPOT("AnimFurnNPCMapLean", "Quest\\RailroadHQ\\Looking_TacticalMap_Lean", 1.73f, 1.73f),
		COOP_WORK_SPOT("AnimFurnNPCMapStand", "Quest\\RailroadHQ\\Looking_TacticalMap_Stand", 1.00f, 1.03f),
		COOP_WORK_SPOT("AnimFurnNewspaperLeanLeft", "Furniture\\ReadingNewsPaper\\Leaning_Left", 3.67f, 4.83f, "AnimObjectNewsPaperRightHand"),
		COOP_WORK_SPOT("AnimFurnNewspaperLeanRight", "Furniture\\ReadingNewsPaper\\Leaning_Right", 3.67f, 4.83f, "AnimObjectNewsPaperLeftHand"),
		COOP_WORK_SPOT("AnimFurnNewspaperSitting", "Furniture\\ReadingNewsPaper\\Sitting", 5.50f, 4.33f, "AnimObjectNewsPaperRightHand"),
		COOP_WORK_SPOT("AnimFurnNewspaperStanding", "Furniture\\ReadingNewsPaper\\Standing", 1.73f, 1.90f, "AnimObjectNewsPaperRightHand"),
		COOP_WORK_SPOT("AnimFurnPaintingWall", "Furniture\\PaintingWall", 1.00f, 1.00f),
		COOP_WORK_SPOT("AnimFurnPrisonerFloorSit", "Furniture\\PrisonerSitOnFloor", 1.67f, 0.83f),
		COOP_WORK_SPOT("AnimFurnPushBroomConstant", "Furniture\\PushBroomConstant\\Neutral", 1.00f, 1.00f, "AnimObjectPushBroom"),
		COOP_WORK_SPOT("AnimFurnPushBroomMarker", "Furniture\\PushBroom\\Neutral", 1.00f, 1.00f, "AnimObjectPushBroom"),
		COOP_WORK_SPOT("AnimFurnPushUps", "Furniture\\PushUps", 3.33f, 3.40f),
		COOP_WORK_SPOT("AnimFurnRefugeeFemaleA", "Furniture\\Refugee\\Female\\RefugeeA", 0.83f, 1.17f),
		COOP_WORK_SPOT("AnimFurnRefugeeFemaleB", "Furniture\\Refugee\\Female\\RefugeeB", 1.67f, 1.67f),
		COOP_WORK_SPOT("AnimFurnRefugeeMaleA", "Furniture\\Refugee\\Male\\RefugeeA", 0.50f, 1.17f),
		COOP_WORK_SPOT("AnimFurnRefugeeMaleB", "Furniture\\Refugee\\Male\\RefugeeB", 1.33f, 1.33f),
		COOP_WORK_SPOT("AnimFurnScrewdriverLowHeight", "Furniture\\Repairs\\LowHeight", 2.67f, 2.67f, "AnimObjInstiDriver01"),
		COOP_WORK_SPOT("AnimFurnScrewdriverMediumHeight", "Furniture\\Repairs", 2.67f, 2.67f, "AnimObjInstiDriver01"),
		COOP_WORK_SPOT("AnimFurnSink", "Furniture\\Sink", 2.67f, 1.33f),
		COOP_WORK_SPOT("AnimFurnStandHammerHorizontal", "Furniture\\FixFurniture\\Stand_Hammer_Horizontal", 1.67f, 3.13f),
		COOP_WORK_SPOT("AnimFurnStandHammerVertical", "Furniture\\FixFurniture\\Stand_Hammer_Vertical", 1.67f, 3.07f),
		COOP_WORK_SPOT("AnimFurnStandWrenchHorizontal", "Furniture\\FixFurniture\\Stand_Wrench_Horizontal", 1.67f, 3.17f),
		COOP_WORK_SPOT("AnimFurnStandWrenchVertical", "Furniture\\FixFurniture\\Stand_Wrench_Vertical", 1.67f, 3.13f),
		COOP_WORK_SPOT("AnimFurnUsher", "Furniture\\Usher", 3.13f, 2.57f),
		COOP_WORK_SPOT("AnimFurnUsherMirrored", "Furniture\\UsherMirrored", 3.13f, 2.57f),
		COOP_WORK_SPOT("AnimFurnValveTurning", "Furniture\\ValveOperation", 5.67f, 4.50f),
		COOP_WORK_SPOT("AnimFurnWallDigging", "Furniture\\WallDigging", 0.80f, 0.57f, "AnimObjectWallDiggingShovel"),
		COOP_WORK_SPOT("AnimFurnWallLean", "Furniture\\WallLean\\Neutral", 5.33f, 4.47f),
		COOP_WORK_SPOT("AnimFurnWallScannerInst", "Furniture\\RepairScanner", 2.67f, 2.67f),
		COOP_WORK_SPOT("AnimFurnWallScannerInstFloor", "Furniture\\RepairScanner\\LowHeight", 2.67f, 2.67f),
		COOP_WORK_SPOT("AnimFurnWallTerminalInst", "Furniture\\Terminal\\Institute", 1.90f, 3.00f),
		COOP_WORK_SPOT("AnimFurnWallTerminalInstFloor", "Furniture\\Terminal\\Institute\\LowHeight", 1.90f, 3.00f),
		COOP_WORK_SPOT("AnimFurnWaterPump", "Furniture\\WaterPump", 0.67f, 0.60f),
		COOP_WORK_SPOT("AnimFurnWeedA", "Furniture\\WeedPicking\\PoseA", 1.80f, 7.60f),
		COOP_WORK_SPOT("AnimFurnWeedB", "Furniture\\WeedPicking\\PoseB", 2.40f, 5.73f),
		COOP_WORK_SPOT("AnimFurnWeldingHigh", "Furniture\\WeldingHigh", 2.67f, 1.33f),
		COOP_WORK_SPOT("AnimFurnWeldingLow", "Furniture\\WeldingLow", 2.67f, 1.33f),
		COOP_WORK_SPOT("AnimFurnWeldingMedium", "Furniture\\WeldingMedium", 2.67f, 1.33f),
		COOP_WORK_SPOT("AnimFurnWoodCookingFire", "Furniture\\WoodCookingFire", 3.83f, 4.17f, "AnimObjectWoodenSpoon"),
		COOP_WORK_SPOT("AnimFurnWoundedSitting", "Furniture\\WoundedSitting", 8.50f, 8.50f),
	};
#undef COOP_WORK_SPOT

	// What one plays in furniture with this keyword; nothing held: it is no work spot.
	[[nodiscard]] constexpr StandInWork::Files Of(std::string_view a_keyword, bool a_female)
	{
		for (const auto& spot : SPOTS) {
			if (spot.keyword == a_keyword) {
				return spot.files;
			}
		}
		return StandInWork::FilesOf(StandInWork::OfKeyword(a_keyword), a_female);
	}

	// Whether an actor of this behavior project takes the files: people, ghouls and synths, whose races all name this one.
	[[nodiscard]] constexpr bool Human(std::string_view a_project) { return a_project == "RaiderProject"; }
}
