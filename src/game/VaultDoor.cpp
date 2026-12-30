#include "game/VaultDoor.h"

#include "Protocol.h"
#include "game/ConsoleQueue.h"
#include "game/GameStop.h"
#include "game/Papyrus.h"
#include "game/QuestStageLayout.h"
#include "game/SaveGuard.h"
#include "game/StageRules.h"
#include "game/Story.h"

namespace VaultDoor
{
	namespace
	{
		// Fallout4.esm's, which is 00 in every load order.
		constexpr std::uint32_t PANEL = 0x00091A49;      // MQ102GearDoorConsoleREF
		constexpr std::uint32_t GEAR_DOOR = 0x000330C3;  // Vault111GearDoorREF
		constexpr std::uint32_t PIPBOY = 0x00021B3B;
		constexpr std::uint32_t PIPBOY_DUSTY = 0x0006D7B8;
		constexpr std::uint16_t PIPBOY_TAKEN = 6;
		constexpr std::uint16_t DOOR_MOVES = 8;
		constexpr std::uint16_t AT_LIFT = 97;  // of DialogueVault111

		Book          book;
		std::uint32_t told = 0, opened = 0, forcedOpen = 0, given = 0;

		RE::TESQuest* Quest(std::uint32_t a_id) { return RE::TESForm::GetFormByID<RE::TESQuest>(a_id); }

		std::int32_t Held(RE::PlayerCharacter* a_player, std::uint32_t a_item)
		{
			const auto    item = RE::TESForm::GetFormByID<RE::TESBoundObject>(a_item);
			std::uint32_t count = 0;
			if (item) {
				a_player->GetItemCount(count, item, false);
			}
			return static_cast<std::int32_t>(count);
		}

		void Play(std::uint32_t a_ref, const char* a_animation)
		{
			if (const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_ref)) {
				Papyrus::CallMethod(ref, "ObjectReference", "PlayAnimation", true, RE::BSFixedString{ a_animation });
			}
		}

		// The player's AddItem, EquipItem or RemoveItem with one item: its script object, then a_rest's arguments.
		void ItemCall(RE::PlayerCharacter* a_player, std::string_view a_function, std::uint32_t a_item, const std::function<void(RE::BSScrapArray<RE::BSScript::Variable>&)>& a_rest)
		{
			const auto armor = RE::TESForm::GetFormByID<RE::TESObjectARMO>(a_item);
			const auto item = armor ? Papyrus::BoundObject(armor, "Armor", true) : nullptr;
			const auto self = Papyrus::BoundObject(static_cast<RE::Actor*>(a_player), "Actor", true);
			if (!item || !self || !Papyrus::CallOn(self, a_function, [&](RE::BSScrapArray<RE::BSScript::Variable>& a_args) {
					a_args.emplace_back() = item;
					a_rest(a_args);
				})) {
				REX::WARN("VaultDoor: could not call {} for {:08X}", a_function, a_item);
			}
		}

		void Do(Act a_act, RE::PlayerCharacter* a_player, std::vector<std::vector<std::uint8_t>>& a_out)
		{
			const auto quest = Quest(StageRules::MQ102);
			const auto tell = [&](std::uint16_t a_stage) {
				a_out.push_back(Protocol::Encode(Protocol::QuestStage{ StageRules::MQ102, a_stage }, Protocol::MessageType::kReportQuestStage));
				++told;
			};
			switch (a_act) {
			case Act::kTellPanel:
				tell(StageRules::VAULT_PANEL);
				REX::INFO("VaultDoor: our player is at Vault 111's console; told");
				break;
			case Act::kTellDoor:
				tell(StageRules::VAULT_DOOR);
				REX::INFO("VaultDoor: our player opened Vault 111's gear door; told");
				break;
			case Act::kGlass:
				Play(PANEL, "Stage2");
				REX::INFO("VaultDoor: a friend is at Vault 111's console");
				break;
			case Act::kPress:
				++opened;
				REX::INFO("VaultDoor: a friend opened Vault 111's gear door; opening ours");
				if (const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(PANEL)) {
					Papyrus::CallMethod(ref, "ObjectReference", "SetDestroyed", true, true);
				}
				Papyrus::CallMethod(quest, "MQ03QuestScript", "StartKlaxonSound", false);
				ConsoleQueue::Run(std::format("setstage {:08X} {}", StageRules::MQ102, StageRules::VAULT_DOOR));
				break;
			case Act::kForce:
				++forcedOpen;
				REX::WARN("VaultDoor: the panel's animation did not open the gear door; opening it without");
				Papyrus::CallMethod(quest, "MQ03QuestScript", "StopKlaxonSound", false);
				Play(GEAR_DOOR, "Stage2");
				ConsoleQueue::Run(std::format("setstage {:08X} {}", StageRules::MQ102, DOOR_MOVES));
				break;
			case Act::kGive:
				++given;
				REX::INFO("VaultDoor: a friend used the console for us; giving our player the clean Pip-Boy it would have");
				ItemCall(a_player, "AddItem", PIPBOY, [](auto& a_args) {
					a_args.emplace_back() = std::int32_t{ 1 };
					a_args.emplace_back() = true;  // silent
				});
				break;
			case Act::kWear:
				ItemCall(a_player, "EquipItem", PIPBOY, [](auto& a_args) {
					a_args.emplace_back() = false;
					a_args.emplace_back() = true;  // silent
				});
				ItemCall(a_player, "RemoveItem", PIPBOY_DUSTY, [](auto& a_args) {
					a_args.emplace_back() = std::int32_t{ 1 };
					a_args.emplace_back() = true;  // silent
					a_args.emplace_back();         // to nobody
				});
				break;
			case Act::kNone:
				break;
			}
		}
	}

	bool Take(std::uint32_t a_quest, std::uint16_t a_stage)
	{
		if (!StageRules::IsVaultDoor(StageRules::File::kFallout4, a_quest, a_stage)) {
			return false;
		}
		if (a_stage == StageRules::VAULT_PANEL) {
			book.TakePanel();
		} else {
			book.TakeDoor();
		}
		return true;
	}

	void Frame(std::vector<std::vector<std::uint8_t>>& a_out)
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		Look       look;
		look.inVault = player && Story::OutOfPod();
		if (look.inVault) {
			const auto quest = Quest(StageRules::MQ102);
			const auto talk = Quest(StageRules::DIALOGUE_VAULT111);
			const auto here = [](std::uint32_t a_ref) {
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_ref);
				return ref && !ref->IsDeleted() && ref->Get3D() && ref->GetParentCell();
			};
			const auto done = [&](std::uint16_t a_stage) { return quest && QuestStageLayout::IsStageDone(quest, a_stage); };
			look.shared = !Story::WorldHeld();
			look.loaded = here(PANEL) && here(GEAR_DOOR);
			look.canApply = !GameStop::Now();
			look.pipboyTaken = done(PIPBOY_TAKEN);
			look.panelUsed = done(StageRules::VAULT_PANEL);
			look.moving = done(DOOR_MOVES);
			look.pressed = done(StageRules::VAULT_DOOR);
			look.atLift = talk && QuestStageLayout::IsStageDone(talk, AT_LIFT);
			if (look.pressed && !look.panelUsed) {
				look.hasPipboy = Held(player, PIPBOY) > 0;
				look.hasDusty = Held(player, PIPBOY_DUSTY) > 0;
			}
		}
		Do(book.See(look, Clock::now()), player, a_out);
	}

	void Clear() { book.Clear(); }

	std::string Describe() { return std::format("vaultDoor={}/{}/{}/{}", told, opened, forcedOpen, given); }
}
