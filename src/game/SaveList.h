#pragma once

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

// The characters a player has, each with its newest save, for the party in the main menu (net/RoomLink.h): there the player
// picks who they play before any world is loaded, so they are read off the files, from the first few hundred bytes of each.
// Nothing is written, and a file that can't be read is left out. Free of the game (tests/SaveListTests.cpp).
namespace SaveList
{
	struct Save
	{
		std::string   file;       // its name without ".fos": what the game's own "load" takes
		std::string   character;  // which character: the ID in the file's name, or its name when the file is called otherwise
		std::string   name;       // "" for one that has none yet
		std::string   place;
		std::uint32_t level = 0;
		std::uint64_t at = 0;     // when it was saved, as Windows counts

		bool operator==(const Save&) const = default;
	};

	// What of a file is read: a header is about 150 bytes, and the longest name and place fit too.
	inline constexpr std::size_t HEAD = 1024;

	// The game writes a save's texts as UTF-8 or as the Windows code page of Western Europe, by its language and version.
	[[nodiscard]] inline bool IsUtf8(std::string_view a_text)
	{
		for (std::size_t i = 0; i < a_text.size();) {
			const auto        c = static_cast<unsigned char>(a_text[i]);
			const std::size_t length = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
			if (length == 0 || i + length > a_text.size()) {
				return false;
			}
			for (std::size_t k = 1; k < length; ++k) {
				if ((static_cast<unsigned char>(a_text[i + k]) & 0xC0) != 0x80) {
					return false;
				}
			}
			i += length;
		}
		return true;
	}

	[[nodiscard]] inline std::string Utf8(std::string_view a_text)
	{
		std::string out;
		if (IsUtf8(a_text)) {
			out = a_text;
		} else {
			for (const char raw : a_text) {
				const auto c = static_cast<unsigned char>(raw);
				if (c < 0x80) {
					out += raw;
				} else if (c >= 0xA0) {  // the same letter in Unicode
					out += static_cast<char>(0xC0 | (c >> 6));
					out += static_cast<char>(0x80 | (c & 0x3F));
				}  // 0x80-0x9F are quotes and dashes, in no name worth a table
			}
		}
		std::erase_if(out, [](const unsigned char c) { return c < 0x20 || c == 0x7F; });
		return out;
	}

	// The character's ID in a name the game gives a save: "<kind><n>_<8 hex digits>_<name in hex>_<place>_...".
	[[nodiscard]] inline std::optional<std::string_view> IdIn(std::string_view a_file)
	{
		const auto start = a_file.find('_');
		if (start == std::string_view::npos || a_file.size() < start + 10 || a_file[start + 9] != '_') {
			return std::nullopt;
		}
		const auto id = a_file.substr(start + 1, 8);
		const bool hex = std::ranges::all_of(id, [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f'); });
		return hex ? std::optional{ id } : std::nullopt;
	}

	// A save's head. None: no save of this game, or cut short.
	[[nodiscard]] inline std::optional<Save> Read(std::string_view a_file, std::span<const std::uint8_t> a_head)
	{
		constexpr std::string_view MAGIC = "FO4_SAVEGAME";
		std::size_t                at = 0;
		bool                       ok = true;
		const auto                 number = [&](std::size_t a_bytes) {
            std::uint64_t value = 0;
            if (!ok || at + a_bytes > a_head.size()) {
                ok = false;
                return value;
            }
            for (std::size_t i = 0; i < a_bytes; ++i) {
                value |= static_cast<std::uint64_t>(a_head[at + i]) << (8 * i);
            }
            at += a_bytes;
            return value;
		};
		const auto text = [&] {
			const auto length = static_cast<std::size_t>(number(2));
			if (!ok || at + length > a_head.size()) {
				ok = false;
				return std::string{};
			}
			std::string value{ reinterpret_cast<const char*>(a_head.data() + at), length };
			at += length;
			return value;
		};
		if (a_head.size() < MAGIC.size() || std::string_view{ reinterpret_cast<const char*>(a_head.data()), MAGIC.size() } != MAGIC) {
			return std::nullopt;
		}
		at = MAGIC.size();
		Save save;
		save.file = a_file;
		static_cast<void>(number(4));  // the header's size
		static_cast<void>(number(4));  // its version
		static_cast<void>(number(4));  // the save's number
		save.name = Utf8(text());
		save.level = static_cast<std::uint32_t>(number(4));
		save.place = Utf8(text());
		static_cast<void>(text());     // the time played
		static_cast<void>(text());     // the race
		static_cast<void>(number(2));  // the sex
		static_cast<void>(number(4));  // XP
		static_cast<void>(number(4));  // XP to the next level
		save.at = number(8);
		if (!ok) {
			return std::nullopt;
		}
		const auto id = IdIn(a_file);
		save.character = id ? std::string{ *id } : "name:" + save.name;
		return save;
	}

	// One save for each character, its newest, the character played last first.
	[[nodiscard]] inline std::vector<Save> Newest(std::vector<Save> a_saves)
	{
		std::ranges::sort(a_saves, [](const Save& a_lhs, const Save& a_rhs) { return a_lhs.at != a_rhs.at ? a_lhs.at > a_rhs.at : a_lhs.file < a_rhs.file; });
		std::vector<Save> out;
		for (auto& save : a_saves) {
			if (std::ranges::none_of(out, [&](const Save& a_kept) { return a_kept.character == save.character; })) {
				out.push_back(std::move(save));
			}
		}
		return out;
	}

	// Whether the game's "load" can be handed a file's name as it is: one with a space or a quote would be cut there.
	[[nodiscard]] inline bool Loadable(std::string_view a_file)
	{
		return !a_file.empty() && std::ranges::all_of(a_file, [](const unsigned char c) { return c > 0x20 && c < 0x7F && c != '"' && c != ';' && c != '\\' && c != '/'; });
	}

	// The characters in a_folder. An empty list for a folder that isn't there.
	[[nodiscard]] inline std::vector<Save> Look(const std::filesystem::path& a_folder)
	{
		std::vector<Save> saves;
		std::error_code   error;
		for (std::filesystem::directory_iterator it{ a_folder, error }, end; !error && it != end; it.increment(error)) {
			const auto extension = it->path().extension().wstring();
			if (extension.size() != 4 || (extension[1] | 0x20) != L'f' || (extension[2] | 0x20) != L'o' || (extension[3] | 0x20) != L's') {
				continue;
			}
			std::string file;
			for (const auto c : it->path().stem().wstring()) {
				file += c < 0x80 ? static_cast<char>(c) : '\x7F';  // not Loadable
			}
			if (!Loadable(file)) {
				continue;
			}
			std::ifstream             in{ it->path(), std::ios::binary };
			std::vector<std::uint8_t> head(HEAD);
			in.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
			head.resize(static_cast<std::size_t>(in.gcount()));
			if (auto save = Read(file, head)) {
				saves.push_back(std::move(*save));
			}
		}
		return Newest(std::move(saves));
	}
}
