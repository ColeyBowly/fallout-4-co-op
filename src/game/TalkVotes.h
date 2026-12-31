#pragma once

#include "Protocol.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>

// Conversations together: the choices a player in a conversation has are shown to the friends beside them, who can each
// suggest one with the key the game itself picks it with. The one who talks still picks. This is the book of whose choices
// are up and who suggests what, the same in every game; TalkTogether.cpp feeds it and UiTalkChoices.cpp shows it. Pure, so
// it is unit tested. Main thread only.
//
// With the host's vote on (SessionRules::talkVotes) the friends' suggestions are votes. The talker's pick is held back as their own
// vote until every friend who can has voted, or VOTE_TIME after the choices came up; the answer with the most votes is then given,
// and the talker's own on a tie. Nothing is ever given before the talker has picked, so nobody is talked for while they read.
namespace TalkVotes
{
	using Clock = std::chrono::steady_clock;

	// The choices up are said again this often, so a friend who comes by late or loads has them too...
	inline constexpr auto SAY_AGAIN = std::chrono::seconds(3);
	// ...and choices not said again for this long are over: their game was closed, or the word that they ended was lost.
	inline constexpr auto STALE = std::chrono::seconds(8);

	// Friends have this long to vote, from when the choices come up. A talker who takes longer waits for nobody.
	inline constexpr auto VOTE_TIME = std::chrono::seconds(10);

	// The game's own keys for the choices (DialogueMenu.swf): Down, Right, Left and Up, in the choices' order.
	inline constexpr std::array<std::uint32_t, Protocol::TALK_CHOICES> KEYS{ 0x28, 0x27, 0x25, 0x26 };

	// A controller's directional pad, the same way round: the choice of a button by its XInput number (up 1, down 2, left 4,
	// right 8), with or without the 0x10000 the control map writes them with. Nothing for any other button.
	[[nodiscard]] constexpr std::optional<std::size_t> PadChoice(std::uint32_t a_button)
	{
		switch (a_button & ~0x10000u) {
		case 0x2:
			return 0;
		case 0x8:
			return 1;
		case 0x4:
			return 2;
		case 0x1:
			return 3;
		default:
			return std::nullopt;
		}
	}

	// The answers of a dialogue mod that shows a list (DialogueList.cpp), as the four choices friends have keys for: the first of
	// the list is the Up key's, the choice the friends' panel has on top, so they read them in the talker's order. Nothing for a list they can't answer: more than four, or one with an amount to set.
	[[nodiscard]] constexpr std::size_t ListPlace(std::size_t a_other)
	{
		return Protocol::TALK_CHOICES - 1 - a_other;  // a line of the list to its choice, and back
	}
	struct ListAnswer
	{
		std::string text;
		bool        amount = false;
	};
	[[nodiscard]] inline std::optional<std::array<std::string, Protocol::TALK_CHOICES>> FromList(std::span<const ListAnswer> a_answers)
	{
		if (a_answers.size() > Protocol::TALK_CHOICES || std::ranges::any_of(a_answers, &ListAnswer::amount)) {
			return std::nullopt;
		}
		std::array<std::string, Protocol::TALK_CHOICES> out;
		for (std::size_t i = 0; i < a_answers.size(); ++i) {
			out[ListPlace(i)] = a_answers[i].text;
		}
		return out;
	}

	// Whose a press of the directional pad is: ours when it goes down while a friend beside us has choices up, and then until it
	// is let go, so the game never sees half of one. One that began as the game's stays the game's.
	class PadPress
	{
	public:
		struct Taken
		{
			bool                       ours = false;
			std::optional<std::size_t> choice;  // it went down now: this one is suggested
		};
		[[nodiscard]] Taken Look(std::uint32_t a_button, bool a_down, bool a_first, bool a_watching)
		{
			const auto choice = PadChoice(a_button);
			if (!choice) {
				return {};
			}
			auto& ours = held[*choice];
			if (a_down && a_first) {
				ours = a_watching;
				return { ours, ours ? choice : std::nullopt };
			}
			const bool was = ours;
			if (!a_down) {
				ours = false;
			}
			return { was, std::nullopt };
		}

	private:
		std::array<bool, Protocol::TALK_CHOICES> held{};
	};

