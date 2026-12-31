#pragma once

#include "Protocol.h"

#include <array>
#include <cstddef>
#include <optional>
#include <string>

// The dialogue menu of Extended Dialogue Interface (XDI), a mod that shows the answers as a list of the whole lines instead of
// the game's four buttons. It keeps the game's menu class and its movie's outline, so ours works with both: this is where its
// list is read and its picks are held back and made. Nothing here runs without that mod's movie. Its movie is only asked by
// name for what it shows any other script; none of its code is in here.
// All of it is called inside the dialogue menu's own update or handlers, where nothing else touches that movie, except Give.
namespace DialogueList
{
	using Texts = std::array<std::string, Protocol::TALK_CHOICES>;

	// Whether this movie is that mod's.
	[[nodiscard]] bool Is(Scaleform::GFx::Movie* a_movie);

	// The answers in the list, in its order; nothing while the list isn't up, or when friends can't answer with four keys (more
	// answers than those, or one that sets an amount). a_voting: the picks the mod keeps to itself are to be asked about (OnPick).
	[[nodiscard]] Texts Read(Scaleform::GFx::Movie* a_movie, bool a_voting);

	// The place in the list of the answer the movie picks with this call (its one argument is the answer's number), if friends are
	// shown it.
	[[nodiscard]] std::optional<std::size_t> PlaceOf(const Scaleform::GFx::FunctionHandler::Params& a_pick);

	// The mod hands some picks to its own plugin and not to the game's menu: a_take is asked for those first, once Read has seen
	// a vote on, and says whether it holds the pick back.
	void OnPick(bool (*a_take)(std::size_t));

	// A pick was held back: the list, which hides itself on any, is to come up again. And the answer to be picked (any thread).
	void ShowAgain();
	void Give(std::size_t a_place);
	// Each update of the menu: does what the two above asked for, once the UI is settled (Hud::IsSettled).
	void Update(Scaleform::GFx::Movie* a_movie);
	// The menu is gone.
	void Clear();

	// Whether the choices last read are this mod's (any thread).
	[[nodiscard]] bool Up();
	[[nodiscard]] std::string Describe();
}
