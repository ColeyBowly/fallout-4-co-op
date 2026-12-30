#include "SteadySound.h"

#include "Config.h"

#include "SteadySoundHook.h"

// wingdi.h defines ERROR, which collides with REX::ERROR.
#undef ERROR

namespace SteadySound
{
	void Install()
	{
		if (!Config::Get().steadySound) {
			REX::INFO("Sound: off (bSteadySound): a sound device that goes away can freeze or silence the game");
			return;
		}
		// The library the game loads by this name for its own engine, a little later (BSXAudio2Audio's start). It stays loaded.
		const auto xaudio = LoadLibraryW(L"XAudio2_7.dll");
		if (!xaudio) {
			REX::WARN("Sound: XAudio2_7.dll can't be loaded (error {}); the game's sound is left as it is", GetLastError());
			return;
		}
		if (!Hook(xaudio, [](const std::string& a_text) { REX::INFO("Sound: {}", a_text); })) {
			REX::WARN("Sound: XAudio2_7.dll is not the one the mod knows; the game's sound is left as it is");
			return;
		}
		REX::INFO("Sound: the game's sound moves to another device when its own goes away (bSteadySound)");
	}

	std::string Describe()
	{
		const auto& counts = Count();
		return std::format("streams={} lost={} moved={} without-a-device={}", counts.streams.load(), counts.lost.load(), counts.moved.load(), counts.quiet.load());
	}
}
