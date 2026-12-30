#include "game/Story.h"

namespace Story
{
	namespace
	{
		constexpr std::uint32_t OUT_OF_TIME = 0x0001CC2A;      // MQ102, starts when the player wakes up in Vault 111
		constexpr std::uint16_t EXIT_VAULT_OBJECTIVE = 1;      // "Exit Vault 111"
		constexpr std::uint16_t GO_HOME_STAGE = 10;            // past the vault door
		constexpr std::uint32_t PREWAR_WORLDSPACE = 0x000A7FF4;  // SanctuaryHillsWorld (before the bombs)
		constexpr std::uint32_t WAR_NEVER_CHANGES = 0x0001ED86;  // MQ101: from the mirror to waking up
		constexpr std::uint32_t MURDER_SCENE = 0x000D393F;       // the cell the pod's first waking plays in (also Kellogg's memory of it)
		constexpr std::array<std::uint32_t, 2> VAULT_111_LOCATIONS{ 0x0001F3FE, 0x000CA853 };

		constexpr std::uint16_t QUEST_RUNNING = 0x0001;
		constexpr std::uint16_t QUEST_COMPLETED = 0x0002;

		bool    shared = false;
		Opening opening = Opening::kNone;
		bool    vaultStart = false;
		bool    vaultPlaces = false;
		bool    outOfPod = false;
		Escape  escape;

		bool PastTheVault()
		{
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(OUT_OF_TIME);
			if (!quest || (quest->data.flags & QUEST_COMPLETED) || quest->currentStage >= GO_HOME_STAGE) {
				return true;
			}
			return std::ranges::any_of(quest->objectives, [](const RE::BGSQuestObjective* a_objective) {
				return a_objective && a_objective->index == EXIT_VAULT_OBJECTIVE && (a_objective->state & 2);  // completed (shown or not)
			});
		}

		// Where the opening happens. (A mod that starts the game elsewhere skips it: the player
		// is never here, so they aren't held back even though Out of Time never starts.)
		bool InOpeningPlace(RE::PlayerCharacter* a_player)
		{
			const auto cell = a_player->GetParentCell();
			if (cell && cell->worldSpace && cell->worldSpace->GetFormID() == PREWAR_WORLDSPACE) {
				return true;
			}
			// The first waking, the spouse taken: a cell of its own with no location, which read as out of the opening, and a
			// host's game (bHost) began to host in the middle of the scene (seen in a real new game, 2026-12-30). Only while the
			// pre-war quest runs: Kellogg's memory plays in the same cell, and an alternate start's player may come to that one
			// with Out of Time never done.
			if (cell && cell->GetFormID() == MURDER_SCENE) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(WAR_NEVER_CHANGES);
				return quest && (quest->data.flags & QUEST_RUNNING) && !(quest->data.flags & QUEST_COMPLETED);
			}
			for (auto location = a_player->currentLocation; location; location = location->parentLoc) {
				if (std::ranges::contains(VAULT_111_LOCATIONS, location->GetFormID())) {
					return true;
				}
			}
			return false;
		}

		bool Compute()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			return player && player->GetParentCell() && !PastTheVault() && InOpeningPlace(player);
		}

		// The game's own start, not just its places: an alternate start never runs Out of Time, so PastTheVault stays false
		// and a walk into Vault 111 is in those places too. Only Out of Time running says so, not the pre-war world: some
		// alternate starts make the character at its mirror and move the player on unnamed, and the pre-war world counted
		// would end their unnamed hold for good. An unnamed vanilla start is held there as unnamed instead, until the cryo
		// pod.
		bool InVanillaStart()
		{
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(OUT_OF_TIME);
			return quest && (quest->data.flags & QUEST_RUNNING);
		}

		bool PodOpened()
		{
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(OUT_OF_TIME);
			return quest && quest->currentStage >= POD_OPENS_STAGE;
		}
	}

	void SetShared(bool a_shared)
	{
		shared = a_shared;
	}

	bool Shared()
	{
		return shared;
	}

	bool IsStoryType(std::int8_t a_type)
	{
		return (a_type >= 1 && a_type <= 5) || a_type >= 8;
	}

	bool InOpening()
	{
		return opening != Opening::kNone;
	}

	Opening Why()
	{
		return opening;
	}

	bool InVaultStart()
	{
		return vaultStart;
	}

	bool OutOfPod()
	{
		return outOfPod;
	}

	bool WorldHeld()
	{
		return InOpening() && !escape.Together();
	}

	bool InVaultPlaces()
	{
		return vaultPlaces;
	}

	void Frame(bool a_unnamed, bool a_inSession, bool a_friendInVault)
	{
		const bool vault = Compute();
		vaultPlaces = vault;
		const auto hold = Decide(vault, vault && InVanillaStart(), a_unnamed);
		vaultStart = hold.vaultStart;
		const auto now = hold.opening;
		if (now != opening) {
			if (now == Opening::kNone || opening == Opening::kNone) {
				REX::INFO("Story: {} the opening{}", now != Opening::kNone ? "in" : "out of", now == Opening::kUnnamed ? " (a new character with no name yet)" : "");
			} else if (now == Opening::kUnnamed) {
				REX::INFO("Story: still in the opening (a new character with no name yet)");
			}
			opening = now;
		}
		outOfPod = vaultStart && PodOpened();
		const bool before = escape.Together();
		if (escape.Step(outOfPod, a_inSession, a_friendInVault) != before && opening != Opening::kNone) {
			REX::INFO("Story: Vault 111's world is {}", before ? "our own again" : "shared: a friend is escaping it too");
		}
	}

	std::string Describe()
	{
		return std::format("story: {} opening={}{} pod={} world={}", shared ? "shared" : "own", InOpening(), opening == Opening::kUnnamed ? " (unnamed)" : "", OutOfPod() ? "left" : "-",
			WorldHeld() ? "held" : "shared");
	}
}
