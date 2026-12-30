#pragma once

#include "Protocol.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>

// Conversations together: the choices a player in a conversation has are shown to the friends beside them, who can each
// suggest one with the key the game itself picks it with. The one who talks still picks. This is the book of whose choices
// are up and who suggests what, the same in every game; TalkTogether.cpp feeds it and UiTalkChoices.cpp shows it. Pure, so
// it is unit tested. Main thread only.
namespace TalkVotes
{
	using Clock = std::chrono::steady_clock;

	// The choices up are said again this often, so a friend who comes by late or loads has them too...
	inline constexpr auto SAY_AGAIN = std::chrono::seconds(3);
	// ...and choices not said again for this long are over: their game was closed, or the word that they ended was lost.
	inline constexpr auto STALE = std::chrono::seconds(8);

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
			auto& talk = talks[a_choices.playerId];
			if (talk.choices.number != a_choices.number || talk.choices.texts != a_choices.texts) {
				talk.votes.clear();  // other choices: nobody has said anything about these
			}
			talk.choices = a_choices;
			talk.at = a_now;
		}

		// A suggestion for choices that are up here: one for others, or for a choice that isn't there, says nothing.
		bool Suggest(const Protocol::TalkSuggestion& a_word)
		{
			const auto it = talks.find(a_word.about);
			if (it == talks.end() || a_word.playerId == a_word.about || it->second.choices.number != a_word.number) {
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
			Clock::time_point                     at{};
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
