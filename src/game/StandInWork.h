#pragma once

#include "Protocol.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string_view>

// A friend at a workbench, a stove or a terminal, going through a box or a body, or at a lock: their stand-in does that
// instead of standing there. Free of the game, so it can be tested; RemotePlayers plays it (IdleFile).
//
// Their stand-in is never put into the furniture itself: one in a terminal that our own player then used crashed the game
// (StandInSeat.h). It stands where they stand, which the furniture put them at, and plays the files that furniture's own
// subgraph names (HumanRaceSubGraphData in Fallout4.esm: the AnimFurn* keyword and the folder), found by the keyword of the
// one beside it here. What they look for in a box, and the lock, are files of the same kind (AnimFurnSearchStanding,
// AnimFurnSearchCarTrunk; the player's own lock picking). The lengths are the files' own.
namespace StandInWork
{
	enum class Work : std::uint8_t
	{
		kNone,
		kWeapons,
		kArmor,
		kPowerArmor,
		kChemistry,
		kStove,
		kSpit,
		kGroundPot,
		kFire,
		kDesk,       // a terminal on a desk, used standing
		kDeskChair,  // and one with a chair
		kWall,
		kSearch,
		kSearchLow,  // bent down: a body, a low box
		kLock,
		kLockLow,
	};

	struct Files
	{
		const char* in = nullptr;  // under Actors\Character\Animations; none: straight into what goes round
		float       inFor = 0.0f;  // seconds
		const char* held = nullptr;
		const char* out = nullptr;
		float       outFor = 0.0f;
	};

	[[nodiscard]] constexpr Files FilesOf(Work a_work, bool a_female)
	{
		switch (a_work) {
		case Work::kWeapons:
			return { R"(Furniture\WorkbenchWeapons\EnterFromStand.hkx)", 6.67f, R"(Furniture\WorkbenchWeapons\PoseA_Idle1.hkx)", R"(Furniture\WorkbenchWeapons\ExitToStand.hkx)", 1.50f };
		case Work::kArmor:
			return { R"(Furniture\WorkbenchArmorA\EnterFromStand.hkx)", 3.67f, R"(Furniture\WorkbenchArmorA\PoseA_Idle1.hkx)", R"(Furniture\WorkbenchArmorA\ExitToStand.hkx)", 1.00f };
		case Work::kPowerArmor:
			return { R"(Furniture\WorkbenchPowerArmor\EnterFromStand.hkx)", 2.83f, R"(Furniture\WorkbenchPowerArmor\PoseA_Idle1.hkx)", R"(Furniture\WorkbenchPowerArmor\ExitToStand.hkx)", 3.03f };
		case Work::kChemistry:
			return { R"(Furniture\WorkbenchChemistryA\EnterFromStand.hkx)", 7.93f, R"(Furniture\WorkbenchChemistryA\PoseA_Idle1.hkx)", R"(Furniture\WorkbenchChemistryA\ExitToStand.hkx)", 1.00f };
		case Work::kStove:
			return { R"(Furniture\WorkbenchCookingStove\EnterFromStand.hkx)", 4.50f, R"(Furniture\WorkbenchCookingStove\PoseA_Idle1.hkx)", R"(Furniture\WorkbenchCookingStove\ExitToStand.hkx)", 1.00f };
		case Work::kSpit:
			return { R"(Furniture\WorkbenchCookingC\EnterFromStand.hkx)", 3.50f, R"(Furniture\WorkbenchCookingC\PoseA_Idle1.hkx)", R"(Furniture\WorkbenchCookingC\ExitToStand.hkx)", 2.00f };
		case Work::kGroundPot:
			return { R"(Furniture\WorkbenchCookingB\EnterFromStand.hkx)", 4.33f, R"(Furniture\WorkbenchCookingB\PoseA_Idle1.hkx)", R"(Furniture\WorkbenchCookingB\ExitToStand.hkx)", 4.33f };
		case Work::kFire:
			return { R"(Furniture\WoodCookingFire\EnterFromStand.hkx)", 3.83f, R"(Furniture\WoodCookingFire\PoseA_Idle1.hkx)", R"(Furniture\WoodCookingFire\ExitToStand.hkx)", 4.17f };
		case Work::kDesk:
			return { R"(Furniture\Terminal\Neutral\EnterFromStand.hkx)", 2.00f, R"(Furniture\Terminal\Neutral\PoseA_Idle1.hkx)", R"(Furniture\Terminal\Neutral\ExitToStand.hkx)", 1.77f };
		case Work::kDeskChair:
			return a_female ? Files{ R"(Furniture\DeskTerminal3rd\Female\EnterFromStand.hkx)", 4.00f, R"(Furniture\DeskTerminal3rd\Female\PoseA_Idle1.hkx)", R"(Furniture\DeskTerminal3rd\Female\ExitToStand.hkx)", 2.97f } :
			                  Files{ R"(Furniture\DeskTerminal3rd\EnterFromStand.hkx)", 4.00f, R"(Furniture\DeskTerminal3rd\PoseA_Idle1.hkx)", R"(Furniture\DeskTerminal3rd\ExitToStand.hkx)", 2.97f };
		case Work::kWall:
			return a_female ? Files{ R"(Furniture\WallTerminal\Female\EnterFromStand.hkx)", 1.90f, R"(Furniture\WallTerminal\Female\PoseA_Idle1.hkx)", R"(Furniture\WallTerminal\Female\ExitToStand.hkx)", 2.37f } :
			                  Files{ R"(Furniture\WallTerminal\EnterFromStand.hkx)", 1.90f, R"(Furniture\WallTerminal\PoseA_Idle1.hkx)", R"(Furniture\WallTerminal\ExitToStand.hkx)", 2.37f };
		case Work::kSearch:
			return { R"(Furniture\SearchStanding\EnterFromStand.hkx)", 1.00f, R"(Furniture\SearchStanding\PoseA_Idle1.hkx)", R"(Furniture\SearchStanding\ExitToStand.hkx)", 1.00f };
		case Work::kSearchLow:
			return { R"(Furniture\SearchCarTrunk\EnterFromStand.hkx)", 1.00f, R"(Furniture\SearchCarTrunk\PoseA_Idle1.hkx)", R"(Furniture\SearchCarTrunk\ExitToStand.hkx)", 1.00f };
		case Work::kLock:
			return { nullptr, 0.0f, "LockPicking_MediumHeight.hkx" };
		case Work::kLockLow:
			return { nullptr, 0.0f, "Lockpicking_LowHeight.hkx" };
		case Work::kNone:
			break;
		}
		return {};
	}

