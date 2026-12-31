#pragma once

#include <string>
#include <string_view>

// The update button. At the main menu the mod asks its page on GitHub, once per start, whether a newer version is out
// (bCheckForUpdates); one that is adds a row to the main menu, and a press downloads it and puts it in place for the next
// start (UpdateRules.h says how). Nothing is downloaded without that press. The network and the files are worked on a thread
// of its own; everything here can be called from any.
namespace Updater
{
	enum class Stage
	{
		kNone,       // not asked yet
		kAsking,
		kCurrent,    // none newer
		kOut,        // a newer one: Now().version
		kGetting,    // Now().percent
		kPlacing,
		kDone,       // the next start is the new version
		kUnreached,  // GitHub did not answer, or not with a release
		kDamaged,    // what came is not what the release says
		kNotPlaced,  // the files could not be replaced: all are as they were
	};

	struct State
	{
		Stage       stage = Stage::kNone;
		std::string version;
		int         percent = 0;
	};

	// At plugin load: clears away what the last update moved aside.
	void Install();

	// Each frame on the main thread: asks once, when the main menu is first there.
	void Frame();

	[[nodiscard]] State Now();

	// Whether a newer version is out, or in place for the next start: the main menu has a row for it.
	[[nodiscard]] bool Offers();

	void Ask();
	void Get();

	// A mod manager shows the game its own copy of Data (Mod Organizer 2): files put there now would lie outside the mod it
	// manages, so the update is that manager's to install.
	[[nodiscard]] bool ManagedElsewhere();

	// The releases' page, in the player's browser.
	void OpenPage();

	// Dev (updater): where the releases' files are looked for this run, for trying an update out from this machine.
	void SetSource(std::string_view a_base);
}
