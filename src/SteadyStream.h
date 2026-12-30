#pragma once

// The game's sound, kept going when Windows takes the sound device away.
//
// Fallout 4 plays through XAudio 2.7 (2010), which holds one device for the whole run. When that device goes (a headset
// unplugged, a driver or a virtual mixer restarting, its format changed), two things happen in XAudio 2.7:
//   - Its session listener (CEngineRendererConnection::OnSessionDisconnected, on a Windows thread) takes the engine's lock
//     and waits for the mixing thread to end, while the mixing thread, which met the same error, waits for that lock. Both
//     wait forever, and the game's main thread waits for them at its next sound: the game is frozen.
//   - When the timing is kinder, the engine only stops. The game's handler for that (BSXAudio2Graph, slot 1 is its
//     per-frame work, slot 2 the error) is empty, so there is no sound until the game is restarted, and what waits for a
//     voice line to end waits on.
//
// Stream stands between XAudio and the device: the IAudioClient XAudio plays through, with the three services it asks for.
// It never tells XAudio that a device was lost. It takes the frames as before, at the pace a device would, while a thread
// of its own opens the device Windows now plays through, and hands the sound over to that. It also moves when the player
// picks another default device, as newer games do. XAudio's session listener is never registered with Windows, so the
// deadlock has no first half.
//
// No game or CommonLib code here: the unit tests run it with devices of their own (tests/SteadyStreamTests.cpp), and
// SteadySound.cpp puts it in XAudio's way.

