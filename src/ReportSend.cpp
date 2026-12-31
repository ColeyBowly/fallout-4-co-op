#include "ReportSend.h"

#include "Http.h"
#include "Log.h"
#include "Platform.h"
#include "ReportBundle.h"

#include <atomic>
#include <fstream>
#include <iterator>
#include <thread>

namespace ReportSend
{
	namespace
	{
		std::atomic<Stage> stage{ Stage::kNone };

		std::string ReadAll(const std::filesystem::path& a_path)
		{
			std::ifstream in{ a_path, std::ios::binary };
			return { std::istreambuf_iterator<char>{ in }, std::istreambuf_iterator<char>{} };
		}

		std::string Link()
		{
			return ReportPost::LinkIn(ReadAll(Platform::GamePath(LINK_FILE)));
		}

		void Work(const std::string& a_link, const ReportPost::Report& a_report, const std::vector<ReportPost::File>& a_files)
		{
			Http http;
			auto status = http.Post(a_link, ReportPost::Type(), ReportPost::Body(a_report, a_files, true));
			if (status == 400) {
				status = http.Post(a_link, ReportPost::Type(), ReportPost::Body(a_report, a_files, false));  // no forum: a message
			}
			const bool sent = status && *status >= 200 && *status < 300;
			REX::INFO("Bug report: {} with {} file(s) (answer {})", sent ? "sent" : "not sent", a_files.size(), status.value_or(0));
			stage = sent ? Stage::kSent : Stage::kFailed;
		}
	}

	bool Can()
	{
		return !Link().empty();
	}

	bool Send(ReportPost::Report a_report, std::vector<std::string> a_files)
	{
		auto link = Link();
		if (link.empty() || stage.exchange(Stage::kSending) == Stage::kSending) {
			return false;
		}
		std::vector<ReportPost::File> files;
		for (auto& name : a_files) {
			auto text = ReadAll(Log::Path().parent_path() / ReportBundle::Path(name));
			files.push_back({ std::move(name), std::move(text) });
		}
		std::thread{ [link = std::move(link), report = std::move(a_report), files = std::move(files)] {
			try {
				Work(link, report, files);
			} catch (const std::exception& e) {
				REX::WARN("Bug report: not sent: {}", e.what());
				stage = Stage::kFailed;
			}
		} }.detach();
		return true;
	}

	Stage Now() { return stage; }

	void Forget()
	{
		auto over = stage.load();
		if (over != Stage::kSending) {
			stage.compare_exchange_strong(over, Stage::kNone);
		}
	}
}
