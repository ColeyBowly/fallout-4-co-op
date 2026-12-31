#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <span>
#include <utility>
#include <vector>

// One-time finds: a bobblehead, a perk magazine, the "You're SPECIAL!" book in the ruins of the player's home. There is
// one of each in the world and it raises its finder for good, so when one player finds one the others get theirs too,
// wherever they are, with a word on screen (Cole's rule after the first real session: a friend picked the book up and it
// was gone for the other).
//
// The finder's pickup report names the item (Protocol::RefPickedUp::found). A friend's game takes its own copy of that very
// reference as if its player had pressed it, so the scripts and the perk run as they do by hand. With that reference not
// loaded here (they are elsewhere), a copy is made at their feet and picked up the same way. Only once the item is in the
// inventory is it theirs (the book asks which attribute to raise first): then the player is told, and the reference is kept in a
// book saved with the game, as those they found themselves are. So a find told again (a friend loaded a save from before
// it) gives nothing twice, with the item stored or sold since, and one given elsewhere is taken out of the world as it loads.
// What friends found is kept for as long as our game is in that session, a moment disconnected or a load of ours included: a
// save from before a find gets it again (Heard).
// Only a live report gives: what the session's record names at a join lies where it lay, for that player to find.
// Kept free of the game so it can be tested; WorldSync reads the facts and does the work.
namespace RareFinds
{
	inline constexpr std::uint32_t BOBBLEHEAD_KEYWORD = 0x00135E6C;  // BobbleheadKeyword
	inline constexpr std::uint32_t MAGAZINE_KEYWORD = 0x001D4A70;    // PerkMagKeyword
	inline constexpr std::uint32_t SPECIAL_BOOK = 0x001A62D4;        // PlayerHouse_Ruin_BabyBook01 (YoureSPECIALscript): a MISC with no keyword

	constexpr bool IsRare(std::uint32_t a_base, bool a_bobblehead, bool a_magazine)
	{
		return a_base == SPECIAL_BOOK || a_bobblehead || a_magazine;
	}

	// What our game knows of a find a friend reports.
	struct Facts
	{
		bool known = false;    // the reference is in memory here, drawn if it lies in the world (else it can't be pressed)
		bool lies = false;     // and lies in the world, switched on
		bool carried = false;  // our player carries one of this item, from no reference the book knows (a save from before it)
	};

	enum class Step : std::uint8_t
	{
		kNothing,   // we have ours: found before
		kTakeOurs,  // ours lies here: picked up
		kGive,      // ours isn't loaded: one made at our feet and picked up, and the reference goes in the book
	};

	constexpr Step Decide(const Facts& a_facts)
	{
		if (a_facts.known) {
			return a_facts.lies ? Step::kTakeOurs : Step::kNothing;
		}
		return a_facts.carried ? Step::kNothing : Step::kGive;
	}

	// The one-time finds our player has, by the reference each came from: found by them or got as a friend found theirs. One
	// given elsewhere is still to be taken out of the world (out). Saved with the game.
	class Book
	{
	public:
		static constexpr std::uint32_t VERSION = 2;
		static constexpr std::size_t   MAX = 1024;  // the game and its DLC have some 170
		static constexpr std::size_t   BYTES = 9;   // of one: the reference, the item, out

		// False: no room, or no reference.
		bool Add(std::uint32_t a_ref, std::uint32_t a_base, bool a_out)
		{
			if (a_ref == 0 || (Full() && !refs.contains(a_ref))) {
				return false;
			}
			refs[a_ref] = { a_base, a_out };
			return true;
		}
		// Nothing more can be written down, so nothing more is given: it would be given again after every load.
		[[nodiscard]] bool Full() const { return refs.size() >= MAX; }
		[[nodiscard]] bool Has(std::uint32_t a_ref) const { return refs.contains(a_ref); }
		// Whether one of this item is accounted for: the same issue lies in two places.
		[[nodiscard]] bool HasItem(std::uint32_t a_base) const
		{
			return std::ranges::any_of(refs, [&](const auto& a_entry) { return a_entry.second.base == a_base; });
		}
		// The item of a reference still to be taken out of the world (0: none is).
		[[nodiscard]] std::uint32_t Out(std::uint32_t a_ref) const
		{
			const auto it = refs.find(a_ref);
			return it != refs.end() && it->second.out ? it->second.base : 0;
		}
		void TakenOut(std::uint32_t a_ref)
		{
			if (const auto it = refs.find(a_ref); it != refs.end()) {
				it->second.out = false;
			}
		}
		[[nodiscard]] std::size_t Size() const { return refs.size(); }
		void                      Clear() { refs.clear(); }

