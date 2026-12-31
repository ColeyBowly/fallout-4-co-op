#include "Updater.h"

#include "Config.h"
#include "ModIdentity.h"
#include "Platform.h"
#include "UpdateRules.h"
#include "game/UiMainMenuEntry.h"

#include <Windows.h>
#include <shellapi.h>
#include <winhttp.h>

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

		// WinHTTP, from Windows' own folder: a preloader in the game's folder can be named winhttp.dll.
		class Http
		{
		public:
			Http() :
				dll(LoadLibraryExW(L"winhttp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
			{
				const auto get = [&]<class F>(F*& a_function, const char* a_name) {
					a_function = dll ? reinterpret_cast<F*>(reinterpret_cast<void*>(GetProcAddress(dll, a_name))) : nullptr;
					ready = ready && a_function;
				};
				get(open, "WinHttpOpen");
				get(timeouts, "WinHttpSetTimeouts");
				get(connect, "WinHttpConnect");
				get(request, "WinHttpOpenRequest");
				get(send, "WinHttpSendRequest");
				get(receive, "WinHttpReceiveResponse");
				get(headers, "WinHttpQueryHeaders");
				get(read, "WinHttpReadData");
				get(close, "WinHttpCloseHandle");
				get(crack, "WinHttpCrackUrl");
			}
			~Http()
			{
				if (dll) {
					FreeLibrary(dll);
				}
			}
			Http(const Http&) = delete;
			Http& operator=(const Http&) = delete;

			// A file from the web: none when there is no such file there (404 is "", with a_missing set), or no answer.
			std::optional<std::vector<std::uint8_t>> Get(const std::string& a_url, std::uint64_t a_most, bool& a_missing, const std::function<void(std::uint64_t)>& a_progress)
			{
				a_missing = false;
				if (!ready) {
					REX::WARN("Updater: this Windows has no WinHTTP");
					return std::nullopt;
				}
				const std::wstring url{ a_url.begin(), a_url.end() };  // ASCII, ours
				URL_COMPONENTS     parts{ .dwStructSize = sizeof(URL_COMPONENTS) };
				parts.dwHostNameLength = parts.dwUrlPathLength = static_cast<DWORD>(-1);
				if (!crack(url.c_str(), 0, 0, &parts)) {
					return Failed("the address");
				}
				const std::wstring host{ parts.lpszHostName, parts.dwHostNameLength };
				const std::wstring path{ parts.lpszUrlPath, parts.dwUrlPathLength };
				// Nothing about the player goes out: GitHub refuses a request with no agent at all, so the mod's name is one.
				const Handle session{ *this, open(L"SoleSurvivors", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0) };
				if (!session.it) {
					return Failed("WinHttpOpen");
				}
				timeouts(session.it, 10'000, 10'000, 15'000, 15'000);
				const Handle server{ *this, connect(session.it, host.c_str(), parts.nPort, 0) };
				const Handle asking{ *this, server.it ? request(server.it, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr };
				if (!asking.it || !send(asking.it, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !receive(asking.it, nullptr)) {
					return Failed("the connection");
				}
				DWORD status = 0;
				DWORD size = sizeof(status);
				headers(asking.it, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
				if (status != 200) {
					REX::INFO("Updater: the answer was {}", status);
					a_missing = status == 404;
					return std::nullopt;
				}
				std::vector<std::uint8_t> out;
				std::vector<std::uint8_t> part(64 * 1024);
				for (;;) {
					DWORD got = 0;
					if (!read(asking.it, part.data(), static_cast<DWORD>(part.size()), &got)) {
						return Failed("the download");
					}
					if (got == 0) {
						return out;
					}
					if (out.size() + got > a_most) {
						REX::WARN("Updater: more came than there should be");
						return std::nullopt;
					}
					out.insert(out.end(), part.begin(), part.begin() + got);
					if (a_progress) {
						a_progress(out.size());
					}
				}
			}

		private:
			struct Handle
			{
				Handle(const Http& a_http, HINTERNET a_it) :
					http(a_http), it(a_it)
				{}
				~Handle()
				{
					if (it) {
						http.close(it);
					}
				}
				Handle(const Handle&) = delete;
				Handle& operator=(const Handle&) = delete;

				const Http& http;
				HINTERNET   it;
			};

			static std::nullopt_t Failed(std::string_view a_what)
			{
				REX::WARN("Updater: {} failed (error {})", a_what, GetLastError());
				return std::nullopt;
			}

			HMODULE                          dll = nullptr;
			bool                             ready = true;
			decltype(WinHttpOpen)*           open = nullptr;
			decltype(WinHttpSetTimeouts)*    timeouts = nullptr;
			decltype(WinHttpConnect)*        connect = nullptr;
			decltype(WinHttpOpenRequest)*    request = nullptr;
			decltype(WinHttpSendRequest)*    send = nullptr;
			decltype(WinHttpReceiveResponse)* receive = nullptr;
			decltype(WinHttpQueryHeaders)*   headers = nullptr;
			decltype(WinHttpReadData)*       read = nullptr;
			decltype(WinHttpCloseHandle)*    close = nullptr;
			decltype(WinHttpCrackUrl)*       crack = nullptr;
		};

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
