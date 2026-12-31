#pragma once

#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// A bug report as a post to a Discord channel (its webhook), in a form Discord takes: a forum channel gets a post for each
// report, so the channel is the list of what there is to fix; a text channel gets a message. ReportSend sends it. Kept free
// of the game and the web, so it can be tested.
//
// The link is not the mod's to carry: whoever has it can post there. It is one line of a file its owner puts in the game's
// folder (ReportSend::LINK_FILE), and never in a log, a report or the menu.
namespace ReportPost
{
	inline constexpr std::size_t MOST_FILE = 8 * 1024 * 1024;  // Discord takes 10 MB in all
	inline constexpr std::size_t MOST_FILES = 9;               // it takes 10
	inline constexpr std::size_t MOST_TITLE = 90;              // characters; it takes 100
	inline constexpr std::size_t MOST_TEXT = 1500;             // it takes 2000

	// Whether a line of the file is a link to post to: Discord's own, nothing else (a report goes nowhere by a typing mistake).
	constexpr bool Good(std::string_view a_link)
	{
		for (const std::string_view start : { "https://discord.com/api/webhooks/", "https://discordapp.com/api/webhooks/" }) {
			if (a_link.starts_with(start) && a_link.size() > start.size() + 20 && a_link.size() < 300) {
				for (const char c : a_link.substr(start.size())) {
					if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_' || c == '/')) {
						return false;
					}
				}
				return true;
			}
		}
		return false;
	}

	// The first line of the file that is no comment, without what an editor leaves around it.
	inline std::string LinkIn(std::string_view a_text)
	{
		if (a_text.starts_with("\xEF\xBB\xBF")) {
			a_text.remove_prefix(3);
		}
		while (!a_text.empty()) {
			const auto end = a_text.find('\n');
			auto       line = a_text.substr(0, end);
			a_text.remove_prefix(end == std::string_view::npos ? a_text.size() : end + 1);
			while (!line.empty() && std::string_view{ " \t\r\"" }.contains(line.back())) {
				line.remove_suffix(1);
			}
			while (!line.empty() && std::string_view{ " \t\"" }.contains(line.front())) {
				line.remove_prefix(1);
			}
			if (!line.empty() && line.front() != '#') {
				return Good(line) ? std::string{ line } : std::string{};
			}
		}
		return {};
	}

	// The first a_most characters of UTF-8 text, never cut inside one.
	inline std::string_view First(std::string_view a_text, std::size_t a_most)
	{
		std::size_t characters = 0;
		for (std::size_t i = 0; i < a_text.size(); ++i) {
			if ((static_cast<unsigned char>(a_text[i]) & 0xC0) != 0x80 && characters++ == a_most) {
				return a_text.substr(0, i);
			}
		}
		return a_text;
	}

	inline std::string Json(std::string_view a_text)
	{
		std::string out = "\"";
		for (const char c : a_text) {
			if (c == '"' || c == '\\') {
				out += '\\';
				out += c;
			} else if (c == '\n') {
				out += "\\n";
			} else if (static_cast<unsigned char>(c) < 0x20) {
				out += ' ';
			} else {
				out += c;
			}
		}
		return out + '"';
	}

	struct Report
	{
		std::string                                      said;   // the player's words
		std::vector<std::pair<std::string, std::string>> facts;  // "Version", "0.46.0": a line each
	};

	inline std::string Title(const Report& a_report)
	{
		std::string_view text = a_report.said;
		text = text.substr(0, text.find('\n'));
		return text.empty() ? std::string{ "Bug report" } : First(text, MOST_TITLE).size() == text.size() ? std::string{ text } : std::string{ First(text, MOST_TITLE) } + "...";
	}

	// a_forum: a forum channel wants a title for the post, a text channel refuses one.
	inline std::string Payload(const Report& a_report, bool a_forum)
	{
		std::string text{ a_report.said.empty() ? std::string_view{ "(nothing typed)" } : First(a_report.said, MOST_TEXT) };
		text += "\n";
		for (const auto& [name, value] : a_report.facts) {
			text += std::format("\n**{}:** {}", name, First(value, 60));
		}
		// Nobody is pinged by what a player types.
		return std::format("{{{}\"content\":{},\"allowed_mentions\":{{\"parse\":[]}}}}", a_forum ? "\"thread_name\":" + Json(Title(a_report)) + "," : "", Json(text));
	}

	struct File
	{
		std::string name;  // ours: "F4Multiplayer-report-<date>_<time>.txt"
		std::string text;
	};

	inline constexpr std::string_view BOUNDARY = "----SoleSurvivorsReport7f3a9c51";

	inline std::string Type() { return std::format("multipart/form-data; boundary={}", BOUNDARY); }

	// The post's body. Files past what Discord takes are cut at their end, or left out (a report's facts come first in it).
	inline std::string Body(const Report& a_report, const std::vector<File>& a_files, bool a_forum)
	{
		std::string out = std::format("--{}\r\nContent-Disposition: form-data; name=\"payload_json\"\r\nContent-Type: application/json\r\n\r\n{}\r\n", BOUNDARY, Payload(a_report, a_forum));
		std::size_t room = MOST_FILE;
		std::size_t number = 0;
		for (const auto& file : a_files) {
			const auto text = std::string_view{ file.text }.substr(0, room);
			if (text.empty() || number == MOST_FILES) {
				continue;
			}
			room -= text.size();
			out += std::format("--{}\r\nContent-Disposition: form-data; name=\"files[{}]\"; filename=\"{}\"\r\nContent-Type: text/plain; charset=utf-8\r\n\r\n", BOUNDARY, number++, file.name);
			out += text;
			out += "\r\n";
		}
		return out + std::format("--{}--\r\n", BOUNDARY);
	}
}
