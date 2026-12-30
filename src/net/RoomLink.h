#pragma once

#include "PartyRoom.h"
#include "game/SaveList.h"

#include <optional>
#include <string>
#include <vector>

// The party in the main menu, in the game: opens it or comes to a friend's, keeps its link, loads the character our player
// picked when the host starts, and hands over to the session (Session.cpp) once the host's world opens. The rules and
// messages are common/PartyRoom.h's. Main thread only.
namespace RoomLink
{
	enum class Role
	{
		kNone,
		kHost,
		kGuest,
	};

	struct Choice
	{
		PartyRoom::Pick pick = PartyRoom::Pick::kNone;
		SaveList::Save  save;  // kSave
	};

	// What the menu's page shows.
	struct View
	{
		Role                                    role = Role::kNone;
		PartyRoom::Guest::State                 state = PartyRoom::Guest::State::kIn;  // a guest's
		PartyRoom::Refusal                      refusal = PartyRoom::Refusal::kNone;
		std::string                             detail;     // what the refusal names (a version)
		bool                                    noAnswer = false;  // kOver, and nobody ever answered
		std::string                             hostName;   // "" while not known
		PartyRoom::List                         list;       // who is in it, ourselves too
		std::vector<PartyRoom::Host::Asking>    waiting;    // the host's: joiners by address to answer
		Choice                                  choice;
		bool                                    left = false;      // our own game has begun to load
		bool                                    mayStart = false;  // the start is ours to press now
	};

	// Opens a party of our own, and Steam's lobby with it. "" or why it can't.
	std::string Open();

	// Comes to the party (or the game) of the host at a_address ("ip[:port]" or "steam:<id>"), leaving any other.
	void Join(std::string a_address);

	// Leaves it. The host's own closes for everybody.
	void Leave();

	void Choose(Choice a_choice);
	void SetOpening(PartyRoom::Opening a_opening);  // the host's
	void Answer(std::uint8_t a_id, bool a_letIn);   // the host's
	void Remove(std::uint8_t a_id);                 // the host's

	// The host's: everybody loads. A guest's, when View::mayStart: we follow. "" or why not.
	std::string Start();

	[[nodiscard]] View          Look();
	[[nodiscard]] std::uint32_t Serial();  // goes up when Look has something new

	// The characters our player has, newest first. Read off the disk each time.
	[[nodiscard]] std::vector<SaveList::Save> Characters();

	// Every frame, from Session's.
	void Frame();

	// --- For the session.

	// We are a guest whose host's world isn't open yet: the session's own connection waits.
	[[nodiscard]] bool HoldsConnection();
	// We came to a friend's party in this launch: bHost doesn't make us host.
	[[nodiscard]] bool Guesting();
	// We started our party: hosting starts as soon as our game is in the world, as with bHost.
	[[nodiscard]] bool HostsWhenIn();
	// Hosting is about to start: tells the guests, and lets go of the port the session's server takes. False: not done yet
	// (a fraction of a second), ask again.
	[[nodiscard]] bool MakeWay();
	// The joiners by address the host let in, for the server (Server::Options::letIn).
	[[nodiscard]] std::vector<PartyRoom::Known> LetIns();
	// Our player stopped hosting or left the session.
	void Forget();
	// The game is quitting.
	void Shutdown();

	// A line for each friend, while they load or play the beginning: "Sam: in the cryo pod". Empty with no party under way.
	[[nodiscard]] std::vector<std::string> Lines();

	[[nodiscard]] std::string Describe();
}
