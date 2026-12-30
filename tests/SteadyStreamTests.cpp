// The game's sound when its device goes away (src/SteadyStream.h), on sound devices made up here: what XAudio 2.7 is told,
// and where the sound goes.

#include "Test.h"

#include "game/TutorialBoxes.h"
#include "game/VoiceRamp.h"

using namespace std::chrono_literals;

TEST("a friend's voice device that plays nothing for two seconds is given up")
{
	CHECK(!VoiceRamp::Stuck(0, 10s));  // nothing to play
	CHECK(!VoiceRamp::Stuck(5, 1900ms));
	CHECK(VoiceRamp::Stuck(5, 2s));
}

TEST("tutorial boxes: a plain box is made a notice, one that asks something is not")
{
	CHECK(TutorialBoxes::MakeNotice(TutorialBoxes::BOX, false));
	CHECK(TutorialBoxes::MakeNotice(3, false));
	CHECK(!TutorialBoxes::MakeNotice(TutorialBoxes::BOX, true));
	CHECK(!TutorialBoxes::MakeNotice(0, false));
	CHECK(!TutorialBoxes::MakeNotice(2, false));
}

#ifdef _WIN32

#	include "SteadyStream.h"

#	undef ERROR

namespace
{
	using namespace SteadySound;

	struct FakeWorld;

	// Every fake counts itself, so a test sees that all were let go.
	template <class... Interfaces>
	struct Fake : Interfaces...
	{
		explicit Fake(std::atomic<int>& a_alive) :
			alive(a_alive) { ++alive; }
		virtual ~Fake() { --alive; }
		ULONG STDMETHODCALLTYPE AddRef() override { return ++references; }
		ULONG STDMETHODCALLTYPE Release() override
		{
			const auto left = --references;
			if (left == 0) {
				delete this;
			}
			return left;
		}
		HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }

