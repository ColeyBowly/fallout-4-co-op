#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Vault 111's big gear door, for friends who escape the vault together (Story::Escape). In the game's files the door is
// opened by the console's own sequence in the game of the player who uses it, and nothing of it reaches anybody else's:
// in two real games (2026-12-30) the friend's door stood open with its klaxons and lights while the host's stayed shut
// and silent beside it. What the scripts do (QF_MQ102_0001CC2A, MQ03QuestScript, MQ03ControlPanelScript):
//   - Out of Time (MQ102) 6: the Pip-Boy from the skeleton is on the arm.
//   - 7, set by the console once 6 is done: the clean Pip-Boy (00021B3B) takes the dusty one's place (0006D7B8), and the
//     player plugs in. The panel's glass lifts ("Stage2").
//   - The button: the klaxon's sound starts, then 9: the panel plays "Stage3", which ends in its event "stage4", and on that
//     the quest's script opens the gear door, turns the lights on and sets 8. "Stage3" does nothing with the glass still down.
//     9 also shuts the control room's two ordinary doors.
// So 7 and 9 are shared here (kReportQuestStage, kept by the server and replayed as any stage) and nothing else of the
// opening is: on a friend's 7 our panel's glass lifts, on their 9 our button goes down by itself. The console is then dead
// (SetDestroyed): pressed again it would start the klaxon once more with nothing left to stop it. The player whose door a
// friend opened never gets 7, so the clean Pip-Boy is given here: once they have taken theirs, or as they reach the lift
// without it. Kept free of the game so it can be tested; VaultDoor.cpp has the game's side.
namespace VaultDoor
{
	using Clock = std::chrono::steady_clock;

	// What the game says at a look.
	struct Look
	{
		bool inVault = false;       // in Vault 111's opening of the game's own start, out of the pod (Story::OutOfPod)
		bool shared = false;        // the vault's world is shared (not Story::WorldHeld)
		bool loaded = false;        // the panel and the gear door are here (have their 3D)
		bool canApply = false;      // in the world, no menu pausing scripts
		bool pipboyTaken = false;   // 6
		bool panelUsed = false;     // 7: our player used the console
		bool moving = false;        // 8: the gear door is opening, or open
		bool pressed = false;       // 9
		bool atLift = false;        // our player has reached the lift (DialogueVault111 97)
		bool hasPipboy = false;     // the clean one
		bool wearsPipboy = false;   // ... on the arm
		bool hasDusty = false;
	};

	enum class Act
	{
		kNone,
		kTellPanel,  // our player is at the console: tell the others
		kTellDoor,   // our player opened the door
		kGlass,      // a friend is at the console: lift our panel's glass
		kPress,      // a friend pressed the button: so does ours, and our console is done with
		kForce,      // the panel's animation never came to its end: open the door without it
		kGive,       // the clean Pip-Boy
		kWear,       // ... on the arm
		kDrop,       // ... and the dusty one gone, only then: an arm without either has no Pip-Boy to open
	};

	class Book
	{
	public:
		static constexpr auto SETTLE = std::chrono::seconds(2);      // the vault loaded this long before anything is played in it
		static constexpr auto GLASS = std::chrono::seconds(2);       // the glass takes this long to lift (the game's other vault consoles wait as long)
		static constexpr auto OWN = std::chrono::seconds(30);        // our player's own time at the console, before a friend's press opens ours all the same
		static constexpr auto STUCK = std::chrono::seconds(12);      // the button down, and the door not moving this long after
		static constexpr auto GIVE_AGAIN = std::chrono::seconds(5);  // an item's step asked for and not seen
		static constexpr int  GIVE_TRIES = 3;                        // each step this often, then our player keeps what they have

		// A friend's stage, now or before we joined.
		void TakePanel() { friendAtPanel = true; }
		void TakeDoor() { friendPressed = true; }