	// What work a piece of furniture is, by one of its keywords' editor ids. Of a terminal's several the one that says most wins
	// (Better): half of the desk terminals carry the plain keyword as well.
	[[nodiscard]] constexpr Work OfKeyword(std::string_view a_keyword)
	{
		struct Known
		{
			std::string_view keyword;
			Work             work;
		};
		constexpr Known KNOWN[]{
			{ "AnimFurnWorkbenchWeapons", Work::kWeapons },
			{ "AnimFurnWorkbenchArmorA", Work::kArmor },
			{ "AnimFurnWorkbenchPowerArmor", Work::kPowerArmor },
			{ "PowerArmorWorkbenchKeyword", Work::kPowerArmor },  // the yellow frame's, which has no other
			{ "AnimFurnWorkbenchChemistryA", Work::kChemistry },
			{ "AnimFurnWorkbenchCookingStove", Work::kStove },
			{ "AnimFurnWorkbenchCookingSpit", Work::kSpit },
			{ "AnimFurnCookingGroundPot", Work::kGroundPot },
			{ "AnimFurnWoodCookingFire", Work::kFire },
			{ "AnimFurnDeskTerminal", Work::kDesk },
			{ "AnimFurnDeskTerminalNoChair", Work::kDesk },
			{ "AnimFurnDeskTerminalWithChair", Work::kDeskChair },
			{ "AnimFurnWallTerminal", Work::kWall },
		};
		for (const auto& known : KNOWN) {
			if (known.keyword == a_keyword) {
				return known.work;
			}
		}
		return Work::kNone;
	}
	[[nodiscard]] constexpr Work Better(Work a_one, Work a_other) { return (std::max)(a_one, a_other); }

	inline constexpr float BENCH_WITHIN = 130.0f;  // units, from where they stand: they are at its marker
	inline constexpr float LOOK_AGAIN = 1.0f;      // seconds, while none is found
	inline constexpr int   LOOKS_DOWN = -25;       // degrees: at a body, or a box on the floor

	// Whether what they do is at a piece of furniture, to be looked for beside them.
	[[nodiscard]] constexpr bool AtFurniture(std::uint8_t a_menu) { return a_menu == Protocol::MenuKind::kCrafting || a_menu == Protocol::MenuKind::kTerminal; }

