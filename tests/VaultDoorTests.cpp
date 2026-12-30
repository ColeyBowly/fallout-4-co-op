// VaultDoor's rules: Vault 111's gear door for friends who escape together.

#include "Test.h"

#include "StageAuthority.h"
#include "game/StageRules.h"
#include "game/VaultDoor.h"

#include <chrono>
#include <vector>

using VaultDoor::Act;
using VaultDoor::Book;
using VaultDoor::Look;
using namespace std::chrono_literals;

namespace
{
	const auto T0 = VaultDoor::Clock::time_point{} + 1h;

	Look InVault()
	{
		Look look;
		look.inVault = look.shared = look.loaded = look.canApply = true;
		look.hasDusty = true;
		return look;
	}

	// One friend's game, whose looks change as its acts would change them.
	struct Game
	{
		Book                          book;
		Look                          look = InVault();
		VaultDoor::Clock::time_point  now = T0;
		std::vector<Act>              did;

		void Run(std::chrono::milliseconds a_for)
		{
			for (const auto until = now + a_for; now < until; now += 500ms) {
				const auto act = book.See(look, now);
				if (act == Act::kNone) {
					continue;
				}
				did.push_back(act);
				if (act == Act::kPress) {
					look.pressed = true;
				} else if (act == Act::kGive) {
					look.hasPipboy = true;
				} else if (act == Act::kWear) {
					look.wearsPipboy = true;
				} else if (act == Act::kDrop) {
					look.hasDusty = false;
				}
			}
		}
	};
}

TEST("vault door: a friend at the console lifts our glass, their press is ours, and the Pip-Boy follows ours from the skeleton")
{
	Game game;
	game.Run(5s);
	CHECK(game.did.empty());
	game.book.TakePanel();
	game.Run(10s);
	CHECK((game.did == std::vector{ Act::kGlass }));
	game.book.TakeDoor();
	game.Run(500ms);
	CHECK((game.did == std::vector{ Act::kGlass, Act::kPress }));  // at once: the glass is up
	game.look.moving = true;
	game.Run(30s);
	CHECK(game.did.size() == 2);  // no Pip-Boy yet
	game.look.pipboyTaken = true;
	game.Run(30s);
	CHECK((game.did == std::vector{ Act::kGlass, Act::kPress, Act::kGive, Act::kWear, Act::kDrop }));
}

TEST("vault door: opened before we came, it opens once the vault has been loaded a moment, glass first")
{
	Game game;
	game.look.loaded = false;
	game.book.TakePanel();
	game.book.TakeDoor();
	game.Run(20s);
	CHECK(game.did.empty());
	game.look.loaded = true;
	game.Run(1500ms);
	CHECK(game.did.empty());
	game.Run(1s);
	CHECK((game.did == std::vector{ Act::kGlass }));
	game.Run(2s);
	CHECK((game.did == std::vector{ Act::kGlass, Act::kPress }));
}

TEST("vault door: our own press is told once, also to a friend who comes later, and nothing is done to our own door")
{
	Game game;
	game.look.shared = false;  // alone in the vault so far
	game.look.panelUsed = game.look.pressed = game.look.moving = true;
	game.Run(5s);
	CHECK(game.did.empty());
	game.look.shared = true;
	game.Run(30s);
	CHECK((game.did == std::vector{ Act::kTellDoor }));
	game.book.TakePanel();
	game.book.TakeDoor();
	game.Run(30s);
	CHECK(game.did.size() == 1);

	Game live;
	live.look.panelUsed = true;
	live.Run(5s);
	CHECK((live.did == std::vector{ Act::kTellPanel }));
	live.look.pressed = live.look.moving = true;
	live.Run(5s);
	CHECK((live.did == std::vector{ Act::kTellPanel, Act::kTellDoor }));
}

TEST("vault door: both at their consoles, each goes by their own; one who never presses is let out by the friend's")
{
	Game game;
	game.look.panelUsed = true;
	game.Run(1s);
	game.did.clear();
	game.book.TakePanel();
	game.book.TakeDoor();
	game.Run(20s);
	CHECK(game.did.empty());
	Game other = game;
	other.look.pressed = other.look.moving = true;
	other.Run(30s);
	CHECK((other.did == std::vector{ Act::kTellDoor }));
	game.Run(20s);
	CHECK((game.did == std::vector{ Act::kPress, Act::kTellDoor }));
}