		Act See(const Look& a_look, Clock::time_point a_now)
		{
			if (!a_look.inVault) {
				// The session's word stays: it may come while our player is still in the pod.
				const bool panel = friendAtPanel, door = friendPressed;
				*this = Book{};
				friendAtPanel = panel;
				friendPressed = door;
				return Act::kNone;
			}
			const auto since = [&](std::optional<Clock::time_point>& a_from, bool a_is) {
				if (!a_is) {
					a_from.reset();
				} else if (!a_from) {
					a_from = a_now;
				}
				return a_from ? a_now - *a_from : Clock::duration{};
			};
			const bool settled = since(loadedSince, a_look.loaded) >= SETTLE;
			const auto atConsole = since(ownSince, a_look.panelUsed && !a_look.pressed);
			const auto waiting = since(pressedSince, a_look.pressed && !a_look.moving);
			// Ours goes to the others: the press alone, if it is that far already (a friend who came later).
			if (a_look.shared && a_look.panelUsed) {
				if (a_look.pressed && !std::exchange(toldDoor, true)) {
					return Act::kTellDoor;
				}
				if (!a_look.pressed && !std::exchange(toldPanel, true)) {
					return Act::kTellPanel;
				}
			}
			if (!a_look.canApply) {
				return Act::kNone;
			}
			if (a_look.pressed) {
				if (a_look.panelUsed) {
					return Act::kNone;  // our own: the game does the rest
				}
				if (!a_look.moving) {
					return settled && waiting >= STUCK && !std::exchange(forced, true) ? Act::kForce : Act::kNone;
				}
				return Pipboy(a_look, a_now);
			}
			// Once the button is asked for it goes down, also with the friend gone: nothing is left half done.
			if (!settled || (!a_look.shared && !glassAt) || !(friendAtPanel || friendPressed)) {
				return Act::kNone;
			}
			if (a_look.panelUsed) {
				return friendPressed && atConsole >= OWN && Press(a_now) ? Act::kPress : Act::kNone;
			}
			if (!glassAt) {
				glassAt = a_now;
				return Act::kGlass;
			}
			return friendPressed && a_now - *glassAt >= GLASS && Press(a_now) ? Act::kPress : Act::kNone;
		}

		// A save loaded, or the session ended.
		void Clear() { *this = Book{}; }

	private:
		bool Press(Clock::time_point a_now)
		{
			if (pressAt && a_now - *pressAt < STUCK) {
				return false;
			}
			pressAt = a_now;
			return true;
		}

		Act Pipboy(const Look& a_look, Clock::time_point a_now)
		{
			if (!a_look.pipboyTaken && !a_look.atLift) {
				return Act::kNone;
			}
			// One step at a look, each once the one before is seen done.
			const auto step = !a_look.hasPipboy ? Act::kGive : !a_look.wearsPipboy ? Act::kWear : a_look.hasDusty ? Act::kDrop : Act::kNone;
			if (step != itemStep) {
				itemStep = step;
				itemTries = 0;
			} else if (askedAt && a_now - *askedAt < GIVE_AGAIN) {
				return Act::kNone;
			}
			if (step == Act::kNone || itemTries >= GIVE_TRIES || itemsDone) {
				itemsDone |= step == Act::kNone;  // from now on it is theirs, to take off too
				return Act::kNone;
			}
			++itemTries;
			askedAt = a_now;
			return step;
		}

		bool                             friendAtPanel = false, friendPressed = false;
		bool                             toldPanel = false, toldDoor = false;
		bool                             forced = false;
		bool                             itemsDone = false;
		Act                              itemStep = Act::kNone;
		int                              itemTries = 0;
		std::optional<Clock::time_point> loadedSince, ownSince, pressedSince, glassAt, pressAt, askedAt;
	};

	// ---- the game's side (main thread) ----

	// A stage of the session's (by this game's IDs), if it is one of this door's: false when it isn't.
	[[nodiscard]] bool Take(std::uint32_t a_quest, std::uint16_t a_stage);
	// Twice a second, in the world. What it has to tell the others is added to a_out as packets for the server.
	void Frame(std::vector<std::vector<std::uint8_t>>& a_out);
	// A save loaded, a new game, or the session ended.
	void Clear();
	[[nodiscard]] std::string Describe();
}
