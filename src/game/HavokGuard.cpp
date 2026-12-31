#include "game/HavokGuard.h"
#include "game/OurActs.h"

#include "game/EffectTasks.h"
#include "Runtime.h"

#include "game/Equipment.h"
#include "game/HavokNan.h"
#include "game/Hud.h"
#include "game/NpcSync.h"
#include "game/SaveGuard.h"
#include "game/Spawns.h"

#include <array>
#include <atomic>
#include <charconv>
#include <cstring>
#include <limits>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace HavokGuard
{
	namespace
	{
		using Clock = HavokNan::Cleanup::Clock;

		// Each copy of the exit test that has our detour: where its count is (inside the detour's memory).
		std::array<std::uint32_t*, HavokNan::SITES.size()> counts{};
		std::atomic<int>                                   installed{ 0 };

		std::uint64_t Counted()
		{
			std::uint64_t total = 0;
			for (const auto count : counts) {
				if (count) {
					total += std::atomic_ref<std::uint32_t>{ *count }.load(std::memory_order_relaxed);
				}
			}
			return total;
		}

		// The main thread's state (Frame, scan, poison, and the save's and load's work, which runs while frames are held).
		HavokNan::Cleanup cleanup;
		HavokNan::Looks   plan;
		HavokNan::Look    looking;
		std::uint32_t     space = 0;     // where the player is: the interior cell, or the worldspace
		std::uint64_t     seenDeep = 0;  // the count at the last deep look, for the log

		// The handle of each reference reset and not yet enabled again: its enable goes to that very reference, not to
		// another given its runtime id since.
		std::unordered_map<std::uint32_t, RE::ObjectRefHandle> held;

		// Keep the room for the next tree, never the nodes.
		std::vector<const RE::NiAVObject*> walk;

		// For status, from the channel's thread.
		std::mutex  lastLock;
		std::string lastFound = "none";
		std::atomic<std::uint64_t> looks{ 0 }, deepLooks{ 0 }, put{ 0 }, pendingNow{ 0 };
		std::atomic<int>           deepTries{ 0 };
		std::atomic<bool>          gaveUp{ false };
		FrameScan::Times           lookUs;

		bool Finite(const RE::NiTransform& a_transform)
		{
			const auto& r = a_transform.rotate.entry;
			const auto& t = a_transform.translate;
			const std::array<float, 13> values{ r[0].x, r[0].y, r[0].z, r[1].x, r[1].y, r[1].z, r[2].x, r[2].y, r[2].z, t.x, t.y, t.z, a_transform.scale };
			return HavokNan::Finite(values);
		}

		bool PlaceFinite(const RE::TESObjectREFR* a_ref)
		{
			const auto& d = a_ref->data;
			const std::array<float, 6> values{ d.location.x, d.location.y, d.location.z, d.angle.x, d.angle.y, d.angle.z };
			return HavokNan::Finite(values);
		}

		// The first node of a_root's tree (a_root itself when a_deep is false) whose world or local transform is not
		// finite; null when none is. A walk stops after NODE_LIMIT nodes.
		const RE::NiAVObject* BadNode(const RE::NiAVObject* a_root, bool a_deep)
		{
			if (!Finite(a_root->world) || !Finite(a_root->local)) {
				return a_root;
			}
			if (!a_deep) {
				return nullptr;
			}
			walk.clear();
			walk.push_back(a_root);
			std::size_t walked = 0;
			while (!walk.empty() && walked++ < HavokNan::NODE_LIMIT) {
				const auto node = walk.back();
				walk.pop_back();
				if (!Finite(node->world) || !Finite(node->local)) {
					return node;
				}
				if (const auto parent = const_cast<RE::NiAVObject*>(node)->IsNode()) {
					for (const auto& child : parent->children) {  // the array runs to its capacity: empty slots are null
						if (child.get()) {
							walk.push_back(child.get());
						}
					}
				}
			}
			return nullptr;
		}

		std::string Describe(const RE::TESObjectREFR* a_ref, const RE::NiAVObject* a_node)
		{
			const auto base = a_ref->GetObjectReference();
			const auto& at = a_ref->data.location;
			const char* name = a_node && a_node->name.c_str() ? a_node->name.c_str() : "";
			return std::format("{:08X} (base {:08X}, type {}) at ({:.0f}, {:.0f}, {:.0f}), node '{}'", a_ref->GetFormID(), base ? base->GetFormID() : 0,
				base ? static_cast<int>(base->GetFormType()) : -1, at.x, at.y, at.z, name);
		}

		// What a reset of a_ref would touch (HavokNan::Traits says which ones are left alone, and why).
		HavokNan::Traits TraitsOf(RE::TESObjectREFR* a_ref)
		{
			constexpr std::uint32_t PERSISTENT = 1u << 10;  // the reference's record flag
			const auto              id = a_ref->GetFormID();
			const auto              extra = a_ref->extraList.get();
			return {
				.player = a_ref->IsPlayerRef(),
				.actor = a_ref->As<RE::Actor>() != nullptr,
				.session = SaveGuard::Placed(a_ref) || Spawns::IdOf(id) != 0 || NpcSync::Owner(id) != 0 || NpcSync::RunsLocally(id),
				.frame = Equipment::IsPowerArmorFrame(a_ref->GetObjectReference()),
				.created = a_ref->IsCreated(),
				.persistent = (a_ref->GetFormFlags() & PERSISTENT) != 0,
				.quest = extra && extra->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray),
				.enableLinked = extra && (extra->HasType(RE::EXTRA_DATA_TYPE::kEnableStateParent) || extra->HasType(RE::EXTRA_DATA_TYPE::kEnableStateChildren)),
			};
		}

		bool Loading()
		{
			return Hud::LoadingScreenUp();
		}

		void Inspect(RE::TESObjectREFR* a_ref, HavokNan::Look& a_look)
		{
			if (!a_ref || a_ref->IsDeleted() || a_ref->IsDisabled()) {
				return;
			}
			++a_look.refs;
			const auto root = a_ref->Get3D();
			const bool placeFinite = PlaceFinite(a_ref);
			const auto node = root ? BadNode(root, a_look.scan == HavokNan::Scan::kDeep) : nullptr;
			walk.clear();  // a hit or NODE_LIMIT can leave nodes on the stack
			if (!node && placeFinite) {
				return;
			}
			++a_look.bad;
			const HavokNan::Found found{ .refId = a_ref->GetFormID(), .kept = HavokNan::KeptBecause(TraitsOf(a_ref)), .placeFinite = placeFinite };
			const auto            action = cleanup.Decide(found, Clock::now());
			if (action == HavokNan::Action::kNone) {
				return;
			}
			const auto text = Describe(a_ref, node) + (placeFinite ? "" : ", its place not finite") + (found.kept ? std::format(" ({})", found.kept) : "");
			REX::WARN("Havok NaN: {} has a transform that is not finite: {}", text, HavokNan::Name(action));
			if (action == HavokNan::Action::kReset) {
				held[found.refId] = a_ref->GetHandle();
				EffectTasks::Retire(a_ref);  // an actor's effects go with its AI process (EffectTask.h)
				OurActs::Note(found.refId, OurActs::By::kHavokGuard, OurActs::Act::kDisabled);
				a_ref->Disable();  // at once (the console's `disable` is queued: a save could come before it, and keep it)
				++a_look.reset;
				++put;
			}
			std::scoped_lock l{ lastLock };
			lastFound = std::format("{}: {}", text, HavokNan::Name(action));
		}

		// CommonLib's TES::ForEachReference order: the interior or the attached grid (x, then y), then
		// the sky cell even indoors. Look up the slot anew each batch: streaming can replace a cell.
		// As in DoorShare::Walk, a reference moved behind the cursor waits for the next pass.
		RE::TESObjectCELL* CellAt(RE::TES* a_tes, std::size_t a_slot, std::size_t a_sky)
		{
			if (a_slot == a_sky) {
				return a_tes->worldSpace ? a_tes->worldSpace->GetSkyCell() : nullptr;
			}
			if (a_tes->interiorCell) {
				return a_tes->interiorCell;
			}
			const auto grid = a_tes->gridCells;
			if (!grid || !grid->dimension || a_slot / grid->dimension >= grid->dimension) {
				return nullptr;
			}
			const auto x = static_cast<std::uint32_t>(a_slot / grid->dimension);
			const auto y = static_cast<std::uint32_t>(a_slot % grid->dimension);
			const auto entry = grid->Get(x, y);
			const auto cell = entry ? entry->cell : nullptr;
			return cell && cell->IsAttached() ? cell : nullptr;
		}

		// True at the end of the look. Only take strong references under the cell's lock, in room
		// made beforehand. No inspecting 3D, disabling, or dropping a pin under that lock. Unlike
		// the handles kept for EnableAgain, none of the pins live even to the next batch.
		bool Look(HavokNan::Look& a_look, FrameScan::Budget* a_budget)
		{
			const auto tes = RE::TES::GetSingleton();
			if (!tes) {
				return true;
			}
			const std::size_t side = !tes->interiorCell && tes->gridCells ? tes->gridCells->dimension : 0;
			const std::size_t sky = tes->interiorCell ? 1 : side * side;
			auto& cells = a_look.cells;
			while (cells.slot <= sky && !a_look.Full()) {
				if (a_budget && !a_budget->Take(Clock::now())) {
					return false;
				}
				const auto cell = CellAt(tes, cells.slot, sky);
				if (!cell) {
					cells.Read(0, 0);
					continue;
				}
				std::array<RE::NiPointer<RE::TESObjectREFR>, FrameScan::CELL_BATCH> batch{};
				std::size_t total, size;
				{
					RE::BSAutoLock l{ cell->spinLock };
					total = cell->references.size();
					size = cells.Batch(cell->GetFormID(), total);
					for (std::size_t i = 0; i < size; ++i) {
						batch[i] = cell->references[static_cast<std::uint32_t>(cells.from + i)];
					}
				}
				std::size_t read = 0;
				while (read < size && !a_look.Full()) {
					if (read && a_budget && !a_budget->Take(Clock::now())) {
						break;
					}
					Inspect(batch[read++].get(), a_look);
				}
				cells.Read(read, total);
			}
			return true;
		}

		// Enables a reset reference again, when its handle still names that very reference and it is still off.
		void EnableAgain(std::uint32_t a_id)
		{
			const auto handle = held.extract(a_id);
			const auto ref = handle ? handle.mapped().get() : RE::NiPointer<RE::TESObjectREFR>{};
			if (!ref || ref->GetFormID() != a_id || ref->IsDeleted()) {
				REX::WARN("Havok NaN: {:08X} is gone (its cell unloaded, or it was deleted); not enabled again", a_id);
				return;
			}
			if (!ref->IsDisabled()) {
				REX::INFO("Havok NaN: {:08X} was enabled again already, by something else", a_id);
				return;
			}
			ref->Enable(false);
			OurActs::Note(a_id, OurActs::By::kHavokGuard, OurActs::Act::kEnabled);
			REX::INFO("Havok NaN: {:08X} enabled again: its 3D and physics made again from its place", a_id);
		}

		void EnableDue(Clock::time_point a_now)
		{
			for (const auto id : cleanup.TakeDue(a_now)) {
				EnableAgain(id);
			}
			pendingNow = cleanup.Pending();
		}

		// The interior cell the player is in, or its worldspace: another one is another loading screen.
		std::uint32_t PlayerSpace()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto cell = player ? player->GetParentCell() : nullptr;
			if (!cell) {
				return 0;
			}
			if (cell->IsInterior()) {
				return cell->GetFormID();
			}
			return cell->worldSpace ? cell->worldSpace->GetFormID() : 0;
		}

		std::string Status()
		{
			std::string sites;
			for (std::size_t i = 0; i < counts.size(); ++i) {
				sites += counts[i] ? std::format(" {}", std::atomic_ref<std::uint32_t>{ *counts[i] }.load()) : " -"s;
			}
			std::scoped_lock l{ lastLock };
			return std::format("detours={}/{} cut={} (per copy:{}) looks={} deep={} deepTries={}{} put-right={} pending={} lookUs={}/{} last={}", installed.load(), counts.size(),
				Counted(), sites, looks.load(), deepLooks.load(), deepTries.load(), gaveUp ? " (deep looks given up)" : "", put.load(), pendingNow.load(), lookUs.last.load(), lookUs.most.load(), lastFound);
		}

		// scan [deep]: the dev command needs the whole answer now, apart from Frame's look.
		std::string Scan(std::string_view a_args)
		{
			if (Loading()) {
				return "error: a loading screen is up";
			}
			const bool deep = a_args != "roots";
			HavokNan::Look result{ deep ? HavokNan::Scan::kDeep : HavokNan::Scan::kRoots };
			Look(result, nullptr);
			++looks;
			if (deep) {
				++deepLooks;
			}
			cleanup.Prune(Clock::now());
			pendingNow = cleanup.Pending();
			return std::format("{} bad reference(s) found in a {} look of {} ({} reset); {}", result.bad, deep ? "deep" : "root", result.refs, result.reset, Status());
		}

		// poison <refHex> [dynamic]: what the dump had, made on purpose. Every body under the reference's 3D gets a
		// rotation of NaN (its position kept), and the reference's physics is woken; `dynamic` first makes its bodies
		// dynamic (as a skeleton is once something has knocked it about). With a constraint
		// between two of them, the next physics step reaches the angle loop with a NaN: the game, as it was, hangs
		// there; with the detour the loop ends, is counted, and the reference is found and put right.
		std::string Poison(std::string_view a_args)
		{
			const auto    split = a_args.find(' ');
			const auto    hex = a_args.substr(0, split);
			const bool    dynamic = split != std::string_view::npos && a_args.substr(split + 1) == "dynamic";
			std::uint32_t id = 0;
			if (hex.empty() || std::from_chars(hex.data(), hex.data() + hex.size(), id, 16).ec != std::errc{}) {
				return "error: usage: havoknan poison <refHex> [dynamic]";
			}
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(id);
			const auto root = ref ? ref->Get3D() : nullptr;
			if (!root) {
				return std::format("error: no loaded reference {:08X} with 3D", id);
			}
			if (ref->IsPlayerRef()) {
				return "error: not the player";
			}
			std::vector<RE::bhkNPCollisionObject*> collisions;
			std::vector<RE::NiAVObject*>           stack{ root };
			std::size_t                            walked = 0;
			while (!stack.empty() && walked++ < HavokNan::NODE_LIMIT) {
				const auto node = stack.back();
				stack.pop_back();
				if (const auto object = node->collisionObject.get()) {
					if (const auto collision = object->IsbhkNPCollisionObject()) {
						collisions.push_back(collision);
					}
				}
				if (const auto parent = node->IsNode()) {
					for (const auto& child : parent->children) {
						if (child.get()) {
							stack.push_back(child.get());
						}
					}
				}
			}
			int unmoving = 0;  // bodies with no motion of their own (static): motion id 0
			for (const auto collision : collisions) {
				if (const auto body = collision->GetBody()) {
					std::uint32_t motion = 0;
					std::memcpy(&motion, &body->m_motionId, sizeof(motion));
					unmoving += motion == 0 ? 1 : 0;
				}
				if (dynamic) {
					collision->SetMotionType(RE::hknpMotionPropertiesId::Preset::kDynamic);
				}
			}
			// The game's SetTransform turns a NaN rotation down (the body reads back as it was), so the NaN goes straight
			// into each body's own transform, where the next step's constraint setup reads it, and into the reference's
			// root node, as the dump had it (the root's local and world transforms NaN), which keeps it NaN after the step.
			const float           nan = std::numeric_limits<float>::quiet_NaN();
			std::array<float, 12> rotation{};
			rotation.fill(nan);
			int bodies = 0, nanAfter = 0;
			for (const auto collision : collisions) {
				const auto body = const_cast<RE::hknpBody*>(collision->GetBody());
				if (!body) {
					continue;
				}
				static_assert(sizeof(body->m_transform.m_rotation) == sizeof(rotation));
				std::memcpy(&body->m_transform.m_rotation, rotation.data(), sizeof(rotation));
				++bodies;
				alignas(16) RE::hkTransformf after{};
				std::array<float, 16>        read{};
				if (collision->GetTransform(after)) {
					std::memcpy(read.data(), &after, sizeof(read));
					nanAfter += HavokNan::Finite(read) ? 0 : 1;
				}
			}
			if (bodies == 0) {
				return std::format("error: {:08X} has no physics bodies", id);
			}
			for (auto& row : root->local.rotate.entry) {
				row.x = row.y = row.z = nan;
			}
			RE::bhkWorld::Activate(root, true, true, true);
			REX::WARN("Havok NaN: poison (dev): {} bod(ies) of {} given a NaN rotation ({} static before{}, {} read back NaN)", bodies, Describe(ref, root), unmoving,
				dynamic ? ", all made dynamic" : "", nanAfter);
			return std::format("poisoned {} bod(ies) of {:08X} ({} static before{}, {} read back NaN); cut so far {}", bodies, id, unmoving, dynamic ? ", all made dynamic" : "",
				nanAfter, Counted());
		}
	}

	bool Install()
	{
		static_assert(HavokNan::FUNCTION_ID == 2263389);  // the number spelled out for tools/addrcheck.ps1
		constexpr REL::ID CONSTRAINT_SETUP{ 0, 0, 2263389 };  // old-gen and next-gen not read yet
		static const Runtime::Feature feature{ "Havok NaN", { CONSTRAINT_SETUP } };
		if (!feature.On()) {
			return false;
		}
		const auto function = *Runtime::TryAddress(CONSTRAINT_SETUP);
		auto&      trampoline = REL::GetTrampoline();
		for (std::size_t i = 0; i < HavokNan::SITES.size(); ++i) {
			const auto                                     site = function + HavokNan::SITES[i];
			std::array<std::uint8_t, HavokNan::SITE_BYTES.size()> bytes{};
			std::memcpy(bytes.data(), reinterpret_cast<const void*>(site), bytes.size());
			const auto targets = HavokNan::SiteMatches(bytes, site);
			// A patch inside the loop replaces the game's instructions rather than a call, so there is nothing of another
			// plugin's to call in turn. A copy another plugin changed is left to it with the warning below (docs/HOOKS.md).
			if (!targets) {
				REX::WARN("Havok NaN: copy {} of the constraint setup's angle loop isn't as 1.11.240 has it (another plugin's patch?); left as it is", i + 1);
				continue;
			}
			constexpr std::size_t SIZE = HavokNan::DETOUR_SIZE + 16;  // room to put it on 16 (its count is a locked add)
			if (trampoline.free_size() < SIZE) {
				REX::WARN("Havok NaN: no room for the detour of copy {} ({} bytes free); left as it is", i + 1, trampoline.free_size());
				continue;
			}
			const auto memory = reinterpret_cast<std::uintptr_t>(trampoline.allocate(SIZE));
			const auto base = (memory + 15) & ~std::uintptr_t{ 15 };
			const auto detour = HavokNan::Detour(base, *targets);
			const auto patch = HavokNan::Patch(site + HavokNan::PATCH_AT, base);
			if (!detour || !patch) {
				REX::WARN("Havok NaN: the detour of copy {} is out of a jump's reach; left as it is", i + 1);
				continue;
			}
			std::memcpy(reinterpret_cast<void*>(base), detour->data(), detour->size());
			REX::W32::FlushInstructionCache(REX::W32::GetCurrentProcess(), reinterpret_cast<const void*>(base), detour->size());
			counts[i] = reinterpret_cast<std::uint32_t*>(base + HavokNan::DETOUR_COUNT);
			REL::WriteSafe(site + HavokNan::PATCH_AT, patch->data(), patch->size());
			++installed;
		}
		if (installed == 0) {
			return false;
		}
		REX::INFO("Havok NaN: the constraint setup's angle loop ends on a NaN ({} of {} copies)", installed.load(), HavokNan::SITES.size());
		return true;
	}

	void Frame()
	{
		const auto now = Clock::now();
		EnableDue(now);
		if (Loading()) {
			looking = {};
			return;
		}
		const auto count = Counted();
		if (const auto here = PlayerSpace(); here != space) {
			looking = {};
			space = here;
			plan.Rearm(count, now);  // another space: the cuts so far were of bodies loaded before it
			seenDeep = count;
		}
		looking.Start(plan.Plan(count, now), count);
		if (looking.scan == HavokNan::Scan::kNone) {
			return;
		}
		const auto start = Clock::now();
		FrameScan::Budget budget{ start };
		const bool done = Look(looking, &budget);
		if (done) {
			cleanup.Prune(now);
		}
		pendingNow = cleanup.Pending();
		lookUs.Note(start, Clock::now());
		if (!done) {
			return;
		}
		const auto result = looking;
		looking = {};
		++looks;
		const bool last = plan.Looked(result.scan, result.count, result.reset > 0, now);
		deepTries = plan.Tries();
		gaveUp = plan.GaveUp();
		if (result.scan != HavokNan::Scan::kDeep) {
			return;
		}
		++deepLooks;
		// One line a deep look; the looks back off while they put nothing right, and stop after a few (HavokNan::Looks).
		REX::WARN("Havok NaN: {} NaN angle(s) cut in the constraint setup since the last look ({} in all); every node of {} loaded reference(s) looked at: {} not finite, {} reset",
			result.count - seenDeep, result.count, result.refs, result.bad, result.reset);
		seenDeep = result.count;
		if (last) {
			REX::WARN("Havok NaN: {} looks in a row put nothing right; no more looks at every node until another space, a load, or the cuts start again after a pause",
				HavokNan::Looks::DEEP_TRIES);
		}
	}

	void BeforeSaveOrLoad()
	{
		looking = {};
		// A reference reset a moment ago is enabled now, so the save has it as it was, and a load never finds it off.
		for (const auto id : cleanup.TakeAll()) {
			EnableAgain(id);
		}
		pendingNow = 0;
	}

	void OnGameLoaded()
	{
		looking = {};
		// Every id now names the loaded game's reference, as its save has it: nothing from before is carried over.
		cleanup.Forget();
		held.clear();
		pendingNow = 0;
		space = PlayerSpace();
		seenDeep = Counted();
		plan.Rearm(seenDeep, Clock::now());
		deepTries = 0;
		gaveUp = false;
	}

	bool OnMainThread(std::string_view a_args)
	{
		return a_args.starts_with("scan") || a_args.starts_with("poison");
	}

	std::string Command(std::string_view a_args)
	{
		const auto split = a_args.find(' ');
		const auto verb = a_args.substr(0, split);
		const auto rest = split == std::string_view::npos ? std::string_view{} : a_args.substr(split + 1);
		if (verb.empty() || verb == "status") {
			return Status();
		}
		if (verb == "scan") {
			return Scan(rest);
		}
		if (verb == "poison") {
			return Poison(rest);
		}
		return "error: usage: havoknan [status | scan [roots] | poison <refHex> [dynamic]]";
	}
}
