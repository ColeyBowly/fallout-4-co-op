#include "game/VoiceOutput.h"

#include "game/VoiceRamp.h"
#include "game/VoiceSteps.h"

#include <Windows.h>
#include <mmsystem.h>

#include <array>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

namespace VoiceOutput
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		using namespace std::chrono_literals;
		using VoiceSound::BLOCK;

		// 10 ms each, with the device: what a turn of the head waits behind. With 5, Windows' own thread behind waveOut gave the
		// blocks back late in the game, four at once, and the output ran dry some 15 to 30 times a second (never in a program of its own).
		constexpr std::size_t BLOCKS = 8;
		constexpr auto        CLOSE_AFTER = 30s;  // with nobody talking
		constexpr auto        REOPEN_AFTER = 5s;  // after a device could not be opened

		static_assert(sizeof(wchar_t) == sizeof(char16_t));
		std::string NameOf(const WAVEOUTCAPSW& a_caps)
		{
			const auto name = reinterpret_cast<const char16_t*>(a_caps.szPname);
			return VoiceSteps::Utf8(std::u16string_view{ name, std::char_traits<char16_t>::length(name) });
		}

		// The device of that name, or the system's default if it isn't there (unplugged, say).
		UINT DeviceOf(const std::string& a_name)
		{
			const auto count = a_name.empty() ? 0 : waveOutGetNumDevs();
			for (UINT i = 0; i < count; ++i) {
				WAVEOUTCAPSW caps{};
				if (waveOutGetDevCapsW(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR && NameOf(caps) == a_name) {
					return i;
				}
			}
			return WAVE_MAPPER;
		}

		// What the game's thread and ours share.
		struct Shared
		{
			std::mutex                                 lock;
			std::map<std::uint32_t, VoiceSound::Talker> talkers;
			std::vector<std::uint32_t>                 leaving;  // gone: forgotten once they have faded out
			std::string                                device;
			bool                                       reopen = false;
			bool                                       close = false;
			bool                                       running = false;  // the thread was started
			Counts                                     counts;
			VoiceSound::Talker::Counts                 before;  // of talkers forgotten since
			HANDLE                                     wake = nullptr;
		};

		// Never freed: the thread runs until the process ends, and a static's destructor would take this from under it.
		Shared& Get()
		{
			static auto& shared = *new Shared;
			return shared;
		}

		void Count(VoiceSound::Talker::Counts& a_sum, const VoiceSound::Talker::Counts& a_more)
		{
			a_sum.starts += a_more.starts;
			a_sum.underruns += a_more.underruns;
			a_sum.skipped += a_more.skipped;
		}

		// The device, used by our thread alone.
		class Device
		{
		public:
			bool Open(const std::string& a_name, HANDLE a_wake)
			{
				WAVEFORMATEX format{};
				format.wFormatTag = WAVE_FORMAT_PCM;
				format.nChannels = 2;
				format.nSamplesPerSec = VoiceSound::SAMPLE_RATE;
				format.wBitsPerSample = 16;
				format.nBlockAlign = 4;
				format.nAvgBytesPerSec = VoiceSound::SAMPLE_RATE * 4;
				if (waveOutOpen(&device, DeviceOf(a_name), &format, reinterpret_cast<DWORD_PTR>(a_wake), 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
					device = nullptr;
					return false;
				}
				for (auto& block : blocks) {
					block.header = {};
					block.header.lpData = reinterpret_cast<LPSTR>(block.samples.data());
					block.header.dwBufferLength = static_cast<DWORD>(sizeof(block.samples));
					block.queued = false;
					if (waveOutPrepareHeader(device, &block.header, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
						Close();
						return false;
					}
				}
				lastPlayed = Clock::now();
				return true;
			}

			void Close()
			{
				if (!device) {
					return;
				}
				waveOutReset(device);
				for (auto& block : blocks) {
					waveOutUnprepareHeader(device, &block.header, sizeof(WAVEHDR));
				}
				waveOutClose(device);
				device = nullptr;
			}

			[[nodiscard]] bool IsOpen() const { return device != nullptr; }

			// Takes back what has been played; how many blocks are still with the device.
			std::size_t Queued(Clock::time_point a_now)
			{
				std::size_t queued = 0;
				for (auto& block : blocks) {
					if (block.queued && (block.header.dwFlags & WHDR_DONE) != 0) {
						block.queued = false;
						lastPlayed = a_now;
					}
					queued += block.queued;
				}
				if (queued == 0) {
					lastPlayed = a_now;
				}
				return queued;
			}

			[[nodiscard]] bool Stuck(std::size_t a_queued, Clock::time_point a_now) const { return VoiceRamp::Stuck(a_queued, a_now - lastPlayed); }

			// The next free block's samples, to fill and Write.
			std::span<std::int16_t, BLOCK * 2> Free()
			{
				next = 0;
				while (next + 1 < BLOCKS && blocks[next].queued) {
					++next;
				}
				return blocks[next].samples;
			}

			bool Write()
			{
				blocks[next].queued = waveOutWrite(device, &blocks[next].header, sizeof(WAVEHDR)) == MMSYSERR_NOERROR;
				return blocks[next].queued;
			}

		private:
			struct Block
			{
				WAVEHDR                             header{};
				std::array<std::int16_t, BLOCK * 2> samples{};
				bool                                queued = false;
			};

			HWAVEOUT                  device = nullptr;
			std::array<Block, BLOCKS> blocks;
			std::size_t               next = 0;
			Clock::time_point         lastPlayed{};
		};

		// The next 10 ms of everyone talking. False: nobody is.
		bool Mix(Shared& a_shared, std::span<std::int16_t, BLOCK * 2> a_out)
		{
			std::array<float, BLOCK * 2> mix{};
			bool                         any = false;
			{
				std::scoped_lock l{ a_shared.lock };
				for (auto& [id, talker] : a_shared.talkers) {
					if (talker.Active()) {
						any = true;
						talker.Render(mix);
					}
				}
				std::erase_if(a_shared.leaving, [&](std::uint32_t a_id) {
					const auto it = a_shared.talkers.find(a_id);
					if (it != a_shared.talkers.end() && it->second.Active()) {
						return false;
					}
					if (it != a_shared.talkers.end()) {
						Count(a_shared.before, it->second.Count());
						a_shared.talkers.erase(it);
					}
					return true;
				});
			}
			std::ranges::transform(mix, a_out.begin(), VoiceSound::ToSample);
			return any;
		}

		void Run()
		{
			SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);  // it does little, and must not do it late
			auto&             shared = Get();
			auto&             device = *new Device;  // never freed either
			auto              lastTalk = Clock::now();
			Clock::time_point nextTry{};
			bool              talking = false;  // the last block went out with somebody in it
			Clock::time_point lasts{};          // when the device has played what it was given
			DWORD             wait = INFINITE;
			for (;;) {
				WaitForSingleObject(shared.wake, wait);
				const auto  now = Clock::now();
				std::string name;
				bool        any = false;
				bool        shut = false;
				{
					std::scoped_lock l{ shared.lock };
					any = std::ranges::any_of(shared.talkers, [](const auto& a_entry) { return a_entry.second.Active(); });
					const bool reopen = std::exchange(shared.reopen, false);
					const bool close = std::exchange(shared.close, false);
					shut = reopen || (close && !any);
					name = shared.device;
				}
				Counts more;  // since the last turn
				if (device.IsOpen() && (shut || (!any && now - lastTalk >= CLOSE_AFTER))) {
					device.Close();
				}
				auto queued = device.IsOpen() ? device.Queued(now) : 0;
				if (device.IsOpen() && device.Stuck(queued, now)) {
					device.Close();
					queued = 0;
					++more.stuck;
				}
				if (any && !device.IsOpen() && now >= nextTry) {
					if (device.Open(name, shared.wake)) {
						++more.opened;
					} else {
						nextTry = now + REOPEN_AFTER;
						++more.failed;
					}
					talking = false;
				}
				if (!device.IsOpen()) {
					talking = false;
				} else if (any) {
					lastTalk = now;
					const bool wasTalking = talking;
					talking = true;
					bool first = !wasTalking;
					while (talking && queued < BLOCKS) {
						talking = Mix(shared, device.Free());
						const auto at = Clock::now();
						if (talking && at > lasts) {
							if (!std::exchange(first, false)) {
								++more.starved;
								more.starvedMs += static_cast<std::uint32_t>((at - lasts) / 1ms);
							}
							lasts = at;
						}
						lasts += 10ms;
						if (talking && !device.Write()) {
							device.Close();  // it is gone; another is opened in a moment
							talking = false;
						} else if (talking) {
							++queued;
							++more.blocks;
						}
					}
				} else {
					talking = false;
				}
				{
					std::scoped_lock l{ shared.lock };
					shared.counts.blocks += more.blocks;
					shared.counts.starved += more.starved;
					shared.counts.starvedMs += more.starvedMs;
					shared.counts.opened += more.opened;
					shared.counts.failed += more.failed;
					shared.counts.stuck += more.stuck;
					shared.counts.open = device.IsOpen();
					if (any && !device.IsOpen()) {
						// Nowhere to play them now, and what waits would only come late.
						for (auto& [id, talker] : shared.talkers) {
							Count(shared.before, talker.Count());
							talker = {};
						}
					}
				}
				wait = talking ? 20 : device.IsOpen() ? 1000 : INFINITE;
			}
		}

		void Wake(Shared& a_shared)
		{
			if (a_shared.wake) {
				SetEvent(a_shared.wake);
			}
		}
	}

	void Push(std::uint32_t a_id, std::span<const std::int16_t> a_samples)
	{
		auto& shared = Get();
		{
			std::scoped_lock l{ shared.lock };
			std::erase(shared.leaving, a_id);
			shared.talkers[a_id].Push(a_samples);
			if (!shared.running) {
				shared.wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
				if (!shared.wake) {
					shared.talkers.clear();
					return;
				}
				shared.running = true;
				std::thread{ Run }.detach();
			}
		}
		Wake(shared);
	}

	void SetPlace(std::uint32_t a_id, const VoiceSound::Place& a_place)
	{
		auto&            shared = Get();
		std::scoped_lock l{ shared.lock };
		shared.talkers[a_id].SetPlace(a_place);
	}

	void Drop(std::uint32_t a_id)
	{
		auto&            shared = Get();
		std::scoped_lock l{ shared.lock };
		if (const auto it = shared.talkers.find(a_id); it != shared.talkers.end()) {
			it->second.Stop();
			if (!std::ranges::contains(shared.leaving, a_id)) {
				shared.leaving.push_back(a_id);
			}
			Wake(shared);
		}
	}

	void Close()
	{
		auto&            shared = Get();
		std::scoped_lock l{ shared.lock };
		for (const auto& [id, talker] : shared.talkers) {
			Count(shared.before, talker.Count());
		}
		shared.talkers.clear();
		shared.leaving.clear();
		shared.close = shared.running;
		Wake(shared);
	}

	void SetDevice(const std::string& a_name)
	{
		auto&            shared = Get();
		std::scoped_lock l{ shared.lock };
		if (shared.device != a_name) {
			shared.device = a_name;
			shared.reopen = shared.running;
			Wake(shared);
		}
	}

	std::vector<std::string> Names()
	{
		std::vector<std::string> names;
		const auto               count = waveOutGetNumDevs();
		for (UINT i = 0; i < count; ++i) {
			WAVEOUTCAPSW caps{};
			if (waveOutGetDevCapsW(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
				names.push_back(NameOf(caps));
			}
		}
		return names;
	}

	bool Playing()
	{
		auto&            shared = Get();
		std::scoped_lock l{ shared.lock };
		return std::ranges::any_of(shared.talkers, [](const auto& a_entry) { return a_entry.second.Active(); });
	}

	Counts Count()
	{
		auto&            shared = Get();
		std::scoped_lock l{ shared.lock };
		auto             sum = shared.before;
		std::size_t      waiting = 0;
		for (const auto& [id, talker] : shared.talkers) {
			Count(sum, talker.Count());
			waiting = (std::max)(waiting, talker.Waiting());
		}
		auto counts = shared.counts;
		counts.waitingMs = static_cast<std::uint32_t>(waiting * 1000 / VoiceSound::SAMPLE_RATE);
		counts.starts = sum.starts;
		counts.underruns = sum.underruns;
		counts.skipped = sum.skipped;
		return counts;
	}

	std::vector<Heard> Levels()
	{
		auto&              shared = Get();
		std::scoped_lock   l{ shared.lock };
		std::vector<Heard> levels;
		for (const auto& [id, talker] : shared.talkers) {
			const auto ears = talker.Level();
			levels.push_back({ id, ears.left, ears.right });
		}
		return levels;
	}
}
