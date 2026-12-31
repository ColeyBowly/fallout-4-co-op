#pragma once

#include <Windows.h>
#include <winhttp.h>

#undef ERROR  // wingdi.h's, which collides with REX::ERROR

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The mod's two uses of the web: the update from its page (Updater), and a bug report its player sends (ReportSend).
// Blocks: on a thread of its own, never the game's.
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
			std::vector<std::uint8_t> out;
			const auto status = Ask(L"GET", a_url, {}, {}, a_most, out, a_progress);
			if (status && *status != 200) {
				REX::INFO("Http: the answer was {}", *status);
				a_missing = *status == 404;
			}
			return status == 200 ? std::optional{ std::move(out) } : std::nullopt;
		}

		// Sends a_body (of a_type, "multipart/form-data; boundary=...") there: the status of the answer, none with no answer.
		std::optional<std::uint32_t> Post(const std::string& a_url, std::string_view a_type, std::string_view a_body)
		{
			std::vector<std::uint8_t> out;
			return Ask(L"POST", a_url, a_type, a_body, 64 * 1024, out, {});
		}

	private:
		std::optional<std::uint32_t> Ask(const wchar_t* a_verb, const std::string& a_url, std::string_view a_type, std::string_view a_body, std::uint64_t a_most, std::vector<std::uint8_t>& a_out,
			const std::function<void(std::uint64_t)>& a_progress)
		{
			if (!ready) {
				REX::WARN("Http: this Windows has no WinHTTP");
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
			const Handle asking{ *this, server.it ? request(server.it, a_verb, path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr };
			const auto   type = a_type.empty() ? std::wstring{} : L"Content-Type: " + std::wstring{ a_type.begin(), a_type.end() };
			const auto   length = static_cast<DWORD>(a_body.size());
			if (!asking.it || !send(asking.it, type.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : type.c_str(), static_cast<DWORD>(type.size()), const_cast<char*>(a_body.data()), length, length, 0) ||
				!receive(asking.it, nullptr)) {
				return Failed("the connection");
			}
			DWORD status = 0;
			DWORD size = sizeof(status);
			headers(asking.it, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
			if (status != 200) {
				return status;
			}
			std::vector<std::uint8_t> part(64 * 1024);
			for (;;) {
				DWORD got = 0;
				if (!read(asking.it, part.data(), static_cast<DWORD>(part.size()), &got)) {
					return Failed("the download");
				}
				if (got == 0) {
					return status;
				}
				if (a_out.size() + got > a_most) {
					REX::WARN("Http: more came than there should be");
					return std::nullopt;
				}
				a_out.insert(a_out.end(), part.begin(), part.begin() + got);
				if (a_progress) {
					a_progress(a_out.size());
				}
			}
		}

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
			REX::WARN("Http: {} failed (error {})", a_what, GetLastError());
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
