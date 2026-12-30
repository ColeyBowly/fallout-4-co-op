#include "game/Limbs.h"

#include "MainThread.h"
#include "game/GameStop.h"
#include "game/LimbRules.h"
#include "game/LogPace.h"
#include "game/Puppets.h"
#include "game/SaveGuard.h"
#include "game/Spawns.h"

namespace Limbs
{
	namespace
	{
		using Clock = LimbRules::Clock;
		using LimbRules::Lost;

		// 1.11.240, read in its code. IS_GONE and HAS_BURST read the two halves of an actor's ExtraDismemberedLimbs. DISMEMBER is
		// Papyrus's Actor.Dismember: it makes an empty hit that says which limb and how, and hands it to what a real hit runs
		// (+C88E70), which asks the race, the part and the player's own gore setting. Its machine is used to log an error alone.
		constexpr REL::ID IS_GONE{ 2201105 };    // +5119A0
		constexpr REL::ID HAS_BURST{ 2201107 };  // +511A30
		constexpr REL::ID DISMEMBER{ 2251582 };  // +10F83E0
		using ReadFn = bool (*)(const RE::TESObjectREFR*, std::uint32_t);
		using DismemberFn = void (*)(void*, std::uint32_t, RE::Actor*, const RE::BSFixedString*, bool, bool, bool);