	class Board
	{
	public:
		void Hear(const Protocol::TalkChoices& a_choices, Clock::time_point a_now)
		{
			if (!a_choices.Any()) {
				talks.erase(a_choices.playerId);
				return;
			}
			const auto [it, fresh] = talks.try_emplace(a_choices.playerId);
			auto&      talk = it->second;
			if (fresh || talk.choices.number != a_choices.number || talk.choices.texts != a_choices.texts) {
				talk.votes.clear();  // other choices: nobody has said anything about these
				talk.since = a_now;
			}
			talk.choices = a_choices;
			talk.at = a_now;
		}

		// A suggestion for choices that are up here: one for others, or for a choice that isn't there, says nothing. The talker's own
		// is their vote (a_voting: the host's rule is on), and else nothing either.
		bool Suggest(const Protocol::TalkSuggestion& a_word, bool a_voting = false)
		{
			const auto it = talks.find(a_word.about);
			if (it == talks.end() || (a_word.playerId == a_word.about && !a_voting) || it->second.choices.number != a_word.number) {
				return false;
			}
			if (a_word.choice == Protocol::TalkSuggestion::NONE) {
				return it->second.votes.erase(a_word.playerId) != 0;
			}
			if (a_word.choice >= Protocol::TALK_CHOICES || it->second.choices.texts[a_word.choice].empty()) {
				return false;
			}
			it->second.votes[a_word.playerId] = a_word.choice;
			return true;
		}

		// What a press on a choice's key says: that choice, or, on the one suggested already, that it is taken back.
		[[nodiscard]] std::optional<Protocol::TalkSuggestion> Press(std::uint32_t a_self, std::uint32_t a_about, std::size_t a_choice) const
		{
			const auto it = talks.find(a_about);
			if (it == talks.end() || a_self == a_about || a_choice >= Protocol::TALK_CHOICES || it->second.choices.texts[a_choice].empty()) {
				return std::nullopt;
			}
			const auto mine = it->second.votes.find(a_self);
			const bool again = mine != it->second.votes.end() && mine->second == a_choice;
			return Protocol::TalkSuggestion{ a_self, a_about, it->second.choices.number, again ? Protocol::TalkSuggestion::NONE : static_cast<std::uint8_t>(a_choice) };
		}

		void Gone(std::uint32_t a_player)
		{
			talks.erase(a_player);
			for (auto& [id, talk] : talks) {
				talk.votes.erase(a_player);
			}
		}

		// a_self's own choices never go stale: this game knows when they end.
		void Expire(std::uint32_t a_self, Clock::time_point a_now)
		{
			std::erase_if(talks, [&](const auto& a_talk) { return a_talk.first != a_self && a_now - a_talk.second.at > STALE; });
		}

		void Clear() { talks.clear(); }

		struct Talk
		{
			Protocol::TalkChoices                 choices;
			std::map<std::uint32_t, std::uint8_t> votes;  // who suggests which
			Clock::time_point                     at{};     // last said
			Clock::time_point                     since{};  // first up

			// Whole seconds left to vote, 0 once the time is over.
			[[nodiscard]] int Left(Clock::time_point a_now) const
			{
				const auto left = VOTE_TIME - (a_now - since);
				return left > Clock::duration::zero() ? static_cast<int>(std::chrono::ceil<std::chrono::seconds>(left).count()) : 0;
			}
		};
		[[nodiscard]] const std::map<std::uint32_t, Talk>& Talks() const { return talks; }
		[[nodiscard]] const Talk* Of(std::uint32_t a_player) const
		{
			const auto it = talks.find(a_player);
			return it != talks.end() ? &it->second : nullptr;
		}

	private:
		std::map<std::uint32_t, Talk> talks;
	};

	// The answer the vote gives, once it is over: the most votes, the talker's own pick on a tie. Nothing while the talker hasn't
	// picked, or while a friend who can vote (a_voters) hasn't and there is time left.
	[[nodiscard]] inline std::optional<std::size_t> Outcome(const Board::Talk& a_talk, std::uint32_t a_talker, std::span<const std::uint32_t> a_voters, Clock::time_point a_now)
	{
		const auto own = a_talk.votes.find(a_talker);
		if (own == a_talk.votes.end()) {
			return std::nullopt;
		}
		if (a_talk.Left(a_now) > 0 && !std::ranges::all_of(a_voters, [&](std::uint32_t a_id) { return a_talk.votes.contains(a_id); })) {
			return std::nullopt;
		}
		std::array<int, Protocol::TALK_CHOICES> count{};
		for (const auto& [id, choice] : a_talk.votes) {
			++count[choice];
		}
		const auto most = std::ranges::max(count);
		return std::ranges::count(count, most) == 1 ? static_cast<std::size_t>(std::ranges::find(count, most) - count.begin()) : own->second;
	}

