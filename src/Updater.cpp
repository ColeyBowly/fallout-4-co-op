#include "Updater.h"

#include "Config.h"
#include "Http.h"
#include "ModIdentity.h"
#include "Platform.h"
#include "UpdateRules.h"
#include "game/UiMainMenuEntry.h"

#include <Windows.h>
#include <shellapi.h>

#undef ERROR  // wingdi.h's, which collides with REX::ERROR

#include <atomic>
#include <format>
#include <functional>
#include <mutex>
#include <thread>

namespace Updater
{
	namespace
	{
		std::mutex                          lock;
		State                               state;                     // under lock
		std::optional<UpdateRules::Release> release;                   // under lock: the newer one
		std::string                         source;                    // under lock: the dev channel's, else ""
		std::atomic<bool>                   working{ false };
		std::atomic<bool>                   offers{ false };
		bool                                asked = false;             // main thread

		void Set(Stage a_stage, int a_percent = 0)
		{
			std::scoped_lock l{ lock };
			state.stage = a_stage;
			state.percent = a_percent;
			offers = release.has_value() && a_stage != Stage::kAsking;
		}

		std::string Address(std::string_view a_version, std::string_view a_file)
		{
			std::scoped_lock l{ lock };
			if (!source.empty()) {
				return std::format("{}/{}", source, a_file);
			}
			return a_version.empty() ? std::format("{}/releases/latest/download/{}", ModIdentity::PROJECT, a_file) :
			                           std::format("{}/releases/download/v{}/{}", ModIdentity::PROJECT, a_version, a_file);
		}

		void AskNow()
		{
			Http       http;
			bool       missing = false;
			const auto text = http.Get(Address({}, "mod-files.txt"), UpdateRules::MOST_TEXT, missing, {});
			if (!text) {
				REX::INFO("Updater: {}", missing ? "no release is out" : "GitHub could not be asked for a newer version");
				Set(missing ? Stage::kCurrent : Stage::kUnreached);
				return;
			}
			auto read = UpdateRules::Read({ reinterpret_cast<const char*>(text->data()), text->size() });
			if (!read) {
				REX::WARN("Updater: the release's mod-files.txt could not be read");
				Set(Stage::kUnreached);
				return;
			}
			const bool newer = UpdateRules::Newer(read->version, VersionCheck::OWN);
			REX::INFO("Updater: version {} is out, this is {}{}", read->version, VersionCheck::OWN, newer ? "" : ": none newer");
			{
				std::scoped_lock l{ lock };
				state.version = read->version;
				release = newer ? std::move(read) : std::nullopt;
			}
			Set(newer ? Stage::kOut : Stage::kCurrent);
		}

		void GetNow()
		{
			UpdateRules::Release wanted;
			{
				std::scoped_lock l{ lock };
				if (!release) {
					return;
				}
				wanted = *release;
			}
			Http       http;
			bool       missing = false;
			const auto bytes = http.Get(Address(wanted.version, "mod-files.bin"), wanted.bytes, missing, [&](std::uint64_t a_got) {
				Set(Stage::kGetting, static_cast<int>(a_got * 100 / (std::max<std::uint64_t>)(wanted.bytes, 1)));
			});
			if (!bytes) {
				Set(Stage::kUnreached);
				return;
			}
			if (!UpdateRules::Matches(wanted, *bytes)) {
				REX::WARN("Updater: the {} bytes that came are not version {} as its release describes it: nothing was changed", bytes->size(), wanted.version);
				Set(Stage::kDamaged);
				return;
			}
			Set(Stage::kPlacing, 100);
			if (const auto why = UpdateRules::Place(wanted, *bytes, Platform::GamePath("Data")); !why.empty()) {
				REX::WARN("Updater: version {} is not in place: {}", wanted.version, why);
				Set(Stage::kNotPlaced);
				return;
			}
			REX::INFO("Updater: version {} is in place ({} files): the next start of the game is that one", wanted.version, wanted.files.size());
			Set(Stage::kDone);
		}

		void Work(Stage a_stage, void (*a_work)())
		{
			if (working.exchange(true)) {
				return;
			}
			Set(a_stage);
			const auto failed = [](const char* a_what) {
				REX::WARN("Updater: {}", a_what);
				Set(Stage::kUnreached);
			};
			try {
				std::thread{ [a_work, failed] {
					try {
						a_work();
					} catch (const std::exception& e) {
						failed(e.what());
					}
					working = false;
				} }.detach();
			} catch (const std::exception& e) {
				failed(e.what());
				working = false;
			}
		}
	}

	void Install()
	{
		if (const auto gone = UpdateRules::Clear(Platform::GamePath("Data"))) {
			REX::INFO("Updater: updated to {}: {} files of the version before are cleared away", VersionCheck::OWN, gone);
		}
	}

	void Frame()
	{
		if (!asked && Config::Get().checkForUpdates && UiMainMenuEntry::MainMenuThere()) {
			Ask();
		}
	}

	State Now()
	{
		std::scoped_lock l{ lock };
		return state;
	}

	bool Offers()
	{
		return offers.load();
	}

	void Ask()
	{
		asked = true;
		if (Now().stage != Stage::kDone) {  // in place already: this start stays the old version
			Work(Stage::kAsking, AskNow);
		}
	}

	void Get()
	{
		if (Now().stage != Stage::kDone && !ManagedElsewhere()) {
			Work(Stage::kGetting, GetNow);
		}
	}

	bool ManagedElsewhere()
	{
		return GetModuleHandleW(L"usvfs_x64.dll") != nullptr;
	}

	void OpenPage()
	{
		try {
			std::thread{ [] {
				const auto page = std::format("{}/releases/latest", ModIdentity::PROJECT);
				const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
				ShellExecuteW(nullptr, L"open", std::wstring{ page.begin(), page.end() }.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
				if (SUCCEEDED(com)) {
					CoUninitialize();
				}
			} }.detach();
		} catch (const std::exception&) {
			REX::WARN("Updater: could not start the shell worker");
		}
	}

	void SetSource(std::string_view a_base)
	{
		std::scoped_lock l{ lock };
		source = a_base;
	}
}
