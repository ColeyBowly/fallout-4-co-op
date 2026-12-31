// A bug report as a post to a Discord channel (src/ReportPost.h): the link's file, the title, what a player may type.

#include "ReportPost.h"

namespace
{
	const std::string LINK = "https://discord.com/api/webhooks/123456789012345678/abcDEF_ghi-JKL0123456789";
}

TEST("report post: the link is the file's first line that is no comment, and only ever Discord's")
{
	CHECK(ReportPost::LinkIn(LINK) == LINK);
	CHECK(ReportPost::LinkIn("\xEF\xBB\xBF# where bug reports go\r\n\r\n  \"" + LINK + "\" \r\nmore") == LINK);
	CHECK(ReportPost::LinkIn("").empty());
	CHECK(ReportPost::LinkIn("# nothing yet\n").empty());
	CHECK(ReportPost::LinkIn("https://example.com/api/webhooks/123456789012345678/abcDEF_ghi-JKL0123456789").empty());
	CHECK(ReportPost::LinkIn("http://discord.com/api/webhooks/123456789012345678/abcDEF_ghi-JKL0123456789").empty());
	CHECK(ReportPost::LinkIn("https://discord.com/api/webhooks/1").empty());
	CHECK(ReportPost::LinkIn(LINK + "?wait=true").empty());
	CHECK(ReportPost::LinkIn(LINK + "\\@example.com").empty());
}

TEST("report post: the title is the first line typed, whole characters only")
{
	CHECK(ReportPost::Title({ .said = "" }) == "Bug report");
	CHECK(ReportPost::Title({ .said = "Codsworth repeats\nover and over" }) == "Codsworth repeats");
	std::string many;
	for (int i = 0; i < 200; ++i) {
		many += "\xC3\xBC";  // ü
	}
	const auto title = ReportPost::Title({ .said = many });
	CHECK(title.size() == ReportPost::MOST_TITLE * 2 + 3);
	CHECK(title.ends_with("\xC3\xBC..."));
}

TEST("report post: what is typed can neither break the message nor ping anyone")
{
	const ReportPost::Report report{ .said = "he said \"hi\" \\ @everyone\nthen\x01 it froze", .facts = { { "Version", "0.46.0" } } };
	const auto               forum = ReportPost::Payload(report, true);
	CHECK(forum == "{\"thread_name\":\"he said \\\"hi\\\" \\\\ @everyone\",\"content\":\"he said \\\"hi\\\" \\\\ @everyone\\nthen  it froze\\n\\n**Version:** 0.46.0\","
	               "\"allowed_mentions\":{\"parse\":[]}}");
	CHECK(!ReportPost::Payload(report, false).contains("thread_name"));
	CHECK(ReportPost::Payload({ .said = std::string(5000, 'a') }, false).size() < 2000);
}

TEST("report post: the files go with it, cut to what Discord takes")
{
	const std::vector<ReportPost::File> files{ { "one.txt", "first" }, { "gone.txt", "" }, { "two.txt", std::string(ReportPost::MOST_FILE, 'x') }, { "three.txt", "no room" } };
	const auto                          body = ReportPost::Body({ .said = "hello" }, files, true);
	CHECK(body.starts_with(std::string{ "--" } + std::string{ ReportPost::BOUNDARY } + "\r\n"));
	CHECK(body.ends_with(std::string{ "--" } + std::string{ ReportPost::BOUNDARY } + "--\r\n"));
	CHECK(body.contains("name=\"files[0]\"; filename=\"one.txt\""));
	CHECK(body.contains("name=\"files[1]\"; filename=\"two.txt\""));
	CHECK(!body.contains("gone.txt"));
	CHECK(!body.contains("three.txt"));
	CHECK(body.size() < ReportPost::MOST_FILE + 2048);
}
