#pragma once

#include <cstdint>
#include <string>

// The story: whether the main story and faction quests are shared, and whether the player is still
// in the game's opening (before leaving Vault 111), where nothing from the session reaches their
// game. Main thread only.
namespace Story
{
	// From the host's Welcome: true = main story and faction quests are shared like side quests.
	void SetShared(bool a_shared);
	[[nodiscard]] bool Shared();

	// Main story, faction and DLC story quests (QUEST_DATA::questType 1-5, 8+). Side quests are 7.
	[[nodiscard]] bool IsStoryType(std::int8_t a_type);

	// Before "Exit Vault 111" (Out of Time) is done, in the pre-war world or Vault 111. Its scripted
	// scenes need their NPCs, doors and time of day as the game set them, so the session leaves
	// this player's world alone and doesn't report it: no shared NPCs, world changes, quests, time
	// or weather, damage or teleports. What arrived meanwhile is applied once they're out.
	// A new character with no name yet counts too, wherever it is (an alternate start's own room):
	// its world is no character's session yet, and hosting it would open the last character's.
	[[nodiscard]] bool InOpening();

	enum class Opening
	{
		kNone,
		kVault,    // Vault 111's opening (but an unnamed alternate start there is kUnnamed: see InVaultStart)
		kUnnamed,  // a new character with no name yet, elsewhere (CharacterBinding::Tracker::Unnamed)
	};
	// Why InOpening is true.
	[[nodiscard]] Opening Why();

	// In Vault 111's opening (kVault) of the game's own start: Out of Time running (not the pre-war world alone, where
	// some alternate starts make the character). Not an alternate start's walk into the vault's places (Out of Time never starts there).
	[[nodiscard]] bool InVaultStart();

	// In InVaultStart and out of the cryo pod: Out of Time is at its "Cryo Door Opens" or past it. The game has control of
	// nothing any more, and the vault is an ordinary place with enemies in it. Hosting may start from here.
	[[nodiscard]] bool OutOfPod();

	// The world around the player is held back: InOpening, but not while friends escape Vault 111 together (Escape). What
	// isn't the world's (quests, the story, dialogue, the map, the clock, teleports) goes by InOpening all the same.
	[[nodiscard]] bool WorldHeld();

	// In the pre-war world or Vault 111 before Out of Time is done, whichever start: the vanilla start names the
	// character late (the Vault-Tec form), so no notice of a missing name is due there.
	[[nodiscard]] bool InVaultPlaces();

	struct Hold
	{
		Opening opening = Opening::kNone;
		bool    vaultStart = false;  // InVaultStart: Session tells CharacterBinding (Tracker::OnVaultOpening)
	};
	// Frame's rule, free of the game. a_vaultPlaces: in the pre-war world or Vault 111 before Out of Time is done.
	// a_ownStart: the game's own start (Out of Time running). a_unnamed: a new character with no
	// name yet. An unnamed alternate start that walks into the vault is held for its name, and is no vault start: that
	// would end its unnamed hold for good, and it would host under the last character's ID once out.
	[[nodiscard]] constexpr Hold Decide(bool a_vaultPlaces, bool a_ownStart, bool a_unnamed)
	{
		const bool vaultStart = a_vaultPlaces && a_ownStart;
		const auto opening = a_vaultPlaces && (vaultStart || !a_unnamed) ? Opening::kVault : a_unnamed ? Opening::kUnnamed : Opening::kNone;
		return { opening, vaultStart };
	}

	inline constexpr std::uint16_t POD_OPENS_STAGE = 2;        // MQ102 "Cryo Door Opens": the waking scene is over
	inline constexpr std::uint32_t VAULT_111 = 0x000016D8;     // Vault111Cryo, the vault after the bombs (the pre-war one is a cell of its own)

	// Whether the vault's world is shared: from when our player is out of the pod in a session with a friend in the vault
	// who is still in the opening too, and then until our own opening is over (the friend may take the lift first). With
	// no such friend the vault stays the player's own: somebody new who joins a session long under way gets it whole, not
	// emptied by those before them. Free of the game.
	class Escape
	{
	public:
		// Every frame. False: the vault's world is held back.
		bool Step(bool a_outOfPod, bool a_inSession, bool a_friendInVault)
		{
			together = a_outOfPod && a_inSession && (together || a_friendInVault);
			return together;
		}

		[[nodiscard]] bool Together() const { return together; }

	private:
		bool together = false;
	};

	// Updates InOpening. Every frame, before the rest of the session: right after loading a save
	// it must already be right. a_unnamed: the loaded character is a new one not named yet. a_inSession: welcomed.
	// a_friendInVault: Party::FriendInVault.
	void Frame(bool a_unnamed, bool a_inSession, bool a_friendInVault);

	std::string Describe();
}
