#include "game/TalkTogether.h"

#include "Text.h"
#include "game/DialogueList.h"
#include "game/HookChain.h"
#include "game/HostRules.h"
#include "game/Hud.h"
#include "game/MenuInput.h"
#include "game/OpenMenus.h"
#include "game/GameStop.h"
#include "game/RemotePlayers.h"
#include "game/Story.h"
#include "game/TalkVotes.h"

#include <atomic>
#include <chrono>
#include <format>
#include <limits>
#include <mutex>
#include <utility>

namespace TalkTogether
{
	namespace
	{
		using TalkVotes::Clock;
		using Texts = TalkVotes::Teller::Texts;

		constexpr float       RANGE = 1400.0f;           // as far as a friend's lines are heard (Conversations.cpp's HEAR_RANGE)
		constexpr std::size_t ADVANCE_MOVIE_INDEX = 0x04;  // IMenu::AdvanceMovie
		constexpr auto        READ_EVERY = std::chrono::milliseconds(100);
		constexpr std::size_t CALL_INDEX = 0x01;           // FunctionHandler::Call: what the menu's movie asks of the game
		constexpr std::uintptr_t ON_BUTTON_RELEASE = 1;    // the number DialogueMenu gave its movie's onButtonRelease(choice) (+1043BC0)

		// The game's names and keys for the four choices, as the menu's own handler takes them (DirectInput: down, right, left, up).
		struct ChoiceKey
		{
			const char*   event;
			std::uint32_t key;
		};
		constexpr std::array<ChoiceKey, Protocol::TALK_CHOICES> CHOICE_KEYS{ { { "MultiActivateA", 0xD0 }, { "MultiActivateB", 0xCD }, { "MultiActivateX", 0xCB }, { "MultiActivateY", 0xC8 } } };

		// The four buttons' texts in the game's DialogueMenu.swf, in the order the game numbers them.
		constexpr std::array<const char*, Protocol::TALK_CHOICES> PATHS{
			"root.Menu_mc.FadeHolder_mc.Positive.Holder.Button_mc.textField_tf.text",
			"root.Menu_mc.FadeHolder_mc.Negative.Holder.Button_mc.textField_tf.text",
			"root.Menu_mc.FadeHolder_mc.Neutral.Holder.Button_mc.textField_tf.text",
			"root.Menu_mc.FadeHolder_mc.Question.Holder.Button_mc.textField_tf.text",
		};

		using AdvanceFn = void (*)(RE::IMenu*, float, std::uint64_t);
		AdvanceFn original = nullptr;

		// The menu's update reads, the main thread takes.
		std::mutex                 readLock;
		Texts                      read;  // under readLock
		std::atomic<std::uint32_t> reads{ 0 };
		std::atomic<std::uint32_t> unreadable{ 0 };
		Clock::time_point          nextRead{};  // the menu's update only

		// Main thread.
		TalkVotes::Board                       board;
		TalkVotes::Teller                      teller;
		std::uint32_t                          self = 0;
		std::vector<std::vector<std::uint8_t>> outgoing;
		std::uint32_t                          told = 0, heard = 0, suggested = 0;

		// The vote (HostRules: talkVotes). The menu's handler reads `holding` and leaves the press; the rest is the main thread's.
		using CallFn = void (*)(Scaleform::GFx::FunctionHandler*, const Scaleform::GFx::FunctionHandler::Params&);
		constexpr int              NO_CHOICE = -1;
		CallFn                     menuCall = nullptr;
		std::atomic<bool>          holding{ false };
		std::atomic<int>           heldPress{ NO_CHOICE };
		TalkVotes::Ballot          ballot;
		std::vector<std::uint32_t> voters;  // friends who can vote on our choices now
		std::uint32_t              held = 0, votesGiven = 0, outvoted = 0;

		std::atomic<bool>          ruleOn{ false };  // for the menu's update

		// The player's pick in the dialogue menu, held back while friends vote on it.
		bool Hold(std::size_t a_choice)
		{
			if (!holding || a_choice >= Protocol::TALK_CHOICES) {
				return false;
			}
			heldPress = static_cast<int>(a_choice);
			return true;
		}

		// The same in a dialogue mod's list, which hides itself on any pick.
		bool HoldInList(std::size_t a_choice)
		{
			if (!Hold(a_choice)) {
				return false;
			}
			DialogueList::ShowAgain();
			return true;
		}

