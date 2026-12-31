#pragma once

#include "VersionCheck.h"

#include <sodium.h>

#include <algorithm>
#include <array>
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

// An update of the mod from inside the game (Updater.cpp): what a release says of itself and how its files are put in place.
// Needs neither the game nor the network, so it is tested (tests/UpdateTests.cpp).
//
// Beside the zip people install by hand, a release holds two files made by tools/package.ps1:
//   - mod-files.txt: "version=0.45.1", then "file=<sha-256> <bytes> <path under Data>" for each file of the mod;
//   - mod-files.bin: those files' bytes, one after another in that order.
// No archive to unpack, so no code of ours to unpack one, and every file is checked against its hash before any is touched.
//
// The running game holds F4Multiplayer.dll open. Windows lets it be renamed all the same, so each old file is moved aside
// (OLD at its end) and the new one takes its name: the next start loads that, and clears the old ones away.
namespace UpdateRules
{
	namespace fs = std::filesystem;

	constexpr std::string_view OLD = ".f4mp-old";
	constexpr std::string_view PLUGIN = "F4SE/Plugins/F4Multiplayer.dll";
	constexpr std::string_view STAGE = "F4SE/Plugins/F4Multiplayer/update";       // the new files, until all are written
	constexpr std::array       FOLDERS{ std::string_view{ "F4SE/Plugins/F4Multiplayer/" }, std::string_view{ "Interface/F4Multiplayer/" }, std::string_view{ "F4Multiplayer/" } };
	constexpr std::size_t      MOST_TEXT = 64 * 1024;
	constexpr std::uint64_t    MOST_BYTES = 200ull * 1024 * 1024;
	constexpr std::size_t      MOST_FILES = 500;

	struct File
	{
		std::string   sha256;  // lower-case hex
		std::uint64_t bytes = 0;
		std::string   path;    // under Data, with '/'

		friend bool operator==(const File&, const File&) = default;
	};

	struct Release
	{
		std::string       version;
		std::vector<File> files;
		std::uint64_t     bytes = 0;  // of all of them
	};

	// Whether an update may write this path: a file of the mod's own, never the player's settings, and nothing that leads
	// out of the mod's folders.
	[[nodiscard]] inline bool IsOurs(std::string_view a_path)
	{
		const auto plain = [](char a_c) {
			return (a_c >= 'a' && a_c <= 'z') || (a_c >= 'A' && a_c <= 'Z') || (a_c >= '0' && a_c <= '9') || a_c == '.' || a_c == '-' || a_c == '_' || a_c == '/';
		};
		if (a_path.size() > 200 || !std::ranges::all_of(a_path, plain) || a_path.find("..") != a_path.npos || a_path.find("//") != a_path.npos || a_path.find("/.") != a_path.npos ||
			a_path.find("./") != a_path.npos || a_path.ends_with('/') || a_path.ends_with('.') || a_path.ends_with(".ini") || a_path.ends_with(OLD)) {
			return false;
		}
		return a_path == PLUGIN || std::ranges::any_of(FOLDERS, [&](std::string_view a_folder) { return a_path.starts_with(a_folder); });
	}

	// mod-files.txt. None: it is not one, or names something an update of ours never would; then nothing of it is used.
	[[nodiscard]] inline std::optional<Release> Read(std::string_view a_text)
	{
		Release release;
		if (a_text.size() > MOST_TEXT) {
			return std::nullopt;
		}
		while (!a_text.empty()) {
			const auto end = a_text.find('\n');
			auto       line = a_text.substr(0, end);
			a_text = end == a_text.npos ? std::string_view{} : a_text.substr(end + 1);
			if (line.ends_with('\r')) {
				line.remove_suffix(1);
			}
			if (line.starts_with("version=")) {
				release.version = line.substr(8);
			} else if (line.starts_with("file=")) {
				line.remove_prefix(5);
				const auto first = line.find(' ');
				const auto second = first == line.npos ? line.npos : line.find(' ', first + 1);
				if (second == line.npos) {
					return std::nullopt;
				}
				File       file{ .sha256 = std::string{ line.substr(0, first) }, .path = std::string{ line.substr(second + 1) } };
				const auto size = line.substr(first + 1, second - first - 1);
				const auto [at, error] = std::from_chars(size.data(), size.data() + size.size(), file.bytes);
				if (error != std::errc{} || at != size.data() + size.size() || file.bytes > MOST_BYTES || file.sha256.size() != 64 ||
					file.sha256.find_first_not_of("0123456789abcdef") != file.sha256.npos || !IsOurs(file.path) || release.files.size() >= MOST_FILES ||
					std::ranges::any_of(release.files, [&](const File& a_other) { return a_other.path == file.path; })) {
					return std::nullopt;
				}
				release.bytes += file.bytes;
				release.files.push_back(std::move(file));
			}
			// (any other line is for a later version of this)
		}
		if (!VersionCheck::Parse(release.version) || release.bytes > MOST_BYTES || std::ranges::none_of(release.files, [](const File& a_file) { return a_file.path == PLUGIN; })) {
			return std::nullopt;
		}
		return release;
	}