		std::atomic<int>&  alive;
		std::atomic<ULONG> references{ 1 };
	};

	// What the test sees of a client, after the client itself is gone too.
	struct Played
	{
		std::atomic<bool>          gone{ false };  // the device went away
		std::atomic<bool>          started{ false }, stopped{ false }, heard{ false };
		std::atomic<std::uint32_t> queued{ 0 }, written{ 0 }, silent{ 0 }, sessions{ 0 };
		std::atomic<std::uint64_t> position{ 0 };
		std::atomic<bool>          freed{ false };
		std::uint32_t              size{ 1056 };
		std::wstring               id;
		DWORD                      flags{ 0 };
	};

	struct FakeClient final : Fake<IAudioClient, IAudioRenderClient, IAudioClock>
	{
		FakeClient(std::atomic<int>& a_alive, std::shared_ptr<Played> a_played) :
			Fake(a_alive), played(std::move(a_played)) {}
		~FakeClient() override { played->freed = true; }

		HRESULT Answer() const { return played->gone ? AUDCLNT_E_DEVICE_INVALIDATED : S_OK; }

		HRESULT STDMETHODCALLTYPE Initialize(AUDCLNT_SHAREMODE, DWORD a_flags, REFERENCE_TIME, REFERENCE_TIME, const WAVEFORMATEX*, LPCGUID) override
		{
			played->flags = a_flags;
			return Answer();
		}
		HRESULT STDMETHODCALLTYPE GetBufferSize(UINT32* a_out) override
		{
			*a_out = played->size;
			return Answer();
		}
		HRESULT STDMETHODCALLTYPE GetStreamLatency(REFERENCE_TIME* a_out) override
		{
			*a_out = 0;
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE GetCurrentPadding(UINT32* a_out) override
		{
			*a_out = played->queued;
			return Answer();
		}
		HRESULT STDMETHODCALLTYPE IsFormatSupported(AUDCLNT_SHAREMODE, const WAVEFORMATEX*, WAVEFORMATEX**) override { return S_OK; }
		HRESULT STDMETHODCALLTYPE GetMixFormat(WAVEFORMATEX**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetDevicePeriod(REFERENCE_TIME* a_usual, REFERENCE_TIME*) override
		{
			*a_usual = 100'000;
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE Start() override
		{
			played->started = SUCCEEDED(Answer());
			return Answer();
		}
		HRESULT STDMETHODCALLTYPE Stop() override
		{
			played->stopped = true;
			return Answer();
		}
		HRESULT STDMETHODCALLTYPE Reset() override { return Answer(); }
		HRESULT STDMETHODCALLTYPE SetEventHandle(HANDLE) override
		{
			played->heard = true;
			return Answer();
		}
		HRESULT STDMETHODCALLTYPE GetService(REFIID a_id, void** a_out) override
		{
			if (a_id == __uuidof(IAudioRenderClient)) {
				*a_out = static_cast<IAudioRenderClient*>(this);
			} else if (a_id == __uuidof(IAudioClock)) {
				*a_out = static_cast<IAudioClock*>(this);
			} else {
				++played->sessions;
				return E_NOINTERFACE;
			}
			AddRef();
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE GetBuffer(UINT32 a_frames, BYTE** a_out) override
		{
			if (played->gone) {
				return AUDCLNT_E_DEVICE_INVALIDATED;
			}
			if (a_frames + played->queued > played->size) {
				return AUDCLNT_E_BUFFER_TOO_LARGE;
			}
			buffer.resize(static_cast<std::size_t>(a_frames) * 8);
			*a_out = buffer.data();
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE ReleaseBuffer(UINT32 a_frames, DWORD a_flags) override
		{
			if (played->gone) {
				return AUDCLNT_E_DEVICE_INVALIDATED;
			}
			played->queued += a_frames;
			((a_flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 ? played->silent : played->written) += a_frames;
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE GetFrequency(UINT64* a_out) override
		{
			*a_out = 48000 * 8;  // in bytes, as Windows counts
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE GetPosition(UINT64* a_out, UINT64*) override
		{
			*a_out = played->position * 8;
			return Answer();
		}
		HRESULT STDMETHODCALLTYPE GetCharacteristics(DWORD*) override { return S_OK; }

		std::shared_ptr<Played> played;
		std::vector<BYTE>       buffer;
	};

	struct FakeWorld
	{
		std::mutex                           lock;
		std::wstring                         usual{ L"speakers" };  // empty: the PC has no sound device
		std::vector<std::shared_ptr<Played>> clients;
		std::vector<IMMNotificationClient*>  watchers;
		std::uint32_t                        nextSize{ 1056 };
		std::vector<std::string>             lines;
		std::atomic<int>                     alive{ 0 };
		std::shared_ptr<int>                 held{ std::make_shared<int>(0) };  // one more for each World made and not let go

		World Make();

		// A stream's thread is its own and may start late, after a short test let the stream go: it still asks this world
		// for its devices then, so the world waits for the last one.
		~FakeWorld()
		{
			while (held.use_count() > 1) {
				Sleep(1);
			}
		}

		std::shared_ptr<Played> Client(std::size_t a_index)
		{
			std::scoped_lock l{ lock };
			return a_index < clients.size() ? clients[a_index] : nullptr;
		}

		void Change(std::wstring a_id)
		{
			std::vector<IMMNotificationClient*> tell;
			{
				std::scoped_lock l{ lock };
				usual = std::move(a_id);
				tell = watchers;
			}
			for (const auto one : tell) {  // Windows says it once for each role, and more than once
				one->OnDefaultDeviceChanged(eRender, eMultimedia, L"");
				one->OnDefaultDeviceChanged(eRender, eConsole, L"");
				one->OnDefaultDeviceChanged(eRender, eConsole, L"");
			}
		}
	};

	struct FakeDevice final : Fake<IMMDevice>
	{
		FakeDevice(FakeWorld& a_world, std::wstring a_id) :
			Fake(a_world.alive), world(a_world), id(std::move(a_id)) {}
		HRESULT STDMETHODCALLTYPE Activate(REFIID, DWORD, PROPVARIANT*, void** a_out) override
		{
			auto played = std::make_shared<Played>();
			played->id = id;
			std::scoped_lock l{ world.lock };
			played->size = world.nextSize;
			world.clients.push_back(played);
			*a_out = static_cast<IAudioClient*>(new FakeClient(world.alive, played));
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE OpenPropertyStore(DWORD, IPropertyStore**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetId(LPWSTR* a_out) override
		{
			const auto bytes = (id.size() + 1) * sizeof(wchar_t);
			*a_out = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
			std::memcpy(*a_out, id.c_str(), bytes);
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE GetState(DWORD* a_out) override
		{
			*a_out = DEVICE_STATE_ACTIVE;
			return S_OK;
		}

		FakeWorld&   world;
		std::wstring id;
	};

	struct FakeDevices final : Fake<IMMDeviceEnumerator>
	{
		explicit FakeDevices(FakeWorld& a_world) :
			Fake(a_world.alive), world(a_world) {}
		HRESULT STDMETHODCALLTYPE EnumAudioEndpoints(EDataFlow, DWORD, IMMDeviceCollection**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetDefaultAudioEndpoint(EDataFlow, ERole, IMMDevice** a_out) override
		{
			std::wstring id;
			{
				std::scoped_lock l{ world.lock };
				id = world.usual;
			}
			if (id.empty()) {
				return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
			}
			*a_out = new FakeDevice(world, id);
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE GetDevice(LPCWSTR a_id, IMMDevice** a_out) override
		{
			*a_out = new FakeDevice(world, a_id);
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE RegisterEndpointNotificationCallback(IMMNotificationClient* a_client) override
		{
			std::scoped_lock l{ world.lock };
			a_client->AddRef();
			world.watchers.push_back(a_client);
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE UnregisterEndpointNotificationCallback(IMMNotificationClient* a_client) override
		{
			std::scoped_lock l{ world.lock };
			if (std::erase(world.watchers, a_client) != 0) {
				a_client->Release();
			}
			return S_OK;
		}

		FakeWorld& world;
	};

	World FakeWorld::Make()
	{
		return {
			.devices = [this, held = held](IMMDeviceEnumerator** a_out) {
				*a_out = new FakeDevices(*this);
				return S_OK; },
			.log = [this](const std::string& a_line) {
				std::scoped_lock l{ lock };
				lines.push_back(a_line); },
			.retry = 10ms,
			.settle = 30ms,
		};
	}

	template <class Test>
	bool Soon(Test a_test)
	{
		for (const auto until = std::chrono::steady_clock::now() + 5s; std::chrono::steady_clock::now() < until; Sleep(1)) {
			if (a_test()) {
				return true;
			}
		}
		return false;
	}

	// XAudio's side: what CEngineRendererConnection::Initialize asks for, in its order.
	struct Mixer
	{
		ComPtr<IAudioClient>         client;
		ComPtr<IAudioRenderClient>   render;
		ComPtr<IAudioClock>          clock;
		ComPtr<IAudioSessionControl> session;
		HANDLE                       event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		HRESULT                      result = E_FAIL;

		explicit Mixer(FakeWorld& a_world, AUDCLNT_SHAREMODE a_mode = AUDCLNT_SHAREMODE_SHARED, const wchar_t* a_id = L"speakers")
		{
			ComPtr<IMMDeviceEnumerator> own;
			own.Attach(new FakeDevices(a_world));
			ComPtr<IMMDeviceEnumerator> devices;
			devices.Attach(new Devices(a_world.Make(), own));
			ComPtr<IMMDevice> device;
			WAVEFORMATEX      format{ WAVE_FORMAT_IEEE_FLOAT, 2, 48000, 48000 * 8, 8, 32, 0 };
			if (FAILED(result = devices->GetDevice(a_id, device.GetAddressOf())) ||
				FAILED(result = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.GetAddressOf()))) ||
				FAILED(result = client->Initialize(a_mode, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 200'000, 0, &format, nullptr)) ||
				FAILED(result = client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(render.GetAddressOf()))) ||
				FAILED(result = client->GetService(__uuidof(IAudioClock), reinterpret_cast<void**>(clock.GetAddressOf()))) ||
				FAILED(result = client->GetService(__uuidof(IAudioSessionControl), reinterpret_cast<void**>(session.GetAddressOf()))) ||
				FAILED(result = session->RegisterAudioSessionNotification(nullptr))) {
				return;
			}
			result = client->SetEventHandle(event);
		}
		~Mixer()
		{
			session.Reset();
			clock.Reset();
			render.Reset();
			client.Reset();
			CloseHandle(event);
		}

		HRESULT Write(UINT32 a_frames)
		{
			BYTE*      data = nullptr;
			const auto got = render->GetBuffer(a_frames, &data);
			if (FAILED(got)) {
				return got;
			}
			std::memset(data, 1, static_cast<std::size_t>(a_frames) * 8);
			return render->ReleaseBuffer(a_frames, 0);
		}
		UINT32 Padding()
		{
			UINT32 frames = 12345678;
			return SUCCEEDED(client->GetCurrentPadding(&frames)) ? frames : 12345678;
		}
		UINT64 Position()
		{
			UINT64 frames = 0;
			clock->GetPosition(&frames, nullptr);
			return frames;
		}
	};
}

TEST("sound without a device: the frames queued run out at a device's pace")
{
	const auto t = SteadySound::Clock::now();
	QuietQueue queue;
	queue.Clear(t);
	queue.Add(960, 48000, t);
	CHECK(queue.Left(48000, t + 1s) == 960);  // not started: nothing plays
	queue.Run(true, 48000, t + 1s);
	CHECK(queue.Left(48000, t + 1s) == 960);
	CHECK(queue.Left(48000, t + 1010ms) == 480);
	queue.Add(480, 48000, t + 1010ms);
	CHECK(queue.Left(48000, t + 1015ms) == 720);
	CHECK(queue.Left(48000, t + 5s) == 0);
	queue.Run(false, 48000, t + 1015ms);
	CHECK(queue.Left(48000, t + 5s) == 720);
}

TEST("sound: only answers that mean the device is gone count as that")
{
	CHECK(Gone(AUDCLNT_E_DEVICE_INVALIDATED));
	CHECK(Gone(AUDCLNT_E_SERVICE_NOT_RUNNING));
	CHECK(!Gone(S_OK));
	CHECK(!Gone(AUDCLNT_E_BUFFER_TOO_LARGE));
	CHECK(!Gone(AUDCLNT_E_NOT_STOPPED));
}

TEST("sound: with its device there, XAudio's calls go to it, but for the session listener")
{
	FakeWorld world;
	{
		Mixer mixer{ world };
		REQUIRE(mixer.result == S_OK);
		const auto first = world.Client(0);
		REQUIRE(first != nullptr);
		CHECK(first->sessions == 0);  // the listener that starts the deadlock is not registered with Windows
		CHECK(first->flags == AUDCLNT_STREAMFLAGS_EVENTCALLBACK);
		CHECK(mixer.Write(480) == S_OK);
		CHECK(mixer.client->Start() == S_OK);
		CHECK(first->started && first->heard);
		CHECK(first->written == 480);
		CHECK(mixer.Padding() == 480);
		first->position = 100;
		CHECK(mixer.Position() == 100);
		CHECK(mixer.Write(960) == AUDCLNT_E_BUFFER_TOO_LARGE);  // as Windows said it
		CHECK(mixer.Write(0) == S_OK);
		CHECK(world.Client(1) == nullptr);
	}
	CHECK(Soon([&] { return world.alive == 0 && world.watchers.empty(); }));
}

TEST("sound: a device that goes away is not XAudio's business, and the sound moves to the next one")
{
	FakeWorld world;
	{
		Mixer mixer{ world };
		REQUIRE(mixer.result == S_OK);
		const auto first = world.Client(0);
		mixer.Write(480);
		mixer.client->Start();
		first->position = 480;
		{
			std::scoped_lock l{ world.lock };
			world.usual.clear();  // nothing to play on for now
		}
		first->gone = true;
		CHECK(mixer.Padding() == 0);
		CHECK(mixer.Write(480) == S_OK);
		CHECK(mixer.Write(480) == S_OK);
		CHECK(Soon([&] { return mixer.Padding() == 0; }));  // taken at a device's pace
		CHECK(WaitForSingleObject(mixer.event, 1000) == WAIT_OBJECT_0);  // XAudio is woken to mix on
		CHECK(WaitForSingleObject(mixer.event, 1000) == WAIT_OBJECT_0);
		CHECK(mixer.Position() == 1440);
		CHECK(Soon([&] { return first->freed.load(); }));
		Sleep(40);
		CHECK(world.Client(1) == nullptr);

		{
			std::scoped_lock l{ world.lock };
			world.usual = L"headset";
		}
		REQUIRE(Soon([&] { const auto next = world.Client(1); return next && next->started; }));
		const auto next = world.Client(1);
		CHECK(next->id == L"headset");
		CHECK(next->heard);
		CHECK(next->silent == 480);
		CHECK((next->flags & AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM) != 0);  // its own format may be another
		CHECK((next->flags & AUDCLNT_STREAMFLAGS_EVENTCALLBACK) != 0);
		CHECK(mixer.Write(480) == S_OK);
		CHECK(next->written == 480);
		next->position = 480 + 200;  // our silence, then 200 frames of the game's
		CHECK(mixer.Position() == 1640);
		CHECK(mixer.client->Stop() == S_OK);
		CHECK(next->stopped);
	}
	CHECK(Soon([&] { return world.alive == 0; }));
	CHECK(Count().quiet == 0);
}

TEST("sound: a buffer XAudio is filling stays there when the device goes away under it")
{
	FakeWorld world;
	{
		Mixer mixer{ world };
		REQUIRE(mixer.result == S_OK);
		mixer.client->Start();
		const auto first = world.Client(0);
		BYTE*      data = nullptr;
		REQUIRE(mixer.render->GetBuffer(480, &data) == S_OK);
		first->gone = true;
		CHECK(mixer.Padding() == 0);  // another thread asks, and the loss is noticed
		Sleep(50);
		CHECK(!first->freed);
		std::memset(data, 1, 480 * 8);
		CHECK(mixer.render->ReleaseBuffer(480, 0) == S_OK);
		CHECK(Soon([&] { return first->freed.load(); }));
		CHECK(Soon([&] { const auto next = world.Client(1); return next && next->started; }));
	}
	CHECK(Soon([&] { return world.alive == 0; }));
}

TEST("sound: it follows a new default device, once, and only a really new one")
{
	FakeWorld world;
	{
		Mixer mixer{ world };
		REQUIRE(mixer.result == S_OK);
		mixer.client->Start();
		REQUIRE(Soon([&] { std::scoped_lock l{ world.lock }; return !world.watchers.empty(); }));
		world.Change(L"speakers");  // Windows says so about the one it had, too
		Sleep(80);
		CHECK(world.Client(1) == nullptr);
		world.Change(L"headset");
		REQUIRE(Soon([&] { const auto next = world.Client(1); return next && next->started; }));
		CHECK(world.Client(1)->id == L"headset");
		CHECK(Soon([&] { return world.Client(0)->stopped && world.Client(0)->freed; }));
		Sleep(80);
		CHECK(world.Client(2) == nullptr);
		world.nextSize = 480;
		world.Change(L"tiny");
		REQUIRE(Soon([&] { const auto next = world.Client(2); return next && next->started; }));
		CHECK(mixer.Write(480) == S_OK);  // no room next to the silence: dropped, and XAudio hears of no error
		CHECK(world.Client(2)->written == 0);
	}
	CHECK(Soon([&] { return world.alive == 0; }));
	CHECK(Count().quiet == 0);
}

TEST("sound: a device asked for by name is kept to while it is there")
{
	FakeWorld world;
	{
		Mixer mixer{ world, AUDCLNT_SHAREMODE_SHARED, L"hall" };
		REQUIRE(mixer.result == S_OK);
		mixer.client->Start();
		REQUIRE(Soon([&] { std::scoped_lock l{ world.lock }; return !world.watchers.empty(); }));
		world.Change(L"headset");
		Sleep(80);
		CHECK(world.Client(1) == nullptr);
		world.Client(0)->gone = true;
		mixer.Padding();
		REQUIRE(Soon([&] { const auto next = world.Client(1); return next && next->started; }));
		CHECK(world.Client(1)->id == L"hall");  // it is back
	}
	CHECK(Soon([&] { return world.alive == 0; }));
}

TEST("sound: a device held alone is left as it was, errors and all")
{
	FakeWorld world;
	{
		Mixer mixer{ world, AUDCLNT_SHAREMODE_EXCLUSIVE };
		CHECK(mixer.result == E_NOINTERFACE);  // the made-up device has no session: its own answer came through
		CHECK(world.Client(0)->sessions == 1);
		world.Client(0)->gone = true;
		UINT32 frames = 0;
		CHECK(mixer.client->GetCurrentPadding(&frames) == AUDCLNT_E_DEVICE_INVALIDATED);
	}
	CHECK(Soon([&] { return world.alive == 0; }));
}

#endif
