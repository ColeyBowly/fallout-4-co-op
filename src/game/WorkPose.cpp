#include "game/WorkPose.h"

#include "game/IdleFile.h"
#include "game/MoveSync.h"

namespace WorkPose
{
	namespace
	{
		std::uint32_t played = 0;
	}

	void Pose::Frame(RE::Actor* a_actor, const StandInWork::Files& a_files, bool a_ready, bool a_still, const RE::NiPoint3& a_spot, float a_now)
	{
		const auto todo = track.Step({ .files = a_files, .standIn = a_actor->GetFormID(), .ready = a_ready, .still = a_still }, a_now);
		if (todo.file) {
			stop.Cancel();
			const auto what = IdleFile::Play(a_actor, std::format(R"(Actors\Character\Animations\{})", todo.file), todo.loop);
			if (MoveSync::Loggable(++played)) {
				REX::INFO("WorkPose: {:08X} plays {}: {} ({} so far)", a_actor->GetFormID(), todo.file, what, played);
			}
		} else if (todo.stop) {
			static_cast<void>(IdleFile::Stop(a_actor));
			stop.Begin(a_now);
		} else if (stop.Due(a_now) && !track.On() && IdleFile::Lingers(a_actor)) {
			static_cast<void>(IdleFile::Stop(a_actor));
		}
		Rest(a_actor, track.On());
		if (rests && a_actor->data.location.GetSquaredDistance(a_spot) > 1.0f) {
			a_actor->SetPosition(a_spot, true);
		}
	}

	void Pose::End(RE::Actor* a_actor)
	{
		if (track.On()) {
			static_cast<void>(IdleFile::Stop(a_actor));
		}
		Rest(a_actor, false);
		track = {};
		stop.Cancel();
	}

	// As the engine keeps the controller of one in furniture (+1898050, ID 2278226): a cooking fire's middle is where one sits at
	// it, and the fire pushed the stand-in 40 units off.
	void Pose::Rest(RE::Actor* a_actor, bool a_on)
	{
		const auto process = a_actor->currentProcess;
		const auto now = process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
		const bool on = now && a_on;
		if (now != body || on != rests) {
			static REL::Relocation<void (*)(RE::bhkCharacterController*, bool)> rest{ REL::ID(2278226) };
			if (now && (on || (rests && now == body))) {
				rest(now, on);
			}
			body = now;
			rests = on;
		}
	}
}
