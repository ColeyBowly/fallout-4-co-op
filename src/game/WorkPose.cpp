#include "game/WorkPose.h"

#include "game/IdleFile.h"
#include "game/MoveSync.h"

namespace WorkPose
{
	namespace
	{
		std::uint32_t played = 0;

		// Says to the figure what an animation file's own mark would: an object taken in hand, shown, or put away.
		void Tell(RE::Actor* a_actor, const char* a_what, const char* a_object = "")
		{
			const RE::BSAnimationGraphEvent said{ 0, a_what, a_object };
			static_cast<RE::BSTEventSink<RE::BSAnimationGraphEvent>*>(a_actor)->ProcessEvent(said, nullptr);
		}

		void PutAway(RE::Actor* a_actor)
		{
			Tell(a_actor, "AnimObjUnequip");
			Tell(a_actor, "AnimObjUnequipAlt");
		}
	}

	void Pose::Frame(RE::Actor* a_actor, const StandInWork::Files& a_files, bool a_ready, bool a_still, const RE::NiPoint3& a_spot, float a_now, bool a_free)
	{
		if (const auto now3D = a_actor->Get3D(); now3D != figure) {
			figure = now3D;  // made anew (it was off, or its cell was): nothing plays on it
			track = {};
			stop.Cancel();
		}
		const auto todo = track.Step({ .files = a_files, .standIn = a_actor->GetFormID(), .ready = a_ready, .still = a_still, .free = a_free }, a_now);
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
		if (todo.hands == StandInWork::Hands::kPutAway) {
			PutAway(a_actor);
		} else if (todo.hands == StandInWork::Hands::kTake) {
			for (const auto object : track.Holds()) {
				if (object) {
					Tell(a_actor, "AnimObjLoad", object);
					Tell(a_actor, "AnimObjDraw", object);
				}
			}
		}
		Rest(a_actor, track.On());
		if (track.On() && a_actor->data.location.GetSquaredDistance(a_spot) > 1.0f) {
			a_actor->SetPosition(a_spot, true);
		}
	}

	void Pose::End(RE::Actor* a_actor)
	{
		if (track.On()) {
			static_cast<void>(IdleFile::Stop(a_actor));
			PutAway(a_actor);
		}
		Rest(a_actor, false);
		track = {};
		stop.Cancel();
	}

	// As the engine does with one in furniture (+C5CE00, ID 2229653, and back +C5CD70, ID 2229652): nothing pushes it. A cooking
	// fire's middle is where one sits at it, and the fire pushed the stand-in 40 units off; planks laid on the ground lifted a man
	// who swept there by 22. Set again if the engine takes it back.
	void Pose::Rest(RE::Actor* a_actor, bool a_on)
	{
		constexpr std::size_t   FILTER = 0x300;  // bhkCharacterController's, the word +1898050 (which both call) sets the bit in
		constexpr std::uint32_t RESTS = 1u << 17;

		const auto process = a_actor->currentProcess;
		const auto now = process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
		if (now && a_on) {
			if (now != body || (*reinterpret_cast<const std::uint32_t*>(reinterpret_cast<const std::byte*>(now) + FILTER) & RESTS) == 0) {
				static REL::Relocation<void (*)(RE::Actor*)> free{ REL::ID(2229653) };
				free(a_actor);
			}
			body = now;
		} else {
			if (body && now == body) {
				static REL::Relocation<void (*)(RE::Actor*)> back{ REL::ID(2229652) };
				back(a_actor);
			}
			body = nullptr;
		}
	}
}