		void OnMenuCall(Scaleform::GFx::FunctionHandler* a_this, const Scaleform::GFx::FunctionHandler::Params& a_params)
		{
			if (holding && reinterpret_cast<std::uintptr_t>(a_params.userData) == ON_BUTTON_RELEASE && a_params.argCount == 1 && a_params.args) {
				if (DialogueList::Up()) {
					if (const auto choice = DialogueList::ChoiceOf(a_params); choice && HoldInList(*choice)) {
						return;
					}
				} else if (a_params.args[0].IsUInt() && Hold(a_params.args[0].GetUInt())) {
					return;
				}
			}
			menuCall(a_this, a_params);
		}

		[[nodiscard]] bool VoteOn()
		{
			return HostRules::InSession() && HostRules::Get().talkVotes;
		}

		void Read(RE::IMenu* a_menu)
		{
			Texts      now;
			const auto menu = static_cast<RE::DialogueMenu*>(a_menu);
			if (menu->areButtonsShown && menu->uiMovie) {
				const auto at = Clock::now();
				if (at < nextRead) {
					return;
				}
				nextRead = at + READ_EVERY;
				const bool list = DialogueList::Is(menu->uiMovie.get());
				if (list) {
					now = DialogueList::Read(menu->uiMovie.get(), ruleOn);
				}
				for (std::size_t i = 0; !list && i < now.size(); ++i) {
					Scaleform::GFx::Value text;
					if (menu->uiMovie->GetVariable(&text, PATHS[i]) && text.IsString()) {
						now[i] = text.GetString();
					} else if (unreadable++ == 0) {
						// Another mod's dialogue menu can be laid out its own way: friends then see the lines and no choices.
						REX::WARN("TalkTogether: the dialogue menu has no text where the game's own has it ({}); friends aren't shown our choices", PATHS[i]);
					}
				}
				++reads;
			}
			std::scoped_lock l{ readLock };
			read = std::move(now);
		}

		void Advance(RE::IMenu* a_this, float a_timeDelta, std::uint64_t a_time)
		{
			original(a_this, a_timeDelta, a_time);
			if (Hud::IsSettled()) {
				if (a_this->uiMovie && DialogueList::Up()) {
					DialogueList::Update(a_this->uiMovie.get());
				}
				Read(a_this);
			}
		}

		// The directional pad opens the game's favorites (QuickkeyUp to QuickkeyRight): while a friend beside us has choices up
		// those presses are ours instead. Taken from the frame's events as the game hands them to its menus' controls, before
		// any of its handlers looks at them; one marked as stopped is skipped by them all.
		using InputFn = void (*)(RE::BSInputEventReceiver*, const RE::InputEvent*);
		constexpr int     NO_PRESS = -1;
		InputFn           menuInput = nullptr;
		TalkVotes::PadPress padPress;             // the game's input only
		std::atomic<bool> watchingNow{ false };   // from Frame
		std::atomic<int>  padChoice{ NO_PRESS };  // for the next Frame
		bool              padLooked = false;      // main thread

		void OnMenuInput(RE::BSInputEventReceiver* a_this, const RE::InputEvent* a_queue)
		{
			for (auto event = const_cast<RE::InputEvent*>(a_queue); event; event = event->next) {
				if (event->device != RE::INPUT_DEVICE::kGamepad) {
					continue;
				}
				const auto button = event->As<RE::ButtonEvent>();
				if (!button) {
					continue;
				}
				const bool down = button->value > 0.0f;
				const auto taken = padPress.Look(static_cast<std::uint32_t>(button->idCode), down, down && button->heldDownSecs == 0.0f, watchingNow);
				if (taken.choice) {
					padChoice = static_cast<int>(*taken.choice);
				}
				if (taken.ours) {
					event->handled = RE::InputEvent::HANDLED_RESULT::kStop;
				}
			}
			menuInput(a_this, a_queue);
		}