		[[nodiscard]] std::vector<std::uint8_t> Save() const
		{
			std::vector<std::uint8_t> out(refs.size() * BYTES);
			auto*                     at = out.data();
			for (const auto& [ref, entry] : refs) {
				std::memcpy(at, &ref, 4);
				std::memcpy(at + 4, &entry.base, 4);
				at[8] = entry.out ? 1 : 0;
				at += BYTES;
			}
			return out;
		}

		// a_resolve: the id a saved one has now (nothing: its plugin is gone).
		template <class F>
		bool Load(std::span<const std::uint8_t> a_bytes, F&& a_resolve)
		{
			refs.clear();
			if (a_bytes.size() % BYTES != 0 || a_bytes.size() > MAX * BYTES) {
				return false;
			}
			for (std::size_t at = 0; at < a_bytes.size(); at += BYTES) {
				std::uint32_t ref = 0;
				std::uint32_t base = 0;
				std::memcpy(&ref, a_bytes.data() + at, 4);
				std::memcpy(&base, a_bytes.data() + at + 4, 4);
				const std::optional<std::uint32_t> refNow = a_resolve(ref);
				const std::optional<std::uint32_t> baseNow = a_resolve(base);
				if (refNow && baseNow) {
					Add(*refNow, *baseNow, a_bytes[at + 8] != 0);
				}
			}
			return true;
		}

	private:
		struct Entry
		{
			std::uint32_t base = 0;
			bool          out = false;
		};
		std::map<std::uint32_t, Entry> refs;
	};

	struct Find
	{
		std::uint32_t ref = 0;
		std::uint32_t base = 0;
		std::uint32_t player = 0;

		bool operator==(const Find&) const = default;
	};

	// What friends found while we were in their session, in the order told, and what is still to be done for our player.
	class Heard
	{
	public:
		static constexpr std::uint32_t MAX_TRIES = 3;  // for one that was pressed and didn't come: then at the next load

		// The session we are let into, and with which character: what another's friends found is none of theirs.
		void Session(std::uint64_t a_id, std::uint64_t a_character)
		{
			if (session != a_id || character != a_character) {
				finds.clear();
			}
			session = a_id;
			character = a_character;
			in = true;
		}

		// The session was left, or a save is loaded and may be another character's: nothing is given until the world is known
		// to be the session's (Session, or In for one loaded in it). A link that is down for a moment says nothing here.
		void Left() { in = false; }
		void In() { in = true; }
		// A new game started while in the session: what friends found for the character before is not the new one's.
		void NewCharacter() { finds.clear(); }

		// Told again, it is new again: its finder loaded a save from before it. False: no room.
		bool Hear(const Find& a_find)
		{
			std::erase_if(finds, [&](const Entry& a_entry) { return a_entry.find.ref == a_find.ref; });
			if (finds.size() >= Book::MAX) {
				return false;
			}
			finds.push_back({ a_find });
			return true;
		}

		// The next our player is yet to get.
		[[nodiscard]] std::optional<Find> Next(const Book& a_book) const
		{
			for (const auto& entry : finds) {
				if (in && !entry.done && !a_book.Has(entry.find.ref)) {
					return entry.find;
				}
			}
			return std::nullopt;
		}

		// Nothing more to do for it until a load: got, had before, or none here.
		void Done(std::uint32_t a_ref)
		{
			for (auto& entry : finds) {
				entry.done |= entry.find.ref == a_ref;
			}
		}

		// Pressed, and it didn't come: once more after the others. False: given up until a load.
		bool Failed(std::uint32_t a_ref)
		{
			const auto it = std::ranges::find_if(finds, [&](const Entry& a_entry) { return a_entry.find.ref == a_ref; });
			if (it == finds.end()) {
				return false;
			}
			if (++it->tries >= MAX_TRIES) {
				it->done = true;
				return false;
			}
			std::rotate(it, it + 1, finds.end());
			return true;
		}

		// Our game loaded a save: its book says what our player has now.
		void Loaded()
		{
			Left();
			for (auto& entry : finds) {
				entry.done = false;
				entry.tries = 0;
			}
		}

		[[nodiscard]] std::size_t Waiting(const Book& a_book) const
		{
			return static_cast<std::size_t>(std::ranges::count_if(finds, [&](const Entry& a_entry) { return !a_entry.done && !a_book.Has(a_entry.find.ref); }));
		}

	private:
		struct Entry
		{
			Find          find;
			std::uint32_t tries = 0;
			bool          done = false;
		};
		std::uint64_t      session = 0;
		std::uint64_t      character = 0;
		bool               in = false;
		std::vector<Entry> finds;
	};
}
