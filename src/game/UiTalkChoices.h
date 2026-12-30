#pragma once

#include <string>

// The panel of a conversation had together (TalkTogether.h): what a friend beside us can answer, each with the key that
// suggests it, or, in our own conversation, what friends suggest. A menu of the game's UI (F4MPTalkChoices) with a movie of
// ours (ui/TalkChoices), which doesn't pause the game, take input or show a cursor.
namespace UiTalkChoices
{
	// Once the game's data is loaded.
	void Register();

	// Main thread, every frame.
	void Frame();

	// For the dev channel. Main thread.
	[[nodiscard]] std::string Describe();
}