	// The talker's side of a vote: whether their press is held back, and what becomes of it. A press held back is never lost: it
	// becomes their vote, or goes through after all.
	class Ballot
	{
	public:
		static constexpr auto READ_WAIT = std::chrono::milliseconds(500);   // a press can come before the choices are read
		static constexpr auto GIVE_AGAIN = std::chrono::milliseconds(500);  // an answer the menu didn't take
		static constexpr int  GIVE_TRIES = 4;                               // then the talker's presses are the game's again

		struct Step
		{
			std::optional<std::size_t> vote;  // the talker's own, to be put on the board and told
			std::optional<std::size_t> give;  // press this answer in the menu now
		};

		// Each frame with the dialogue menu up. a_talk: our own choices on the board. a_press: what the menu's handler held back since.
		[[nodiscard]] Step Frame(const Board::Talk* a_talk, std::uint32_t a_talker, std::span<const std::uint32_t> a_voters, std::optional<std::size_t> a_press, Clock::time_point a_now)
		{
			Step step;
			if (a_press) {
				press = Press{ *a_press, a_now };
			}
			if (given && (!a_talk || a_talk->choices.number != given->number)) {
				given.reset();  // the conversation went on
			}
			if (given) {
				press.reset();  // the answer is on its way
			}
			if (press && a_talk) {
				if (!a_talk->choices.texts[press->choice].empty()) {
					step.vote = press->choice;
				}
				press.reset();
				return step;
			}
			if (press && a_now - press->at >= READ_WAIT) {
				step.give = press->choice;  // choices we can't read: no vote on them
				open = a_now + READ_WAIT;
				press.reset();
				return step;
			}
			if (!a_talk) {
				return step;
			}
			if (given) {
				if (a_now - given->at >= GIVE_AGAIN && given->tries < GIVE_TRIES) {
					++given->tries;
					given->at = a_now;
					step.give = given->choice;
				}
				return step;
			}
			if (const auto winner = Outcome(*a_talk, a_talker, a_voters, a_now)) {
				given = Given{ a_talk->choices.number, *winner, a_now, 1 };
				step.give = *winner;
			}
			return step;
		}

		// Whether a press in the menu is held back: with friends to vote, more than one answer, and none given yet.
		[[nodiscard]] bool Holds(const Board::Talk* a_talk, std::span<const std::uint32_t> a_voters, Clock::time_point a_now) const
		{
			if (given || a_now < open) {
				return false;
			}
			if (!a_talk) {
				return !a_voters.empty();
			}
			return a_talk->choices.Count() > 1 && (!a_voters.empty() || !a_talk->votes.empty());
		}

		void Clear() { *this = {}; }

	private:
		struct Press
		{
			std::size_t       choice = 0;
			Clock::time_point at{};
		};
		struct Given
		{
			std::uint16_t     number = 0;
			std::size_t       choice = 0;
			Clock::time_point at{};
			int               tries = 0;
		};
		std::optional<Press> press;
		std::optional<Given> given;
		Clock::time_point    open{};
	};

	// What the talker's game says of its own choices: new ones, or none, at once; the same ones again every SAY_AGAIN.
	class Teller
	{
	public:
		using Texts = std::array<std::string, Protocol::TALK_CHOICES>;

		[[nodiscard]] std::optional<Protocol::TalkChoices> Say(std::uint32_t a_self, const Texts& a_up, Clock::time_point a_now)
		{
			const bool changed = a_up != said.texts;
			const bool any = Protocol::TalkChoices{ 0, 0, a_up }.Any();
			if (!changed && (!any || a_now - at < SAY_AGAIN)) {
				return std::nullopt;
			}
			if (changed) {
				// The same question asked twice is two questions: the choices went away between them, which is a change too.
				++said.number;
				said.texts = a_up;
			}
			said.playerId = a_self;
			at = a_now;
			return said;
		}

		// Out of the session: the next one starts with nothing said (the number goes on, so an old suggestion fits nothing).
		void Reset() { said.texts = {}; }

	private:
		Protocol::TalkChoices said;
		Clock::time_point     at{};
	};
}
