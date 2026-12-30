#include "game/NpcIdles.h"

#include "game/NpcIdleRules.h"

#include <array>
#include <cstring>
#include <mutex>
#include <utility>

namespace NpcIdles
{
	namespace
	{
		constexpr REL::ID SETUP{ 2231704 };  // AIProcess::SetupSpecialIdle (+CFB0D0)
		constexpr REL::ID STOP{ 2231705 };   // AIProcess::StopCurrentIdle (+CFB470)

		// Each begins with one whole 5-byte instruction (1.11.240: a register kept on the stack), so a 5-byte jump fits over it, and
		// that instruction and a jump to what follows make the way on.
		constexpr std::array<std::uint8_t, 5> SETUP_BEGINS{ 0x48, 0x89, 0x5C, 0x24, 0x10 };
		constexpr std::array<std::uint8_t, 5> STOP_BEGINS{ 0x48, 0x89, 0x74, 0x24, 0x20 };
		constexpr std::size_t                 WAY_ON = 5 + 14;
		constexpr std::size_t                 BRANCH_STUB = 14;

		using SetupFn = bool (*)(RE::AIProcess*, RE::Actor*, std::uint32_t, RE::TESIdleForm*, bool, RE::TESObjectREFR*);
		using StopFn = bool (*)(RE::AIProcess*, RE::Actor*, bool, bool);
		SetupFn originalSetup = nullptr;
		StopFn  originalStop = nullptr;

		// The engine's job threads run NPCs side by side.
		std::mutex            lock;
		std::vector<Seen>     seen;
		constexpr std::size_t MOST = 256;

		thread_local bool ours = false;  // played or stopped by us just now

		void Note(RE::Actor* a_actor, std::uint32_t a_idle)
		{
			const std::scoped_lock l{ lock };
			if (seen.size() < MOST) {
				seen.push_back({ a_actor->GetFormID(), a_idle });
			}
		}

		bool OnSetup(RE::AIProcess* a_process, RE::Actor* a_actor, std::uint32_t a_object, RE::TESIdleForm* a_idle, bool a_test, RE::TESObjectREFR* a_target)
		{
			const bool began = originalSetup(a_process, a_actor, a_object, a_idle, a_test, a_target);
			if (!ours && a_actor && a_idle && !a_actor->IsPlayerRef() && NpcIdleRules::Tells(a_idle->GetFormID(), began, a_target && a_target->As<RE::Actor>() && a_target != a_actor)) {
				Note(a_actor, a_idle->GetFormID());
			}
			return began;
		}

		bool OnStop(RE::AIProcess* a_process, RE::Actor* a_actor, bool a_instant, bool a_kill)
		{
			const bool stopped = originalStop(a_process, a_actor, a_instant, a_kill);
			if (!ours && a_actor && !a_actor->IsPlayerRef()) {
				Note(a_actor, 0);
			}
			return stopped;
		}

		bool Begins(REL::ID a_id, const std::array<std::uint8_t, 5>& a_bytes)
		{
			return std::memcmp(reinterpret_cast<const void*>(a_id.address()), a_bytes.data(), a_bytes.size()) == 0;
		}

		template <class Fn>
		void Hook(REL::ID a_id, Fn a_hook, Fn& a_original)
		{
			const auto at = a_id.address();
			const auto on = static_cast<std::uint8_t*>(REL::GetTrampoline().allocate(WAY_ON));
			std::memcpy(on, reinterpret_cast<const void*>(at), 5);
			constexpr std::array<std::uint8_t, 6> JUMP{ 0xFF, 0x25, 0, 0, 0, 0 };  // jmp [rip+0]
			std::memcpy(on + 5, JUMP.data(), JUMP.size());
			const std::uint64_t rest = at + 5;
			std::memcpy(on + 11, &rest, sizeof(rest));
			a_original = reinterpret_cast<Fn>(on);
			REL::GetTrampoline().write_jmp<5>(at, a_hook);
		}

		struct Ours
		{
			Ours() { ours = true; }
			~Ours() { ours = false; }
		};
	}

	bool Install()
	{
		if (originalSetup) {
			return true;
		}
		if (REL::GetTrampoline().free_size() < 2 * (WAY_ON + BRANCH_STUB)) {
			REX::WARN("NpcIdles: no room for the hooks ({} bytes free); NPCs' idles aren't shared", REL::GetTrampoline().free_size());
			return false;
		}
		if (!Begins(SETUP, SETUP_BEGINS) || !Begins(STOP, STOP_BEGINS)) {
			REX::WARN("NpcIdles: +{:X} or +{:X} doesn't begin as in 1.11.240 (another plugin's patch?); left as they are, and NPCs' idles aren't shared", SETUP.offset(), STOP.offset());
			return false;
		}
		Hook<SetupFn>(SETUP, &OnSetup, originalSetup);
		Hook<StopFn>(STOP, &OnStop, originalStop);
		REX::INFO("NpcIdles: the idles NPCs play are seen as they begin");
		return true;
	}

	std::vector<Seen> Take()
	{
		const std::scoped_lock l{ lock };
		return std::exchange(seen, {});
	}

	bool Play(RE::Actor* a_copy, std::uint32_t a_idle)
	{
		const auto process = a_copy->currentProcess;
		const auto idle = RE::TESForm::GetFormByID<RE::TESIdleForm>(a_idle);
		if (!process || !process->high || !process->middleHigh || !idle) {
			return false;
		}
		// Without its conditions (the false): the game that runs the NPC has chosen it, and some are a chance.
		const Ours o;
		return process->SetupSpecialIdle(*a_copy, RE::DEFAULT_OBJECT::kActionIdle, idle, false, nullptr);
	}

	void Stop(RE::Actor* a_copy)
	{
		if (const auto process = a_copy->currentProcess) {
			const Ours o;
			process->StopCurrentIdle(a_copy, false, false);
		}
	}
}