TEST("vault door: a door the panel didn't open is opened without it, after a load too")
{
	Game game;
	game.look.pressed = true;
	game.Run(10s);
	CHECK(game.did.empty());
	game.Run(30s);
	CHECK((game.did == std::vector{ Act::kForce }));
}

TEST("vault door: reaching the lift without a Pip-Boy gives it, and one put on already is left")
{
	Game game;
	game.look.pressed = game.look.moving = game.look.atLift = true;
	game.Run(10s);
	CHECK((game.did == std::vector{ Act::kGive, Act::kWear, Act::kDrop }));

	Game worn;
	worn.look.pressed = worn.look.moving = worn.look.pipboyTaken = worn.look.hasPipboy = worn.look.wearsPipboy = true;
	worn.look.hasDusty = false;
	worn.Run(10s);
	CHECK(worn.did.empty());
}

TEST("vault door: the dusty Pip-Boy stays until the clean one is on the arm, and a step that never takes is given up")
{
	Book book;
	auto look = InVault();
	look.pressed = look.moving = look.pipboyTaken = true;
	auto       now = T0;
	const auto run = [&] {
		std::vector<Act> did;
		for (int i = 0; i < 120; ++i, now += 500ms) {
			if (const auto act = book.See(look, now); act != Act::kNone) {
				did.push_back(act);
			}
		}
		return did;
	};
	CHECK((run() == std::vector{ Act::kGive, Act::kGive, Act::kGive }));  // the call that did nothing in the real game
	look.hasPipboy = true;
	CHECK((run() == std::vector{ Act::kWear, Act::kWear, Act::kWear }));  // never the dusty one gone meanwhile
	look.wearsPipboy = true;
	CHECK((run() == std::vector{ Act::kDrop, Act::kDrop, Act::kDrop }));
	look.hasDusty = false;
	CHECK(run().empty());
	look.wearsPipboy = false;  // taken off by our player
	CHECK(run().empty());
}

TEST("vault door: a new character alone in the vault keeps it shut, and one still in the pod gets the friend's press once out")
{
	Game game;
	game.look.shared = false;
	game.book.TakePanel();
	game.book.TakeDoor();
	game.Run(20s);
	CHECK(game.did.empty());

	Game pod;
	pod.look.inVault = false;
	pod.book.TakeDoor();
	pod.Run(20s);
	CHECK(pod.did.empty());
	pod.look.inVault = true;
	pod.Run(5s);
	CHECK((pod.did == std::vector{ Act::kGlass, Act::kPress }));
	pod.book.Clear();  // a save loaded: only the session's answer to it counts
	pod.look = InVault();
	pod.Run(20s);
	CHECK(pod.did.size() == 2);

	// The friend goes just after the glass went up for their press: the door opens all the same.
	Game left;
	left.book.TakeDoor();
	left.Run(2500ms);
	CHECK((left.did == std::vector{ Act::kGlass }));
	left.look.shared = false;
	left.Run(5s);
	CHECK((left.did == std::vector{ Act::kGlass, Act::kPress }));
}

TEST("vault door: its two stages are the only ones of the opening the server takes")
{
	using StageAuthority::Refusal;
	const StageAuthority::Quest quest{ "Fallout4.esm", StageRules::MQ102 };
	for (std::uint16_t stage = 0; stage < StageRules::MQ102_OUT_OF_THE_VAULT; ++stage) {
		const bool door = stage == StageRules::VAULT_PANEL || stage == StageRules::VAULT_DOOR;
		CHECK(StageRules::IsOpening(StageRules::File::kFallout4, StageRules::MQ102, stage));  // no other part of us shares any
		CHECK(StageAuthority::Judge(quest, stage, false) == (door ? Refusal::kNone : Refusal::kOpening));
	}
	CHECK(!StageRules::IsVaultDoor(StageRules::File::kFallout4, StageRules::DIALOGUE_VAULT111, StageRules::VAULT_DOOR));
	CHECK(!StageRules::IsVaultDoor(StageRules::File::kCoast, StageRules::MQ102, StageRules::VAULT_DOOR));
}