		// Once the game has made its menus' controls, whose class is then seen to be the one hooked.
		void HookPad()
		{
			const auto controls = padLooked ? nullptr : RE::MenuControls::GetSingleton();
			if (!controls) {
				return;
			}
			padLooked = true;
			const auto slot = RE::VTABLE::MenuControls[0].address();  // slot 0: PerformInputProcessing
			if (*reinterpret_cast<const std::uintptr_t*>(controls) != slot) {
				REX::WARN("TalkTogether: the menus' controls aren't of the class known here; a controller can't suggest an answer");
				return;
			}
			HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), 0), "TalkTogether: the menus' input");
			menuInput = *reinterpret_cast<InputFn*>(slot);
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&OnMenuInput));
			REX::INFO("TalkTogether: hooked the menus' input");
		}

		// What our player can answer now: nothing once the menu is gone, whose update then says no more.
		Texts Ours()
		{
			if (!OpenMenus::Open(OpenMenus::Menu::kDialogue)) {
				DialogueList::Clear();
				std::scoped_lock l{ readLock };
				read = {};
				return {};
			}
			std::scoped_lock l{ readLock };
			return read;
		}

		// The nearest friend within hearing who has choices up, while our player is free to look.
		std::uint32_t Beside()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (self == 0 || !player || board.Talks().empty() || GameStop::Now() || OpenMenus::TakesDirections()) {
				return 0;
			}
			std::uint32_t nearest = 0;
			float         least = RANGE;
			for (const auto& [id, talk] : board.Talks()) {
				if (id == self) {
					continue;
				}
				if (const auto at = RemotePlayers::PositionOf(id)) {
					if (const float distance = at->GetDistance(player->data.location); distance <= least) {
						least = distance;
						nearest = id;
					}
				}
			}
			return nearest;
		}
	}

	namespace
	{
		// The friends who see our choices and can press a key for one: beside us, up, and in no menu or talk of their own.
		std::vector<std::uint32_t> Voters()
		{
			std::vector<std::uint32_t> out;
			const auto                 player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return out;
			}
			for (const auto& friendly : RemotePlayers::List()) {
				if (friendly.menu != Protocol::MenuKind::kNone || friendly.loading || friendly.unreachable || !RemotePlayers::Up(friendly.id) || RemotePlayers::Silent(friendly.id) || board.Of(friendly.id)) {
					continue;
				}
				if (const auto at = RemotePlayers::PositionOf(friendly.id); at && at->GetDistance(player->data.location) <= RANGE) {
					out.push_back(friendly.id);
				}
			}
			return out;
		}

		void StopVote()
		{
			holding = false;
			heldPress = NO_CHOICE;
			ballot.Clear();
			voters.clear();
		}

		// Our own choices, voted on: our press held back becomes our vote, and the answer that wins is pressed for us.
		void Vote(TalkVotes::Clock::time_point a_now)
		{
			ruleOn = VoteOn();
			const int press = heldPress.exchange(NO_CHOICE);
			if (!OpenMenus::Open(OpenMenus::Menu::kDialogue) || (!VoteOn() && press == NO_CHOICE && !holding)) {
				StopVote();
				return;
			}
			voters = VoteOn() ? Voters() : std::vector<std::uint32_t>{};
			const auto step = ballot.Frame(board.Of(self), self, voters, press != NO_CHOICE ? std::optional{ static_cast<std::size_t>(press) } : std::nullopt, a_now);
			if (step.vote) {
				const auto talk = board.Of(self);
				const Protocol::TalkSuggestion word{ self, self, talk->choices.number, static_cast<std::uint8_t>(*step.vote) };
				if (board.Suggest(word, true)) {
					outgoing.push_back(Protocol::Encode(word));
					++held;
				}
			}
			if (step.give) {
				const auto& key = CHOICE_KEYS[*step.give];
				holding = false;
				std::string why;
				if (DialogueList::Up()) {
					DialogueList::Give(*step.give);
				} else {
					why = MenuInput::Tap(OpenMenus::NAMES[static_cast<std::size_t>(OpenMenus::Menu::kDialogue)], key.event, key.key);
				}
				REX::INFO("TalkTogether: the vote gives answer {}{}", *step.give, why.empty() ? "" : ": not taken, " + why);
				if (const auto talk = board.Of(self); talk && why.empty()) {
					++votesGiven;
					if (const auto own = talk->votes.find(self); own != talk->votes.end() && own->second != *step.give) {
						++outvoted;
						Hud::Notify(Text::Format("talk.outvoted", { { "choice", talk->choices.texts[*step.give] } }));
					}
				}
			}
			holding = VoteOn() && ballot.Holds(board.Of(self), voters, a_now);
		}
	}

	void Install()
	{
		const auto vtable = RE::VTABLE::DialogueMenu[0].address();
		const auto slot = vtable + sizeof(void*) * ADVANCE_MOVIE_INDEX;
		HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), 0), "TalkTogether: the dialogue menu's update");
		original = *reinterpret_cast<AdvanceFn*>(slot);
		REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&Advance));
		const auto call = vtable + sizeof(void*) * CALL_INDEX;
		HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(call), 0), "TalkTogether: the dialogue menu's picks");
		menuCall = *reinterpret_cast<CallFn*>(call);
		REL::WriteSafeData(call, reinterpret_cast<std::uintptr_t>(&OnMenuCall));
		DialogueList::OnPick(&HoldInList);
		REX::INFO("TalkTogether: hooked the dialogue menu's update and picks (vtable {:X})", vtable);
	}

	void Frame(std::uint32_t a_self)
	{
		self = a_self;
		if (self == 0) {
			watchingNow = false;
			StopVote();
			return;
		}
		const auto now = Clock::now();
		HookPad();
		board.Expire(self, now);
		if (const int choice = padChoice.exchange(NO_PRESS); choice != NO_PRESS) {
			Press(static_cast<std::size_t>(choice));
		}
		watchingNow = Beside() != 0;
		// The opening is each player's own: nobody is beside them there.
		const auto ours = Story::InOpening() || !RemotePlayers::Any() ? Texts{} : Ours();
		if (const auto say = teller.Say(self, ours, now)) {
			board.Hear(*say, now);
			outgoing.push_back(Protocol::Encode(*say));
			++told;
		}
		Vote(now);
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void Hear(const Protocol::TalkChoices& a_choices)
	{
		if (a_choices.playerId != 0 && a_choices.playerId != self) {
			board.Hear(a_choices, Clock::now());
			++heard;
		}
	}

	void Hear(const Protocol::TalkSuggestion& a_word)
	{
		if (a_word.playerId != self && board.Suggest(a_word, VoteOn())) {
			++suggested;
		}
	}

	void OnPlayerLeft(std::uint32_t a_player)
	{
		board.Gone(a_player);
	}

	void Reset()
	{
		board.Clear();
		teller.Reset();
		StopVote();
		outgoing.clear();
		self = 0;
		watchingNow = false;
		padChoice = NO_PRESS;
	}

	bool Watching()
	{
		return Beside() != 0;
	}

	bool Voting()
	{
		return VoteOn();
	}

	void Press(std::size_t a_choice)
	{
		if (const auto word = board.Press(self, Beside(), a_choice)) {
			board.Suggest(*word);
			outgoing.push_back(Protocol::Encode(*word));
		}
	}

	std::optional<View> Now()
	{
		const bool talking = self != 0 && OpenMenus::Open(OpenMenus::Menu::kDialogue);
		const auto about = talking ? self : Beside();
		const auto talk = board.Of(about);
		if (!talk) {
			return std::nullopt;
		}
		// Seconds left to vote; 0: no vote, or its time is over and only the talker's pick is waited for.
		const int  left = VoteOn() && talk->choices.Count() > 1 && (!talking || !voters.empty()) ? talk->Left(Clock::now()) : 0;
		if (talking && talk->votes.empty() && left == 0) {
			return std::nullopt;
		}
		View       view;
		const auto seconds = std::to_string(left);
		if (talking) {
			view.title = left == 0 ? Text::Get("talk.friends_suggest") : Text::Format(talk->votes.contains(self) ? "talk.vote_waiting" : "talk.vote", { { "seconds", seconds } });
		} else {
			const auto name = RemotePlayers::NameOf(about);
			view.title = left == 0 ? Text::Format("talk.choosing", { { "player", name } }) : Text::Format("talk.vote_for", { { "player", name }, { "seconds", seconds } });
		}
		for (std::size_t i = 0; i < view.rows.size(); ++i) {
			view.rows[i].text = talk->choices.texts[i];
		}
		for (const auto& [id, choice] : talk->votes) {
			auto& row = view.rows[choice];
			if (id == self) {
				row.mine = true;
				continue;
			}
			row.names += (row.names.empty() ? "" : ", ") + RemotePlayers::NameOf(id);
		}
		if (talking) {
			// The game shows all of them itself, right there: only what friends say is ours to add.
			for (auto& row : view.rows) {
				if (row.names.empty()) {
					row = {};
				}
			}
		}
		return view;
	}

	std::string Describe()
	{
		std::string out = std::format("self={} hooked={} pad={} reads={} unreadable={} told={} heard={} suggested={} watching={} voteOn={} holding={} voters={} held={} given={} outvoted={}", self, original != nullptr, menuInput != nullptr, reads.load(), unreadable.load(),
			told, heard, suggested, Beside(), VoteOn(), holding.load(), voters.size(), held, votesGiven, outvoted);
		out += " " + DialogueList::Describe();
		for (const auto& [id, talk] : board.Talks()) {
			out += std::format(" | player {} number {}:", id, talk.choices.number);
			for (std::size_t i = 0; i < talk.choices.texts.size(); ++i) {
				out += std::format(" {}='{}'", i, talk.choices.texts[i]);
			}
			for (const auto& [who, choice] : talk.votes) {
				out += std::format(" vote {}->{}", who, choice);
			}
		}
		return out;
	}
}