	[[nodiscard]] inline bool Newer(std::string_view a_version, std::string_view a_ours)
	{
		const auto theirs = VersionCheck::Parse(a_version);
		const auto ours = VersionCheck::Parse(a_ours);
		return theirs && ours && *theirs > *ours;
	}

	[[nodiscard]] inline std::string Sha256(std::span<const std::uint8_t> a_bytes)
	{
		std::array<unsigned char, crypto_hash_sha256_BYTES> hash{};
		crypto_hash_sha256(hash.data(), a_bytes.data(), a_bytes.size());
		std::string out;
		for (const auto byte : hash) {
			constexpr std::string_view HEX = "0123456789abcdef";
			out += HEX[byte >> 4];
			out += HEX[byte & 15];
		}
		return out;
	}

	// Whether mod-files.bin is what mod-files.txt says, every file of it.
	[[nodiscard]] inline bool Matches(const Release& a_release, std::span<const std::uint8_t> a_bytes)
	{
		if (a_bytes.size() != a_release.bytes) {
			return false;
		}
		std::size_t at = 0;
		return std::ranges::all_of(a_release.files, [&](const File& a_file) {
			const auto part = a_bytes.subspan(at, static_cast<std::size_t>(a_file.bytes));
			at += part.size();
			return Sha256(part) == a_file.sha256;
		});
	}

	// Puts a release that Matches in place under a_data (the game's Data folder). "" when it is; else why not, with every file
	// as it was. The new files are all written first, so a full disk is found before anything is moved.
	[[nodiscard]] inline std::string Place(const Release& a_release, std::span<const std::uint8_t> a_bytes, const fs::path& a_data)
	{
		std::error_code error;
		const auto      stage = a_data / STAGE;
		const auto      drop = [&] {
			std::error_code ignored;
			fs::remove_all(stage, ignored);
		};
		drop();
		std::size_t at = 0;
		for (const auto& file : a_release.files) {
			const auto to = stage / file.path;
			fs::create_directories(to.parent_path(), error);
			std::ofstream out{ to, std::ios::binary | std::ios::trunc };
			out.write(reinterpret_cast<const char*>(a_bytes.data() + at), static_cast<std::streamsize>(file.bytes));
			out.close();
			at += static_cast<std::size_t>(file.bytes);
			if (!out) {
				drop();
				return "could not write " + file.path;
			}
		}
		struct Moved
		{
			fs::path to;
			fs::path old;
			bool     had = false;
			bool     placed = false;
		};
		std::vector<Moved> moved;
		std::string        why;
		for (const auto& file : a_release.files) {
			auto& one = moved.emplace_back();
			one.to = a_data / file.path;
			one.old = one.to;
			one.old += OLD;
			fs::create_directories(one.to.parent_path(), error);
			error.clear();
			if (fs::exists(one.to, error)) {
				fs::rename(one.to, one.old, error);
				if (error) {
					why = "could not move the old " + file.path + " aside: " + error.message();
					break;
				}
				one.had = true;
			}
			error.clear();
			fs::rename(stage / file.path, one.to, error);
			if (error) {
				why = "could not put " + file.path + " in place: " + error.message();
				break;
			}
			one.placed = true;
		}
		if (!why.empty()) {
			for (auto it = moved.rbegin(); it != moved.rend(); ++it) {
				std::error_code back;
				if (it->placed) {
					fs::remove(it->to, back);
				}
				if (it->had) {
					fs::rename(it->old, it->to, back);
					if (back) {
						why += "; and " + it->to.filename().string() + " is still named " + it->old.filename().string();
					}
				}
			}
		}
		drop();
		return why;
	}

	// The old files of an update that was put in place before this start (and what one cut short left). How many went.
	inline std::size_t Clear(const fs::path& a_data)
	{
		std::size_t     gone = 0;
		std::error_code error;
		fs::remove_all(a_data / STAGE, error);
		const auto drop = [&](const fs::path& a_path) {
			std::error_code ignored;
			gone += fs::remove(a_path, ignored) ? 1 : 0;
		};
		auto plugin = a_data / PLUGIN;
		plugin += OLD;
		drop(plugin);
		for (const auto folder : FOLDERS) {
			std::vector<fs::path> old;
			for (fs::recursive_directory_iterator it{ a_data / folder, fs::directory_options::skip_permission_denied, error }, end; !error && it != end; it.increment(error)) {
				if (it->path().extension() == OLD) {
					old.push_back(it->path());
				}
			}
			std::ranges::for_each(old, drop);
		}
		return gone;
	}
}
