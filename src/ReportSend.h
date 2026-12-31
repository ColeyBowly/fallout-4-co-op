#pragma once

#include "ReportPost.h"

#include <string>
#include <vector>

// Sends a bug report to the Discord channel its maker reads (ReportPost.h), when this PC has the link to it: only ever by
// its player's press on Send. The page says before what a report holds and what is taken out of it.
namespace ReportSend
{
	inline constexpr std::string_view LINK_FILE = "Data/F4SE/Plugins/F4Multiplayer-reports.txt";

	enum class Stage
	{
		kNone,
		kSending,
		kSent,
		kFailed,
	};

	// Whether there is somewhere to send one: read from the file each time it is asked.
	[[nodiscard]] bool Can();

	// Sends the report a_files (names in the log's folder: the player's own first) with a_report. False: one is on its way,
	// or there is no link.
	bool Send(ReportPost::Report a_report, std::vector<std::string> a_files);

	// How the last one goes. Any thread.
	[[nodiscard]] Stage Now();
	void                Forget();
}
