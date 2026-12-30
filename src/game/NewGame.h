#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

// Starting a new game from the main menu without its button, and, where the party's host chose it, skipping the day the bombs
// fall: the player makes their looks at the mirror as ever, and the game's own quickstart then puts them at the vault's gate
// with the elevator's scenes already over, on the way to the pod. The pods, the murder and the waking play as they are.
namespace NewGame
{
	using Clock = std::chrono::steady_clock;

	// What the skip does, step by step. Free of the game (tests/NewGameTests.cpp).
	class Skip
	{
	public:
		enum class Do
		{
			kNothing,
			kHideIntro,   // the intro film
			kNameSheet,   // the sheet for the name and SPECIAL, which the Vault-Tec salesman brings in the house
			kToTheVault,  // load the vault before the bombs
			kArrive,      // MQ101 at "inside the vault"
			kToThePod,    // MQ101 at "step into the pod"
		};

		struct Facts
		{
			bool inGame = false;      // the player is in a cell and nothing loads
			bool intro = false;       // the intro film is up
			bool mirror = false;      // the face editor is open
			bool sheet = false;       // the name and SPECIAL sheet is open
			bool inTheVault = false;  // in the vault's cell before the bombs
			bool settled = false;     // no menu or fade is up that a load would tear down
		};

		void Start() { *this = Skip{}; at = Step::kMirror; }
		void Stop() { at = Step::kOff; }
		[[nodiscard]] bool Going() const { return at != Step::kOff; }

		[[nodiscard]] Do Next(const Facts& a_facts, Clock::time_point a_now)
		{
			switch (at) {
			case Step::kMirror:
				if (a_facts.intro && !hidden) {
					hidden = true;
					return Do::kHideIntro;
				}
				if (a_facts.mirror) {
					seen = true;
				} else if (seen && a_facts.inGame && a_facts.settled) {
					if (Waited(a_now, AFTER_MIRROR)) {
						Go(Step::kSheet);
						return Do::kNameSheet;
					}
					return Do::kNothing;
				}
				since.reset();
				break;
			case Step::kSheet:
				if (a_facts.sheet) {
					seen = true;
					since.reset();
				} else if (seen ? a_facts.settled && Waited(a_now, AFTER_SHEET) : Waited(a_now, NO_SHEET)) {  // it never came: on without it
					Go(Step::kGate);
					return Do::kToTheVault;
				}
				break;
			case Step::kGate:
				if (!a_facts.inTheVault || !a_facts.inGame) {
					since.reset();
				} else if (Waited(a_now, IN_THE_VAULT)) {
					Go(Step::kElevator);
					return Do::kArrive;
				}
				break;
			case Step::kElevator:
				if (Waited(a_now, QUICKSTART)) {
					Go(Step::kOff);
					return Do::kToThePod;
				}
				break;
			case Step::kOff:
				break;
			}
			return Do::kNothing;
		}

		// How long each waits: the menus' closing, the cell's own scripts, and MQ101's quickstart stage, which takes several seconds
		// of its own (asked for the pod any sooner, it put the player back at the gate).
		static constexpr std::chrono::milliseconds AFTER_MIRROR{ 1500 };
		static constexpr std::chrono::milliseconds AFTER_SHEET{ 700 };
		static constexpr std::chrono::milliseconds NO_SHEET{ 6000 };
		static constexpr std::chrono::milliseconds IN_THE_VAULT{ 3000 };
		static constexpr std::chrono::milliseconds QUICKSTART{ 12000 };

	private:
		enum class Step
		{
			kOff,
			kMirror,
			kSheet,
			kGate,
			kElevator,
		};

		void Go(Step a_step)
		{
			at = a_step;
			seen = false;
			since.reset();
		}

		bool Waited(Clock::time_point a_now, std::chrono::milliseconds a_long)
		{
			if (!since) {
				since = a_now;
			}
			return a_now - *since >= a_long;
		}

		Step                             at = Step::kOff;
		bool                             seen = false;
		bool                             hidden = false;
		std::optional<Clock::time_point> since;
	};

	// The game's side (NewGame.cpp). Main thread.

	// At the game's data being ready: watches the menus the skip goes by.
	void Install();

	// New Game from the main menu, as its button and the question after it start it. a_toTheVault: with the skip. "" or why not.
	std::string Start(bool a_toTheVault);
	// Another save was loaded, or the player is back at the main menu: no skip goes on in it.
	void Cancel();
	void Frame();
	[[nodiscard]] std::string Describe();
}
