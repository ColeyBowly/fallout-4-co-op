#include "Test.h"

#include "game/SaveList.h"

// The characters the party page offers, read off the saves' heads.

namespace
{
	std::vector<std::uint8_t> Head(std::string_view a_name, std::uint32_t a_level, std::string_view a_place, std::uint64_t a_at)
	{
		std::vector<std::uint8_t> out;
		const auto                number = [&](std::uint64_t a_value, int a_bytes) {
            for (int i = 0; i < a_bytes; ++i) {
                out.push_back(static_cast<std::uint8_t>(a_value >> (8 * i)));
            }
		};
		const auto text = [&](std::string_view a_text) {
			number(a_text.size(), 2);
			out.insert(out.end(), a_text.begin(), a_text.end());
		};
		for (const char c : std::string_view{ "FO4_SAVEGAME" }) {
			out.push_back(static_cast<std::uint8_t>(c));
		}
		number(0x61, 4);
		number(15, 4);
		number(1, 4);
		text(a_name);
		number(a_level, 4);
		text(a_place);
		text("0d.0h.1m.0 days.0 hours.1 minutes");
		text("HumanRace");
		number(0, 2);
		number(0, 4);
		number(0x43480000, 4);
		number(a_at, 8);
		number(640, 4);  // the picture's size and more
		return out;
	}
}

TEST("save list: a save's head says who, their level, where and when")
{
	const auto save = SaveList::Read("Save2_30C047C9_4E6F7261_Commonwealth_000017_20261230072556_1_2", Head("Nora", 12, "Sanctuary Hills", 77));
	CHECK(save.has_value());
	CHECK(save->name == "Nora");
	CHECK(save->level == 12u);
	CHECK(save->place == "Sanctuary Hills");
	CHECK(save->at == 77u);
	CHECK(save->character == "30C047C9");
	CHECK(save->file == "Save2_30C047C9_4E6F7261_Commonwealth_000017_20261230072556_1_2");
}

TEST("save list: another file, or one cut short, is no save")
{
	const auto whole = Head("Nora", 12, "Sanctuary Hills", 77);
	CHECK(!SaveList::Read("x", {}).has_value());
	auto other = whole;
	other[0] = 'T';  // Skyrim's
	CHECK(!SaveList::Read("x", other).has_value());
	for (std::size_t n = 0; n + 4 < whole.size(); ++n) {
		CHECK(!SaveList::Read("x", std::span{ whole }.first(n)).has_value());
	}
	auto lying = whole;
	lying[24] = 0xFF;  // the name's length past the end
	lying[25] = 0xFF;
	CHECK(!SaveList::Read("x", lying).has_value());
}

TEST("save list: a character has one entry, its newest save, and the last played is first")
{
	const auto save = [](std::string_view a_file, std::string_view a_name, std::uint64_t a_at) { return *SaveList::Read(a_file, Head(a_name, 3, "Concord", a_at)); };
	const auto list = SaveList::Newest({ save("Autosave1_11111111_4E_A_1", "Nora", 10), save("Save5_22222222_4E_A_1", "Nate", 30), save("Quicksave0_11111111_4E_A_1", "Nora", 20),
		save("mine", "Nora", 5), save("mine2", "Nora", 6) });
	CHECK(list.size() == 3u);
	CHECK(list[0].name == "Nate");
	CHECK(list[1].file == "Quicksave0_11111111_4E_A_1");
	CHECK(list[2].file == "mine2");  // named by hand: known by the character's name alone
}

TEST("save list: a name in the Windows code page reads right, and one in UTF-8 stays")
{
	CHECK(SaveList::Utf8("Zo\xEB") == "Zo\xC3\xAB");
	CHECK(SaveList::Utf8("Zo\xC3\xAB") == "Zo\xC3\xAB");
	CHECK(SaveList::Utf8("A\nB") == "AB");
	CHECK(SaveList::Utf8("\xD0\x90") == "\xD0\x90");
}

TEST("save list: only a name the console takes whole is offered")
{
	CHECK(SaveList::Loadable("Save2_30C047C9_4E6F7261_Commonwealth_000017_20261230072556_1_2"));
	CHECK(!SaveList::Loadable("my save"));
	CHECK(!SaveList::Loadable("a;quitgame"));
	CHECK(!SaveList::Loadable("a\"b"));
	CHECK(!SaveList::Loadable(""));
	CHECK(!SaveList::IdIn("Save2_30C047C9").has_value());
	CHECK(!SaveList::IdIn("My_character_at_home").has_value());
}

TEST("save list: a folder that isn't there has no characters")
{
	CHECK(SaveList::Look("no/such/folder").empty());
}
