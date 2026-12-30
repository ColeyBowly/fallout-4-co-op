#pragma once

#include <string>

// Keeps the game's sound going when Windows takes its sound device away, which otherwise freezes the game, crashes it or
// leaves it silent (SteadyStream.h says why).
namespace SteadySound
{
	// At plugin load, after the ini is read (bSteadySound) and before the game makes its sound engine.
	void Install();

	// For the dev channel: how many streams there are, and how often one lost its device and was moved.
	std::string Describe();
}