	// What they do. a_beside: of the furniture beside them; a_pitch: how far up (+) or down they look, in degrees.
	[[nodiscard]] constexpr Work Of(std::uint8_t a_menu, Work a_beside, int a_pitch)
	{
		switch (a_menu) {
		case Protocol::MenuKind::kCrafting:
			return a_beside < Work::kDesk ? a_beside : Work::kNone;
		case Protocol::MenuKind::kTerminal:
			return a_beside >= Work::kDesk && a_beside <= Work::kWall ? a_beside : Work::kNone;
		case Protocol::MenuKind::kLooting:
			return a_pitch <= LOOKS_DOWN ? Work::kSearchLow : Work::kSearch;
		case Protocol::MenuKind::kLock:
			return a_pitch <= LOOKS_DOWN ? Work::kLockLow : Work::kLock;
		default:
			return Work::kNone;
		}
	}

	inline constexpr float AHEAD = 0.25f;  // seconds; the next file is asked for so long before the last one ends: it is loaded first

	// Seconds they stand still before anything begins: the furniture moves them onto its marker as its menu opens, in small
	// steps, and each would end what the last had begun (seen in the game: six ways in within 3 seconds).
	inline constexpr float SETTLED = 0.5f;

	struct Do
	{
		const char* file = nullptr;  // to play
		bool        loop = false;
		bool        stop = false;    // to end what plays, at once

		bool operator==(const Do&) const = default;
	};

	// The friend and their stand-in this frame.
	struct Facts
	{
		Work          work = Work::kNone;
		std::uint32_t standIn = 0;  // its form ID, 0 while they have none here
		bool          ready = false;  // on its own feet, in nothing else
		bool          still = true;
		bool          female = false;
	};

	class Track
	{
	public:
		// What to do now.
		Do Step(const Facts& a_facts, float a_now)
		{
			if (a_facts.standIn != standIn) {  // another figure: nothing plays on it
				standIn = a_facts.standIn;
				phase = Phase::kIdle;
				unready.reset();
			}
			if (standIn == 0) {
				return {};
			}
			// Moving keeps it from beginning, and ends the way out: they walk off. While their menu is open it ends nothing: they
			// cannot walk then, and the furniture's own way in gives them some speed now and then.
			const bool atIt = a_facts.work != Work::kNone && (phase == Phase::kIn || phase == Phase::kHeld);
			if (!a_facts.ready || (!a_facts.still && !atIt)) {
				unready = a_now;
				return End();
			}
			const auto files = FilesOf(work, female);
			switch (phase) {
			case Phase::kIdle:
				if (a_facts.work == Work::kNone || (unready && a_now - *unready < SETTLED)) {
					return {};
				}
				work = a_facts.work;
				female = a_facts.female;
				since = a_now;
				++begun;
				if (const auto fresh = FilesOf(work, female); fresh.in) {
					phase = Phase::kIn;
					return { fresh.in };
				} else {
					phase = Phase::kHeld;
					return { fresh.held, true };
				}
			case Phase::kIn:
			case Phase::kHeld:
				// Only their menu's end ends it: looking up from the box they search does not begin it anew.
				if (a_facts.work == Work::kNone) {
					if (!files.out) {
						return End();
					}
					phase = Phase::kOut;
					since = a_now;
					return { files.out };
				}
				if (phase == Phase::kIn && a_now - since >= files.inFor - AHEAD) {
					phase = Phase::kHeld;
					return { files.held, true };
				}
				return {};
			case Phase::kOut:
				if (a_now - since >= files.outFor) {
					phase = Phase::kIdle;  // it ends by itself
				}
				return {};
			}
			return {};
		}

		// Whether something of ours plays.
		[[nodiscard]] bool On() const { return phase != Phase::kIdle; }
		[[nodiscard]] Work What() const { return On() ? work : Work::kNone; }
		[[nodiscard]] std::uint32_t Begun() const { return begun; }

	private:
		enum class Phase : std::uint8_t
		{
			kIdle,
			kIn,
			kHeld,
			kOut,
		};

		Do End()
		{
			const bool on = On();
			phase = Phase::kIdle;
			return { nullptr, false, on };
		}

		std::uint32_t standIn = 0;
		Work          work = Work::kNone;
		Phase         phase = Phase::kIdle;
		bool          female = false;
		float         since = 0.0f;
		std::uint32_t begun = 0;
		std::optional<float> unready;  // when it last was not
	};
}