		struct Entry
		{
			REL::ID                      id;
			std::array<std::uint8_t, 10> bytes;
		};
		constexpr std::array<Entry, 3> ENTRIES{ {
			{ IS_GONE, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x89, 0x00 } },
			{ HAS_BURST, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x89, 0x00 } },
			{ DISMEMBER, { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x68, 0x20, 0x56, 0x41, 0x56 } },
		} };

		constexpr std::uint32_t BREAKS_IN_PIECES = 1u << 12;  // RACE_DATA::flags2: the robots
		constexpr std::size_t   MAX_WATCHED = 256;
		constexpr std::size_t   LOOKS_A_PASS = 256;  // NPCs the session knows of that a pass looks our copy up for
		constexpr std::size_t   CUTS_A_PASS = 2;     // NPCs a pass takes limbs off
		constexpr std::uint32_t LOGGED = 40;

		struct Watched
		{
			std::uint32_t     id = 0;  // the session's, as it was when the hit came: a spawn's ends as it dies
			Clock::time_point until;
		};

		std::mutex                                 inboxLock;
		std::vector<std::uint32_t>                 inbox;
		std::unordered_map<std::uint32_t, Watched> watched;  // by our form ID
		LimbRules::Book                            book;
		LimbRules::Fallen                          fallen;
		std::vector<std::vector<std::uint8_t>>     outgoing;
		std::uint32_t                              cursor = 0;  // the last id a pass looked at
		Clock::time_point                          nextLook{};
		std::uint32_t                              told = 0, heard = 0, taken = 0;

		bool Ready()
		{
			static const bool ready = [] {
				for (const auto& entry : ENTRIES) {
					std::array<std::uint8_t, 10> at{};
					std::memcpy(at.data(), reinterpret_cast<const void*>(entry.id.address()), at.size());
					if (at != entry.bytes) {
						REX::WARN("Limbs: the engine's code at +{:X} is not what this was made for: limbs blown off show only where it happened", entry.id.offset());
						return false;
					}
				}
				return true;
			}();
			return ready;
		}

		Lost Read(const RE::Actor* a_actor)
		{
			static REL::Relocation<ReadFn> isGone{ IS_GONE };
			static REL::Relocation<ReadFn> hasBurst{ HAS_BURST };
			Lost                           lost;
			for (std::uint32_t limb = 0; limb < LimbRules::NAMES.size(); ++limb) {
				lost.gone |= static_cast<std::uint16_t>((isGone(a_actor, limb) ? 1u : 0u) << limb);
				lost.burst |= static_cast<std::uint16_t>((hasBurst(a_actor, limb) ? 1u : 0u) << limb);
			}
			return lost;
		}

		void TakeOff(RE::Actor* a_actor, const LimbRules::Cut& a_cut)
		{
			static REL::Relocation<DismemberFn> dismember{ DISMEMBER };
			const RE::BSFixedString             name{ LimbRules::NAMES[a_cut.limb] };
			dismember(nullptr, 0, a_actor, &name, a_cut.burst, !a_cut.burst, false);
		}

		bool BreaksInPieces(const RE::Actor* a_actor)
		{
			const auto race = a_actor->GetRace();
			return race && (race->data.flags2 & BREAKS_IN_PIECES) != 0;
		}

		// The NPC as our world has it, when it may be read and changed: loaded, not a player's stand-in.
		RE::Actor* Here(std::uint32_t a_local)
		{
			const auto actor = a_local != 0 ? SaveGuard::LookUp<RE::Actor>(a_local) : nullptr;
			return actor && !actor->IsPlayerRef() && !actor->IsDeleted() && !actor->IsDisabled() && actor->GetParentCell() && actor->Get3D() && actor->currentProcess && !Puppets::IsPuppet(actor) ? actor : nullptr;
		}

		std::uint32_t HandleOf(std::uint32_t a_local)
		{
			const auto actor = a_local != 0 ? SaveGuard::LookUp<RE::Actor>(a_local) : nullptr;
			return actor ? actor->GetHandle().get_handle() : 0;
		}

		std::uint32_t IdOf(std::uint32_t a_local)
		{
			if (Protocol::IsShareableRef(a_local)) {
				return a_local;
			}
			const auto id = Spawns::IdOf(a_local);
			return id != 0 ? id : fallen.IdOf(a_local, HandleOf(a_local));
		}

		// The same for one that was hit or died, kept for its body when it is ours.
		std::uint32_t NameOf(std::uint32_t a_local)
		{
			const auto id = IdOf(a_local);
			if (id != 0 && Spawns::OwnIdOf(a_local) == id) {
				fallen.Add({ id, a_local, HandleOf(a_local) });
			}
			return id;
		}

		std::uint32_t LocalOf(std::uint32_t a_id)
		{
			if (!Protocol::IsSpawnRef(a_id) && !Spawns::IsAbsent(a_id)) {
				return a_id;
			}
			if (const auto local = Spawns::LocalOf(a_id)) {
				return local;
			}
			const auto body = fallen.Of(a_id);
			return body.id != 0 && HandleOf(body.local) == body.handle ? body.local : 0;
		}

		std::string Say(const Lost& a_lost)
		{
			std::string said;
			for (std::size_t limb = 0; limb < LimbRules::NAMES.size(); ++limb) {
				if ((a_lost.Off() >> limb) & 1) {
					said += std::format("{}{}{}", said.empty() ? "" : ", ", LimbRules::NAMES[limb], (a_lost.burst >> limb) & 1 ? " (burst)" : "");
				}
			}
			return said.empty() ? "nothing" : said;
		}

		// What was hit or died here lately.
		void LookAtWatched(Clock::time_point a_now)
		{
			for (auto it = watched.begin(); it != watched.end();) {
				auto&      entry = it->second;
				const auto actor = Here(it->first);
				if (actor && entry.id == 0) {
					entry.id = NameOf(it->first);  // granted since
				}
				if (actor && entry.id != 0) {
					const bool dead = actor->IsDead(false);
					if (LimbRules::Tells(dead, BreaksInPieces(actor))) {
						if (const auto say = book.Look(entry.id, Read(actor), dead)) {
							outgoing.push_back(Protocol::Encode(*say, Protocol::MessageType::kReportLimbs));
							if (++told <= LOGGED) {
								REX::INFO("Limbs: {:08X}{} lost {} here", entry.id, dead ? "" : ", alive,", Say({ say->gone, say->burst }));
							}
						}
					}
				}
				it = a_now >= entry.until ? watched.erase(it) : std::next(it);
			}
		}

		// What the session knows of, off our copies as far as they are here.
		void TakeOffCopies(Clock::time_point a_now)
		{
			const auto& all = book.All();
			if (all.empty()) {
				return;
			}
			std::vector<std::uint32_t> due;
			for (const auto& [id, entry] : all) {
				if (a_now >= entry.nextTry && (entry.lost.Off() & ~entry.refused) != 0) {
					due.push_back(id);
				}
			}
			// In turn, from where the last pass ended.
			std::ranges::sort(due);
			std::ranges::rotate(due, std::ranges::upper_bound(due, cursor));
			std::size_t cut = 0;
			for (std::size_t i = 0; i < due.size() && i < LOOKS_A_PASS && cut < CUTS_A_PASS; ++i) {
				cursor = due[i];
				const auto actor = Here(LocalOf(due[i]));
				if (!actor || !LimbRules::Applies(actor->IsDead(false), all.at(due[i]).livedOn, BreaksInPieces(actor))) {
					continue;
				}
				const auto cuts = book.Try(due[i], Read(actor), a_now);
				if (cuts.empty()) {
					continue;
				}
				++cut;
				Lost off;
				for (const auto& one : cuts) {
					TakeOff(actor, one);
					(one.burst ? off.burst : off.gone) |= static_cast<std::uint16_t>(1u << one.limb);
				}
				if (++taken <= LOGGED) {
					REX::INFO("Limbs: {:08X}'s copy here loses {}, as in the session", due[i], Say(off));
				}
			}
		}
	}

	void Watch(std::uint32_t a_local)
	{
		std::scoped_lock l{ inboxLock };
		if (inbox.size() < MAX_WATCHED && (inbox.empty() || inbox.back() != a_local)) {
			inbox.push_back(a_local);
		}
	}

	void Frame()
	{
		MainThread::Assert("Limbs::Frame");
		std::vector<std::uint32_t> hit;
		{
			std::scoped_lock l{ inboxLock };
			hit.swap(inbox);
		}
		if (!Ready()) {
			return;
		}
		const auto now = Clock::now();
		for (const auto local : hit) {
			const auto it = watched.find(local);
			if (it == watched.end() && watched.size() >= MAX_WATCHED) {
				continue;
			}
			auto& entry = it != watched.end() ? it->second : watched[local];
			if (entry.id == 0) {
				entry.id = NameOf(local);
			}
			entry.until = now + LimbRules::WATCH_FOR;
		}
		if (now < nextLook) {
			return;
		}
		nextLook = now + LimbRules::LOOK_EVERY;
		LookAtWatched(now);
		// A menu that stops the game holds the engine's own work on them until it closes: asked meanwhile, again and again,
		// the limbs came off then, but the tries were spent.
		if (!GameStop::Now()) {
			TakeOffCopies(now);
		}
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void Apply(const Protocol::NpcLimbs& a_limbs)
	{
		if (!a_limbs.Whole()) {
			++heard;
		}
		book.Heard(a_limbs);
	}

	void Forget(std::uint32_t a_id)
	{
		book.Forget(a_id);
	}

	void OnGameLoaded()
	{
		std::scoped_lock l{ inboxLock };
		inbox.clear();
		watched.clear();
		fallen.Clear();
		book.Afresh();
	}

	void Reset()
	{
		std::scoped_lock l{ inboxLock };
		inbox.clear();
		watched.clear();
		fallen.Clear();
		outgoing.clear();
		book.Clear();
		cursor = 0;
	}

	std::string Describe()
	{
		return std::format("limbs: told={} heard={} taken={} known={} watched={} ready={}", told, heard, taken, book.All().size(), watched.size(), Ready());
	}

	std::string Command(std::string_view a_args)
	{
		constexpr auto             USAGE = "error: usage: limbs [<refHex> | cut <refHex> <limb 0-15> [burst]]";
		std::vector<std::string>   words;
		std::istringstream         in{ std::string{ a_args } };
		for (std::string word; in >> word;) {
			words.push_back(word);
		}
		if (words.empty()) {
			return Describe();
		}
		const bool    cut = words[0] == "cut";
		std::uint32_t id = 0;
		if (cut && words.size() < 3) {
			return USAGE;
		}
		const auto& ref = words[cut ? 1 : 0];
		if (std::from_chars(ref.data(), ref.data() + ref.size(), id, 16).ec != std::errc{}) {
			return USAGE;
		}
		const auto actor = Ready() ? Here(id) : nullptr;
		if (!actor) {
			return "error: no such NPC loaded here";
		}
		if (cut) {
			std::size_t limb = LimbRules::NAMES.size();
			std::from_chars(words[2].data(), words[2].data() + words[2].size(), limb);
			if (limb >= LimbRules::NAMES.size()) {
				return USAGE;
			}
			TakeOff(actor, { limb, words.size() > 3 && words[3] == "burst" });
			Watch(id);
		}
		return std::format("{:08X} (session's {:08X}) {}: lost {}", id, IdOf(id), actor->IsDead(false) ? "dead" : "alive", Say(Read(actor)));
	}
}
