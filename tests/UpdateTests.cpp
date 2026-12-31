// The update button: what a release says of itself, and its files put in place of the running ones (UpdateRules.h).
#include "Test.h"

#include "UpdateRules.h"

#include <fstream>

using namespace UpdateRules;

namespace
{
	struct Folder
	{
		fs::path path = Test::TempPath("f4mp-update", "");

		Folder() { fs::create_directories(path); }
		~Folder()
		{
			std::error_code ignored;
			fs::remove_all(path, ignored);
		}
		void Put(std::string_view a_name, std::string_view a_text) const
		{
			fs::create_directories((path / a_name).parent_path());
			std::ofstream{ path / a_name, std::ios::binary } << a_text;
		}
		std::string Read(std::string_view a_name) const
		{
			std::ifstream in{ path / a_name, std::ios::binary };
			return { std::istreambuf_iterator<char>{ in }, {} };
		}
		std::size_t Files() const
		{
			return static_cast<std::size_t>(std::ranges::count_if(fs::recursive_directory_iterator{ path }, [](const auto& a_one) { return a_one.is_regular_file(); }));
		}
	};

	std::span<const std::uint8_t> Bytes(std::string_view a_text) { return { reinterpret_cast<const std::uint8_t*>(a_text.data()), a_text.size() }; }

	struct Made
	{
		std::string text;
		std::string bytes;
	};
	Made Make(std::string_view a_version, std::initializer_list<std::pair<std::string_view, std::string_view>> a_files)
	{
		Made made{ .text = std::format("version={}\r\n", a_version) };
		for (const auto& [path, text] : a_files) {
			made.text += std::format("file={} {} {}\r\n", Sha256(Bytes(text)), text.size(), path);
			made.bytes += text;
		}
		return made;
	}

	constexpr std::string_view LANG = "F4SE/Plugins/F4Multiplayer/lang/en.txt";
}

TEST("update: a release's text is read, and its bytes are checked file by file")
{
	const auto made = Make("0.45.1", { { PLUGIN, "new plugin" }, { LANG, "new text" } });
	const auto release = Read(made.text);
	REQUIRE(release);
	CHECK(release->version == "0.45.1");
	CHECK(release->files.size() == 2);
	CHECK(release->bytes == made.bytes.size());
	CHECK(Matches(*release, Bytes(made.bytes)));
	auto bad = made.bytes;
	bad.back() ^= 1;
	CHECK(!Matches(*release, Bytes(bad)));
	CHECK(!Matches(*release, Bytes(made.bytes.substr(1))));
	CHECK(Sha256(Bytes("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST("update: a release that names anything but the mod's own files is refused whole")
{
	for (const std::string_view path : { "../Fallout4.exe", "F4SE/Plugins/F4Multiplayer/../../../Fallout4.exe", "F4SE/Plugins/Other.dll", "F4SE/Plugins/F4Multiplayer.ini", "C:/x.dll", "/x",
			 "F4SE\\Plugins\\F4Multiplayer.dll", "Interface/F4Multiplayer/", "Interface/F4Multiplayer/a b.swf", "Interface/F4Multiplayer//a.swf", "Interface/F4Multiplayer/a.f4mp-old", "" }) {
		CHECK(!IsOurs(path));
		CHECK(!Read(Make("0.45.1", { { PLUGIN, "x" }, { path, "y" } }).text));
	}
	CHECK(IsOurs("Interface/F4Multiplayer/MPMenu.swf"));
	CHECK(IsOurs("F4Multiplayer/F4MPServer.exe"));
}

TEST("update: what is no release is none")
{
	CHECK(!Read(""));
	CHECK(!Read("<html>Not found</html>"));
	CHECK(!Read(Make("0.45.1", { { LANG, "no plugin" } }).text));
	CHECK(!Read(Make("newest", { { PLUGIN, "x" } }).text));
	CHECK(!Read(Make("0.45.1", { { PLUGIN, "x" }, { PLUGIN, "y" } }).text));  // the same file twice
	const auto good = Make("0.45.1", { { PLUGIN, "x" } }).text;
	CHECK(Read(good + "later=something\n"));
	auto size = good;
	size.replace(size.find(" 1 "), 3, " 99999999999 ");
	CHECK(!Read(size));
}

TEST("update: only a newer version is an update")
{
	CHECK(Newer("0.45.1", "0.45.0"));
	CHECK(Newer("0.45.10", "0.45.9"));
	CHECK(!Newer("0.45.0", "0.45.0"));
	CHECK(!Newer("0.44.9", "0.45.0"));
	CHECK(!Newer("x", "0.45.0"));
}

TEST("update: the new files take the old ones' names, the settings stay, and the next start clears the old away")
{
	Folder data;
	data.Put(PLUGIN, "old plugin");
	data.Put("F4SE/Plugins/F4Multiplayer.ini", "bHost = true");
	data.Put("F4SE/Plugins/Other.dll", "another mod");
	data.Put(LANG, "old text");
	const auto made = Make("0.45.1", { { PLUGIN, "new plugin" }, { LANG, "new text" }, { "Interface/F4Multiplayer/New.swf", "movie" }, { "F4Multiplayer/EMPTY", "" } });
	const auto release = Read(made.text);
	REQUIRE(release);
	CHECK(Place(*release, Bytes(made.bytes), data.path) == "");
	CHECK(data.Read(PLUGIN) == "new plugin");
	CHECK(data.Read(LANG) == "new text");
	CHECK(data.Read("Interface/F4Multiplayer/New.swf") == "movie");
	CHECK(data.Read("F4SE/Plugins/F4Multiplayer.dll.f4mp-old") == "old plugin");
	CHECK(!fs::exists(data.path / STAGE));
	CHECK(Clear(data.path) == 2);
	CHECK(data.Files() == 6);
	CHECK(data.Read("F4SE/Plugins/F4Multiplayer.ini") == "bHost = true");
	CHECK(data.Read("F4SE/Plugins/Other.dll") == "another mod");
	CHECK(Clear(data.path) == 0);
}

TEST("update: a file that can't be replaced leaves every file as it was")
{
	Folder data;
	data.Put(PLUGIN, "old plugin");
	data.Put(LANG, "old text");
	// A folder with something in it where the last file belongs, and one already where it would be moved aside to.
	data.Put("Interface/F4Multiplayer/MPMenu.swf/in the way", "x");
	data.Put("Interface/F4Multiplayer/MPMenu.swf.f4mp-old/in the way", "x");
	const auto made = Make("0.45.1", { { PLUGIN, "new plugin" }, { LANG, "new text" }, { "Interface/F4Multiplayer/MPMenu.swf", "movie" } });
	const auto release = Read(made.text);
	REQUIRE(release);
	CHECK(Place(*release, Bytes(made.bytes), data.path) != "");
	CHECK(data.Read(PLUGIN) == "old plugin");
	CHECK(data.Read(LANG) == "old text");
	CHECK(!fs::exists(data.path / STAGE));
	CHECK(data.Files() == 4);
}
