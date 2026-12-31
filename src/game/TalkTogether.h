#pragma once

#include "Protocol.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Conversations together: while our player is in a conversation, friends beside them see what they can answer and suggest
// one; while a friend is, we do. With the host's vote on, what they press counts: the talker's pick is held back in the menu's
// own handler until the vote is over, and the winner is pressed in the menu for them. The rules are TalkVotes.h's, the panel UiTalkChoices'. The choices are read where the
// game shows them, in its dialogue menu's movie, so they are in the player's language and are those the game offers.
// Main thread only, except what the menu's own update calls inside.
namespace TalkTogether
{
	// The dialogue menu's update, hooked once: the choices are read there, where nothing else touches that movie. At load.
	void Install();

	// Every frame. a_self: our player id (0: in no session).
	void Frame(std::uint32_t a_self);
	[[nodiscard]] std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	void Hear(const Protocol::TalkChoices& a_choices);
	void Hear(const Protocol::TalkSuggestion& a_word);
	void OnPlayerLeft(std::uint32_t a_player);
	void Reset();

	// Whether a friend beside us has choices up, so the game's keys for them are ours to take now (Hotkeys).
	[[nodiscard]] bool Watching();
	// Whether what friends press is a vote (the host's rule, SessionRules::talkVotes) and not only a suggestion.
	[[nodiscard]] bool Voting();
	// Our player pressed the key of a choice (its place in Protocol::TalkChoices::texts).
	void Press(std::size_t a_choice);

	struct Row
	{
		std::string text;
		std::string names;         // who suggests it
		bool        mine = false;  // our own suggestion

		bool operator==(const Row&) const = default;
	};
	// What the panel shows: a friend's choices, or in our own conversation those of ours a friend suggests.
	struct View
	{
		std::string                               title;
		std::array<Row, Protocol::TALK_CHOICES> rows;

		bool operator==(const View&) const = default;
	};
	[[nodiscard]] std::optional<View> Now();

	[[nodiscard]] std::string Describe();
}