#include <Windows.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace SteadySound
{
	using Microsoft::WRL::ComPtr;
	using Clock = std::chrono::steady_clock;

	// What the stream needs from outside, so a test can give it devices of its own.
	struct World
	{
		std::function<HRESULT(IMMDeviceEnumerator**)> devices;  // a new list of the PC's sound devices
		std::function<void(const std::string&)>       log;      // called from the stream's threads
		std::chrono::milliseconds                     retry{ 250 };   // between two tries to find a device
		std::chrono::milliseconds                     settle{ 300 };  // after a new default device, before moving to it: Windows reports one change several times
	};

	// Seen by the bug report and the dev channel.
	struct Counts
	{
		std::atomic<std::uint32_t> streams{ 0 };  // XAudio streams made
		std::atomic<std::uint32_t> lost{ 0 };     // times a device went away under one
		std::atomic<std::uint32_t> moved{ 0 };    // times one was handed to a device
		std::atomic<std::uint32_t> quiet{ 0 };    // streams without a device now
	};

	inline Counts& Count()
	{
		static Counts counts;
		return counts;
	}

	// Whether an answer means the device (or Windows' sound service) is gone, not that the call was wrong.
	constexpr bool Gone(HRESULT a_result)
	{
		switch (a_result) {
		case AUDCLNT_E_DEVICE_INVALIDATED:
		case AUDCLNT_E_RESOURCES_INVALIDATED:
		case AUDCLNT_E_SERVICE_NOT_RUNNING:
		case AUDCLNT_E_ENDPOINT_CREATE_FAILED:
		case static_cast<HRESULT>(0x800706BAL):  // RPC_S_SERVER_UNAVAILABLE: the sound service ended
		case static_cast<HRESULT>(0x800706BEL):  // RPC_S_CALL_FAILED: it ended during the call
			return true;
		default:
			return false;
		}
	}

	// The frames queued while no device plays them: a device's pace, by the clock.
	class QuietQueue
	{
	public:
		void Clear(Clock::time_point a_now)
		{
			queued_ = 0;
			since_ = a_now;
		}

		// Whether frames are played: not before the stream starts, nor after it stops.
		void Run(bool a_running, std::uint32_t a_rate, Clock::time_point a_now)
		{
			queued_ = Left(a_rate, a_now);
			since_ = a_now;
			running_ = a_running;
		}

		void Add(std::uint32_t a_frames, std::uint32_t a_rate, Clock::time_point a_now)
		{
			queued_ = Left(a_rate, a_now) + a_frames;
			since_ = a_now;
		}

		std::uint32_t Left(std::uint32_t a_rate, Clock::time_point a_now) const
		{
			if (!running_ || a_now <= since_) {
				return queued_;
			}
			const auto played = std::chrono::duration_cast<std::chrono::microseconds>(a_now - since_).count() * static_cast<std::int64_t>(a_rate) / 1'000'000;
			return played >= queued_ ? 0 : queued_ - static_cast<std::uint32_t>(played);
		}

	private:
		std::uint32_t     queued_{ 0 };
		bool              running_{ false };
		Clock::time_point since_{};
	};

	// A device opened for the stream, with what the stream uses of it.
	struct Opened
	{
		ComPtr<IAudioClient>       client;
		ComPtr<IAudioRenderClient> render;
		ComPtr<IAudioClock>        clock;
		std::wstring               id;
		std::uint64_t              frequency{ 0 };
		std::uint32_t              size{ 0 };
		std::uint32_t              period{ 0 };  // frames
		bool                       heard{ false };  // XAudio's event is set as it plays

		explicit operator bool() const { return client != nullptr; }
	};

	inline std::wstring IdOf(IMMDevice* a_device)
	{
		wchar_t* id = nullptr;
		if (!a_device || FAILED(a_device->GetId(&id)) || !id) {
			return {};
		}
		std::wstring text{ id };
		CoTaskMemFree(id);
		return text;
	}

	// The stream's state, shared by XAudio's threads, the stream's own thread and its timer. Outlives the Stream when the
	// thread is still busy opening a device.
	class Core
	{
	public:
		explicit Core(World a_world) :
			world(std::move(a_world)), wake(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {}

		~Core()
		{
			device = {};
			retired.clear();
			if (event) {
				CloseHandle(event);
			}
			if (wake) {
				CloseHandle(wake);
			}
		}

		Core(const Core&) = delete;
		Core& operator=(const Core&) = delete;

		void Wake() const { SetEvent(wake); }
		void Log(const std::string& a_text) const
		{
			if (world.log) {
				world.log(a_text);
			}
		}

		// Under the lock. The device's objects are let go by the stream's thread, never here: XAudio may still hold a
		// buffer of the device's, and letting go can wait for Windows' sound service.
		void Lose(HRESULT a_why)
		{
			if (!device) {
				return;
			}
			retired.push_back(std::move(device));
			device = {};
			quiet.Clear(Clock::now());
			quiet.Run(started, rate, Clock::now());
			lostSince = Clock::now();
			lostWhy = a_why;
			++Count().lost;
			++Count().quiet;
			StartTicking();
			Wake();
		}

		// XAudio mixes when its event is set, which the device does as it plays. Without a device this timer does.
		void StartTicking()
		{
			if (timer) {
				FILETIME due{};
				SetThreadpoolTimer(timer, &due, 10, 0);
			}
		}

		std::uint32_t QuietLeft() const { return quiet.Left(rate, Clock::now()); }

		// How many of the frames written since the last Reset have been played.
		std::uint64_t Played()
		{
			std::uint64_t played = 0;
			if (device) {
				UINT64     position = 0;
				const auto result = device.clock->GetPosition(&position, nullptr);
				if (Gone(result)) {
					Lose(result);
				} else if (SUCCEEDED(result) && device.frequency) {
					const auto frames = position / device.frequency * rate + position % device.frequency * rate / device.frequency;
					played = playedBefore + (frames > silenceFirst ? frames - silenceFirst : 0);
				}
			}
			if (!device) {
				const auto left = QuietLeft();
				played = written > left ? written - left : 0;
			}
			lastPlayed = (std::max)(lastPlayed, (std::min)(played, written));  // a clock never runs back
			return lastPlayed;
		}

		World  world;
		HANDLE wake{ nullptr };

		std::mutex               lock;  // everything below
		Opened                   device;
		std::vector<Opened>      retired;
		std::vector<std::byte>   format;  // the WAVEFORMATEX XAudio opened the first device with
		std::vector<std::byte>   scratch;
		DWORD                    flags{ 0 };
		REFERENCE_TIME           duration{ 0 };
		GUID                     session{};
		HANDLE                   event{ nullptr };  // our own handle of XAudio's event
		PTP_TIMER                timer{ nullptr };
		std::uint32_t            rate{ 0 };
		std::uint32_t            frameBytes{ 0 };
		std::uint32_t            capacity{ 0 };  // what XAudio was told, whatever the device now has
		std::uint32_t            taken{ 0 };     // frames in the buffer XAudio is filling
		bool                     takenScratch{ false };
		bool                     started{ false };
		bool                     closed{ false };
		bool                     handed{ false };        // on another device than the first, whose buffer may be fuller than XAudio reckons
		bool                     followDefault{ true };  // the game asked for Windows' default device, as it does
		std::wstring             asked;                  // the device it asked for otherwise
		QuietQueue               quiet;
		Clock::time_point        lostSince{};
		HRESULT                  lostWhy{ S_OK };
		std::uint64_t            written{ 0 };
		std::uint64_t            playedBefore{ 0 };  // on devices before this one
		std::uint64_t            silenceFirst{ 0 };  // our own silence at this device's start
		std::uint64_t            lastPlayed{ 0 };
		std::atomic<bool>        defaultChanged{ false };
	};

	// Windows' word of a new default device. It comes on a thread of Windows' that must not be held up: only a note is left.
	class DefaultWatch final : public IMMNotificationClient
	{
	public:
		explicit DefaultWatch(std::shared_ptr<Core> a_core) :
			core_(std::move(a_core)) {}

		ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
		ULONG STDMETHODCALLTYPE Release() override
		{
			const auto left = --references_;
			if (left == 0) {
				delete this;
			}
			return left;
		}
		HRESULT STDMETHODCALLTYPE QueryInterface(REFIID a_id, void** a_out) override
		{
			if (!a_out) {
				return E_POINTER;
			}
			if (a_id == __uuidof(IUnknown) || a_id == __uuidof(IMMNotificationClient)) {
				*a_out = static_cast<IMMNotificationClient*>(this);
				AddRef();
				return S_OK;
			}
			*a_out = nullptr;
			return E_NOINTERFACE;
		}
		HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow a_flow, ERole a_role, LPCWSTR) override
		{
			if (a_flow == eRender && a_role == eConsole) {
				core_->defaultChanged = true;
				core_->Wake();
			}
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override
		{
			core_->Wake();  // one may have come that a stream without a device can use
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
		HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
		HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

	private:
		~DefaultWatch() = default;

		std::atomic<ULONG>    references_{ 1 };
		std::shared_ptr<Core> core_;
	};

	// The stream's thread: lets go of lost devices, finds the next one and hands the sound over to it.
	class Keeper
	{
	public:
		explicit Keeper(std::shared_ptr<Core> a_core) :
			core_(std::move(a_core)) {}

		void Run()
		{
			const auto com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
			watch_.Attach(new DefaultWatch(core_));
			Connect();
			DWORD wait = INFINITE;
			while (true) {
				WaitForSingleObject(core_->wake, wait);
				if (Closed()) {
					break;
				}
				LetGo();
				wait = Step();
			}
			LetGo();
			Disconnect();
			watch_.Reset();
			if (SUCCEEDED(com)) {
				CoUninitialize();
			}
		}

	private:
		bool Closed() const
		{
			std::scoped_lock l{ core_->lock };
			return core_->closed;
		}

		void Connect()
		{
			if (!devices_ && SUCCEEDED(core_->world.devices(devices_.ReleaseAndGetAddressOf())) && devices_) {
				(void)devices_->RegisterEndpointNotificationCallback(watch_.Get());
			}
		}

		void Disconnect()
		{
			if (devices_) {
				(void)devices_->UnregisterEndpointNotificationCallback(watch_.Get());
				devices_.Reset();
			}
		}

		// How long to wait for the next one.
		DWORD Step()
		{
			bool lost = false;
			bool follow = false;
			{
				std::scoped_lock l{ core_->lock };
				lost = !core_->device;
				follow = core_->followDefault;
			}
			if (!lost) {
				if (!follow) {
					core_->defaultChanged = false;
					return Retired() ? 1 : INFINITE;
				}
				if (core_->defaultChanged.exchange(false)) {
					moveAt_ = Clock::now() + core_->world.settle;
					moving_ = true;
				}
				if (!moving_) {
					return Retired() ? 1 : INFINITE;
				}
				if (const auto now = Clock::now(); now < moveAt_) {
					return static_cast<DWORD>(std::chrono::ceil<std::chrono::milliseconds>(moveAt_ - now).count());
				}
				moving_ = false;
				if (!Move(false)) {
					// the new default does not take the sound: the one that plays goes on, and Windows' next change is tried again
					return Retired() ? 1 : INFINITE;
				}
				return Retired() ? 1 : INFINITE;
			}
			moving_ = false;
			core_->defaultChanged = false;
			if (Move(true)) {
				return Retired() ? 1 : INFINITE;
			}
			return static_cast<DWORD>(core_->world.retry.count());
		}

		bool Retired() const
		{
			std::scoped_lock l{ core_->lock };
			return !core_->retired.empty();
		}

		void LetGo()
		{
			std::vector<Opened> gone;
			{
				std::scoped_lock l{ core_->lock };
				if (core_->taken != 0 && !core_->takenScratch && !core_->closed) {
					return;  // XAudio is writing into one of these: a moment later
				}
				gone.swap(core_->retired);
			}
			for (auto& one : gone) {
				(void)one.client->Stop();
			}
		}

		ComPtr<IMMDevice> Pick()
		{
			Connect();
			ComPtr<IMMDevice> found;
			if (!devices_) {
				return found;
			}
			if (!core_->followDefault && !core_->asked.empty()) {
				DWORD state = 0;
				if (SUCCEEDED(devices_->GetDevice(core_->asked.c_str(), found.GetAddressOf())) && SUCCEEDED(found->GetState(&state)) && state == DEVICE_STATE_ACTIVE) {
					return found;
				}
				found.Reset();
			}
			const auto result = devices_->GetDefaultAudioEndpoint(eRender, eConsole, found.ReleaseAndGetAddressOf());
			if (FAILED(result)) {
				found.Reset();
				if (result != HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) {
					Disconnect();  // the sound service restarted: the list of devices is of the old one
				}
			}
			return found;
		}

		bool Move(bool a_lost)
		{
			const auto device = Pick();
			if (!device) {
				return false;
			}
			Opened next;
			next.id = IdOf(device.Get());
			if (!a_lost) {
				std::scoped_lock l{ core_->lock };
				if (core_->device && core_->device.id == next.id) {
					return true;  // it plays there already
				}
			}
			const auto result = Open(device.Get(), next);
			if (FAILED(result)) {
				if (result != lastFailure_) {
					lastFailure_ = result;
					core_->Log(std::format("the next sound device can't be opened yet ({:08X})", static_cast<std::uint32_t>(result)));
				}
				return false;
			}
			lastFailure_ = S_OK;
			return HandOver(std::move(next));
		}

		HRESULT Open(IMMDevice* a_device, Opened& a_next)
		{
			auto result = a_device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(a_next.client.ReleaseAndGetAddressOf()));
			if (FAILED(result)) {
				return result;
			}
			// These were set once, before this thread was made. Windows converts XAudio's format to the new device's.
			const auto wave = reinterpret_cast<const WAVEFORMATEX*>(core_->format.data());
			const auto flags = core_->flags | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
			if (FAILED(result = a_next.client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, core_->duration, 0, wave, &core_->session)) ||
				FAILED(result = a_next.client->GetBufferSize(&a_next.size)) ||
				FAILED(result = a_next.client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(a_next.render.ReleaseAndGetAddressOf()))) ||
				FAILED(result = a_next.client->GetService(__uuidof(IAudioClock), reinterpret_cast<void**>(a_next.clock.ReleaseAndGetAddressOf()))) ||
				FAILED(result = a_next.clock->GetFrequency(&a_next.frequency))) {
				return result;
			}
			REFERENCE_TIME period = 0;
			if (FAILED(a_next.client->GetDevicePeriod(&period, nullptr)) || period <= 0) {
				period = 100'000;
			}
			a_next.period = (std::min)(a_next.size, static_cast<std::uint32_t>(period * core_->rate / 10'000'000));
			HANDLE event = nullptr;
			{
				std::scoped_lock l{ core_->lock };
				event = core_->event;
			}
			if (event && SUCCEEDED(result = a_next.client->SetEventHandle(event))) {
				a_next.heard = true;
			}
			return result;
		}

		bool HandOver(Opened a_next)
		{
			std::string text;
			while (true) {
				std::unique_lock l{ core_->lock };
				auto& core = *core_;
				if (core.closed) {
					return true;
				}
				if (core.taken != 0) {  // XAudio is filling a buffer of the one before
					l.unlock();
					Sleep(1);
					continue;
				}
				const bool lost = !core.device;
				if (!lost) {
					core.retired.push_back(std::move(core.device));
				}
				core.device = std::move(a_next);
				core.handed = true;
				core.playedBefore = core.written;  // what the one before had still queued is not played: a few hundredths of a second
				core.silenceFirst = 0;
				if (core.event && !core.device.heard) {  // XAudio named its event while this device was being opened
					core.device.heard = SUCCEEDED(core.device.client->SetEventHandle(core.event));
				}
				if (core.started) {
					// A little silence to start on, so the first real frames come in time.
					BYTE*      data = nullptr;
					const auto frames = core.device.period;
					auto       result = frames ? core.device.render->GetBuffer(frames, &data) : S_OK;
					if (SUCCEEDED(result) && frames) {
						result = core.device.render->ReleaseBuffer(frames, AUDCLNT_BUFFERFLAGS_SILENT);
						core.silenceFirst = SUCCEEDED(result) ? frames : 0;
					}
					result = core.device.client->Start();
					if (FAILED(result)) {  // gone again already
						if (lost) {
							--Count().quiet;  // Lose counts it once more
						}
						core.Lose(result);
						return false;
					}
				}
				if (lost) {
					--Count().quiet;
				}
				++Count().moved;
				text = lost ? std::format("the sound device went away ({:08X}); playing on another after {} ms", static_cast<std::uint32_t>(core.lostWhy), std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - core.lostSince).count()) :
				              std::string{ "Windows has a new default sound device; playing on it now" };
				break;
			}
			core_->Log(text);
			return true;
		}

		std::shared_ptr<Core>       core_;
		ComPtr<IMMDeviceEnumerator> devices_;
		ComPtr<DefaultWatch>        watch_;
		Clock::time_point           moveAt_{};
		bool                        moving_{ false };
		HRESULT                     lastFailure_{ S_OK };
	};

	// What XAudio plays through. One object for the client and its three services, as XAudio lets them go together.
	class Stream final : public IAudioClient, public IAudioRenderClient, public IAudioClock, public IAudioSessionControl
	{
	public:
		Stream(World a_world, ComPtr<IAudioClient> a_client, std::wstring a_id, bool a_isDefault) :
			core_(std::make_shared<Core>(std::move(a_world))), first_(std::move(a_client))
		{
			core_->device.id = a_id;
			core_->asked = std::move(a_id);
			core_->followDefault = a_isDefault;
			++Count().streams;
		}

		ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
		ULONG STDMETHODCALLTYPE Release() override
		{
			const auto left = --references_;
			if (left == 0) {
				Close();
				delete this;
			}
			return left;
		}
		HRESULT STDMETHODCALLTYPE QueryInterface(REFIID a_id, void** a_out) override
		{
			if (!a_out) {
				return E_POINTER;
			}
			if (a_id == __uuidof(IUnknown) || a_id == __uuidof(IAudioClient)) {
				*a_out = static_cast<IAudioClient*>(this);
			} else if (!Service(a_id, a_out)) {
				*a_out = nullptr;
				return E_NOINTERFACE;
			}
			AddRef();
			return S_OK;
		}

		// IAudioClient

		HRESULT STDMETHODCALLTYPE Initialize(AUDCLNT_SHAREMODE a_mode, DWORD a_flags, REFERENCE_TIME a_duration, REFERENCE_TIME a_period, const WAVEFORMATEX* a_format, LPCGUID a_session) override
		{
			if (kept_) {
				return AUDCLNT_E_ALREADY_INITIALIZED;
			}
			const auto result = first_->Initialize(a_mode, a_flags, a_duration, a_period, a_format, a_session);
			if (FAILED(result) || a_mode != AUDCLNT_SHAREMODE_SHARED || !a_format) {
				return result;  // a device held alone (never the game's) is played as it always was
			}
			Opened opened;
			opened.client = first_;
			if (FAILED(first_->GetBufferSize(&opened.size)) ||
				FAILED(first_->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(opened.render.GetAddressOf()))) ||
				FAILED(first_->GetService(__uuidof(IAudioClock), reinterpret_cast<void**>(opened.clock.GetAddressOf()))) ||
				FAILED(opened.clock->GetFrequency(&opened.frequency))) {
				return result;  // XAudio asks for the same next, and hears the answer itself
			}
			const auto bytes = reinterpret_cast<const std::byte*>(a_format);
			const auto size = sizeof(WAVEFORMATEX) + (a_format->wFormatTag == WAVE_FORMAT_PCM ? 0 : a_format->cbSize);
			{
				std::scoped_lock l{ core_->lock };
				auto&            core = *core_;
				opened.id = core.device.id;
				core.device = std::move(opened);
				core.format.assign(bytes, bytes + size);
				core.flags = a_flags;
				core.duration = a_duration;
				core.session = a_session ? *a_session : GUID_NULL;
				core.rate = a_format->nSamplesPerSec;
				core.frameBytes = a_format->nBlockAlign;
				core.capacity = core.device.size;
				core.timer = CreateThreadpoolTimer(&Tick, core_.get(), nullptr);
				kept_ = true;
			}
			first_.Reset();  // the stream's thread lets the device go when the sound moves on
			std::thread{ [core = core_] { Keeper{ core }.Run(); } }.detach();
			return result;
		}

		HRESULT STDMETHODCALLTYPE GetBufferSize(UINT32* a_frames) override
		{
			if (!kept_) {
				return first_->GetBufferSize(a_frames);
			}
			if (!a_frames) {
				return E_POINTER;
			}
			*a_frames = core_->capacity;
			return S_OK;
		}

		HRESULT STDMETHODCALLTYPE GetStreamLatency(REFERENCE_TIME* a_latency) override
		{
			return Ask([&](IAudioClient* a_client) { return a_client->GetStreamLatency(a_latency); });
		}

		HRESULT STDMETHODCALLTYPE GetCurrentPadding(UINT32* a_frames) override
		{
			if (!kept_) {
				return first_->GetCurrentPadding(a_frames);
			}
			if (!a_frames) {
				return E_POINTER;
			}
			std::scoped_lock l{ core_->lock };
			if (core_->device) {
				const auto result = core_->device.client->GetCurrentPadding(a_frames);
				if (!Gone(result)) {
					return result;
				}
				core_->Lose(result);
			}
			*a_frames = core_->QuietLeft();
			return S_OK;
		}

		HRESULT STDMETHODCALLTYPE IsFormatSupported(AUDCLNT_SHAREMODE a_mode, const WAVEFORMATEX* a_format, WAVEFORMATEX** a_closest) override
		{
			return Ask([&](IAudioClient* a_client) { return a_client->IsFormatSupported(a_mode, a_format, a_closest); });
		}
		HRESULT STDMETHODCALLTYPE GetMixFormat(WAVEFORMATEX** a_format) override
		{
			return Ask([&](IAudioClient* a_client) { return a_client->GetMixFormat(a_format); });
		}
		HRESULT STDMETHODCALLTYPE GetDevicePeriod(REFERENCE_TIME* a_usual, REFERENCE_TIME* a_least) override
		{
			return Ask([&](IAudioClient* a_client) { return a_client->GetDevicePeriod(a_usual, a_least); });
		}

		HRESULT STDMETHODCALLTYPE Start() override
		{
			return Pass([](IAudioClient* a_client) { return a_client->Start(); }, [](Core& a_core) {
				a_core.quiet.Run(true, a_core.rate, Clock::now());
				a_core.started = true;
			});
		}

		HRESULT STDMETHODCALLTYPE Stop() override
		{
			return Pass([](IAudioClient* a_client) { return a_client->Stop(); }, [](Core& a_core) {
				a_core.quiet.Run(false, a_core.rate, Clock::now());
				a_core.started = false;
			});
		}

		HRESULT STDMETHODCALLTYPE Reset() override
		{
			return Pass([](IAudioClient* a_client) { return a_client->Reset(); }, [](Core& a_core) {
				a_core.quiet.Clear(Clock::now());
				a_core.written = a_core.playedBefore = a_core.silenceFirst = a_core.lastPlayed = 0;
			});
		}

		HRESULT STDMETHODCALLTYPE SetEventHandle(HANDLE a_event) override
		{
			if (!kept_) {
				return first_->SetEventHandle(a_event);
			}
			std::scoped_lock l{ core_->lock };
			// Ours, so the next device can be given it whatever XAudio does with its own.
			if (core_->event || !DuplicateHandle(GetCurrentProcess(), a_event, GetCurrentProcess(), &core_->event, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
				return E_INVALIDARG;
			}
			if (core_->device) {
				const auto result = core_->device.client->SetEventHandle(core_->event);
				if (!Gone(result)) {
					core_->device.heard = SUCCEEDED(result);
					return result;
				}
				core_->Lose(result);
			}
			return S_OK;
		}

		HRESULT STDMETHODCALLTYPE GetService(REFIID a_id, void** a_service) override
		{
			if (kept_ && a_service && Service(a_id, a_service)) {
				AddRef();
				return S_OK;
			}
			return Ask([&](IAudioClient* a_client) { return a_client->GetService(a_id, a_service); });
		}

		// IAudioRenderClient

		HRESULT STDMETHODCALLTYPE GetBuffer(UINT32 a_frames, BYTE** a_data) override
		{
			if (!a_data) {
				return E_POINTER;
			}
			std::scoped_lock l{ core_->lock };
			auto&            core = *core_;
			if (core.taken != 0) {
				return AUDCLNT_E_OUT_OF_ORDER;
			}
			if (a_frames > core.capacity) {
				return AUDCLNT_E_BUFFER_TOO_LARGE;
			}
			if (core.device) {
				const auto result = core.device.render->GetBuffer(a_frames, a_data);
				if (SUCCEEDED(result)) {
					core.taken = a_frames;
					core.takenScratch = false;
					return result;
				}
				if (Gone(result)) {
					core.Lose(result);
				} else if (result != AUDCLNT_E_BUFFER_TOO_LARGE || !core.handed) {
					return result;
				}
				// else the device just taken over has less room than XAudio reckons: these frames are dropped
			}
			core.scratch.resize(static_cast<std::size_t>((std::max)(a_frames, 1u)) * core.frameBytes);
			*a_data = reinterpret_cast<BYTE*>(core.scratch.data());
			core.taken = a_frames;
			core.takenScratch = true;
			return S_OK;
		}

		HRESULT STDMETHODCALLTYPE ReleaseBuffer(UINT32 a_frames, DWORD a_flags) override
		{
			std::scoped_lock l{ core_->lock };
			auto&            core = *core_;
			if (a_frames > core.taken) {
				return core.taken == 0 ? AUDCLNT_E_OUT_OF_ORDER : AUDCLNT_E_INVALID_SIZE;
			}
			const bool scratch = std::exchange(core.takenScratch, false);
			core.taken = 0;
			if (core.device && !scratch) {
				const auto result = core.device.render->ReleaseBuffer(a_frames, a_flags);
				if (!Gone(result)) {
					core.written += SUCCEEDED(result) ? a_frames : 0;
					return result;
				}
				core.Lose(result);
			}
			if (!core.device) {
				core.quiet.Add(a_frames, core.rate, Clock::now());
			}
			core.written += a_frames;
			return S_OK;
		}

		// IAudioClock, counted in frames whichever device plays

		HRESULT STDMETHODCALLTYPE GetFrequency(UINT64* a_frequency) override
		{
			if (!a_frequency) {
				return E_POINTER;
			}
			*a_frequency = core_->rate;
			return S_OK;
		}

		HRESULT STDMETHODCALLTYPE GetPosition(UINT64* a_position, UINT64* a_time) override
		{
			if (!a_position) {
				return E_POINTER;
			}
			std::scoped_lock l{ core_->lock };
			*a_position = core_->Played();
			if (a_time) {
				LARGE_INTEGER now{}, second{};
				QueryPerformanceCounter(&now);
				QueryPerformanceFrequency(&second);
				*a_time = static_cast<UINT64>(now.QuadPart / second.QuadPart * 10'000'000 + now.QuadPart % second.QuadPart * 10'000'000 / second.QuadPart);
			}
			return S_OK;
		}

		HRESULT STDMETHODCALLTYPE GetCharacteristics(DWORD* a_characteristics) override
		{
			if (!a_characteristics) {
				return E_POINTER;
			}
			*a_characteristics = AUDIOCLOCK_CHARACTERISTIC_FIXED_FREQ;
			return S_OK;
		}

		// IAudioSessionControl. XAudio only registers its listener, whose one answer is the half of the deadlock described
		// above: it is told yes, and hears nothing.

		HRESULT STDMETHODCALLTYPE RegisterAudioSessionNotification(IAudioSessionEvents*) override { return S_OK; }
		HRESULT STDMETHODCALLTYPE UnregisterAudioSessionNotification(IAudioSessionEvents*) override { return S_OK; }
		HRESULT STDMETHODCALLTYPE GetState(AudioSessionState* a_state) override
		{
			if (!a_state) {
				return E_POINTER;
			}
			std::scoped_lock l{ core_->lock };
			*a_state = core_->started ? AudioSessionStateActive : AudioSessionStateInactive;
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE GetDisplayName(LPWSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE SetDisplayName(LPCWSTR, LPCGUID) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetIconPath(LPWSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE SetIconPath(LPCWSTR, LPCGUID) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetGroupingParam(GUID*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE SetGroupingParam(LPCGUID, LPCGUID) override { return E_NOTIMPL; }

	private:
		~Stream() = default;

		static void CALLBACK Tick(PTP_CALLBACK_INSTANCE, void* a_core, PTP_TIMER a_timer)
		{
			auto&            core = *static_cast<Core*>(a_core);
			std::scoped_lock l{ core.lock };
			if (core.device || core.closed) {
				SetThreadpoolTimer(a_timer, nullptr, 0, 0);
			} else if (core.started && core.event) {
				SetEvent(core.event);
			}
		}

		bool Service(REFIID a_id, void** a_out)
		{
			if (a_id == __uuidof(IAudioRenderClient)) {
				*a_out = static_cast<IAudioRenderClient*>(this);
			} else if (a_id == __uuidof(IAudioClock)) {
				*a_out = static_cast<IAudioClock*>(this);
			} else if (a_id == __uuidof(IAudioSessionControl)) {
				*a_out = static_cast<IAudioSessionControl*>(this);
			} else {
				return false;
			}
			return true;
		}

		// A question for the device XAudio opened, or the one that plays now.
		template <class Call>
		HRESULT Ask(Call a_call)
		{
			if (!kept_) {
				return a_call(first_.Get());
			}
			std::scoped_lock l{ core_->lock };
			return core_->device ? a_call(core_->device.client.Get()) : AUDCLNT_E_DEVICE_INVALIDATED;
		}

		// A call for the device, and what the stream notes once it went through (or there was no device to ask).
		template <class Call, class Done>
		HRESULT Pass(Call a_call, Done a_done)
		{
			if (!kept_) {
				return a_call(first_.Get());
			}
			std::scoped_lock l{ core_->lock };
			auto             result = S_OK;
			if (core_->device) {
				result = a_call(core_->device.client.Get());
				if (Gone(result)) {
					core_->Lose(result);
					result = S_OK;
				}
			}
			if (SUCCEEDED(result)) {
				a_done(*core_);
			}
			return result;
		}

		void Close()
		{
			std::vector<Opened> gone;
			PTP_TIMER           timer = nullptr;
			{
				std::scoped_lock l{ core_->lock };
				if (kept_ && !core_->device) {
					--Count().quiet;
				}
				core_->closed = true;
				gone.swap(core_->retired);
				gone.push_back(std::move(core_->device));
				core_->device = {};
				timer = std::exchange(core_->timer, nullptr);
			}
			if (timer) {
				SetThreadpoolTimer(timer, nullptr, 0, 0);
				WaitForThreadpoolTimerCallbacks(timer, TRUE);
				CloseThreadpoolTimer(timer);
			}
			core_->Wake();
		}

		std::atomic<ULONG>    references_{ 1 };
		std::shared_ptr<Core> core_;
		ComPtr<IAudioClient>  first_;  // the device XAudio opened, until Initialize gives it to the core
		bool                  kept_{ false };  // set once in Initialize, before XAudio has a service of ours
	};

	// A device as XAudio sees it: Windows' own, but that its sound client is ours.
	class Device final : public IMMDevice
	{
	public:
		Device(World a_world, ComPtr<IMMDevice> a_device, bool a_isDefault) :
			world_(std::move(a_world)), device_(std::move(a_device)), isDefault_(a_isDefault) {}

		ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
		ULONG STDMETHODCALLTYPE Release() override
		{
			const auto left = --references_;
			if (left == 0) {
				delete this;
			}
			return left;
		}
		HRESULT STDMETHODCALLTYPE QueryInterface(REFIID a_id, void** a_out) override
		{
			if (!a_out) {
				return E_POINTER;
			}
			if (a_id == __uuidof(IUnknown) || a_id == __uuidof(IMMDevice)) {
				*a_out = static_cast<IMMDevice*>(this);
				AddRef();
				return S_OK;
			}
			return device_->QueryInterface(a_id, a_out);
		}
		HRESULT STDMETHODCALLTYPE Activate(REFIID a_id, DWORD a_context, PROPVARIANT* a_params, void** a_out) override
		{
			const auto result = device_->Activate(a_id, a_context, a_params, a_out);
			if (SUCCEEDED(result) && a_id == __uuidof(IAudioClient)) {
				ComPtr<IAudioClient> client;
				client.Attach(static_cast<IAudioClient*>(*a_out));
				*a_out = static_cast<IAudioClient*>(new Stream(world_, std::move(client), IdOf(device_.Get()), isDefault_));
			}
			return result;
		}
		HRESULT STDMETHODCALLTYPE OpenPropertyStore(DWORD a_access, IPropertyStore** a_out) override { return device_->OpenPropertyStore(a_access, a_out); }
		HRESULT STDMETHODCALLTYPE GetId(LPWSTR* a_id) override { return device_->GetId(a_id); }
		HRESULT STDMETHODCALLTYPE GetState(DWORD* a_state) override { return device_->GetState(a_state); }

	private:
		~Device() = default;

		std::atomic<ULONG> references_{ 1 };
		World              world_;
		ComPtr<IMMDevice>  device_;
		bool               isDefault_;
	};

	// The PC's sound devices as XAudio sees them.
	class Devices final : public IMMDeviceEnumerator
	{
	public:
		Devices(World a_world, ComPtr<IMMDeviceEnumerator> a_devices) :
			world_(std::move(a_world)), devices_(std::move(a_devices)) {}

		ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
		ULONG STDMETHODCALLTYPE Release() override
		{
			const auto left = --references_;
			if (left == 0) {
				delete this;
			}
			return left;
		}
		HRESULT STDMETHODCALLTYPE QueryInterface(REFIID a_id, void** a_out) override
		{
			if (!a_out) {
				return E_POINTER;
			}
			if (a_id == __uuidof(IUnknown) || a_id == __uuidof(IMMDeviceEnumerator)) {
				*a_out = static_cast<IMMDeviceEnumerator*>(this);
				AddRef();
				return S_OK;
			}
			return devices_->QueryInterface(a_id, a_out);
		}
		HRESULT STDMETHODCALLTYPE EnumAudioEndpoints(EDataFlow a_flow, DWORD a_states, IMMDeviceCollection** a_out) override { return devices_->EnumAudioEndpoints(a_flow, a_states, a_out); }
		HRESULT STDMETHODCALLTYPE GetDefaultAudioEndpoint(EDataFlow a_flow, ERole a_role, IMMDevice** a_out) override
		{
			return Wrap(devices_->GetDefaultAudioEndpoint(a_flow, a_role, a_out), a_flow == eRender, a_out);
		}
		HRESULT STDMETHODCALLTYPE GetDevice(LPCWSTR a_id, IMMDevice** a_out) override
		{
			// XAudio 2.7 asks for the default device by its name too.
			ComPtr<IMMDevice> usual;
			const bool        isDefault = a_id && SUCCEEDED(devices_->GetDefaultAudioEndpoint(eRender, eConsole, usual.GetAddressOf())) && IdOf(usual.Get()) == a_id;
			return Wrap(devices_->GetDevice(a_id, a_out), isDefault, a_out);
		}
		HRESULT STDMETHODCALLTYPE RegisterEndpointNotificationCallback(IMMNotificationClient* a_client) override { return devices_->RegisterEndpointNotificationCallback(a_client); }
		HRESULT STDMETHODCALLTYPE UnregisterEndpointNotificationCallback(IMMNotificationClient* a_client) override { return devices_->UnregisterEndpointNotificationCallback(a_client); }

	private:
		~Devices() = default;

		HRESULT Wrap(HRESULT a_result, bool a_isDefault, IMMDevice** a_device)
		{
			if (SUCCEEDED(a_result) && a_device && *a_device) {
				ComPtr<IMMDevice> device;
				device.Attach(*a_device);
				*a_device = new Device(world_, std::move(device), a_isDefault);
			}
			return a_result;
		}

		std::atomic<ULONG>          references_{ 1 };
		World                       world_;
		ComPtr<IMMDeviceEnumerator> devices_;
	};
}
