#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>

// The keys the main thread wants to know of, read on a thread of our own. Windows is asked for one key at a time
// (GetAsyncKeyState), and each ask goes into its kernel: 0.04 ms on the PC this was found on (2026-12-31), under a lock the
// mouse and every other program share. Our hotkeys asked for some 27 a frame: 1 ms of every frame, up to 5 at times. The main
// thread now only looks at what was read last; a key is asked for as long as somebody wants it. Pure, so it is unit
// tested: a_read is GetAsyncKeyState's answer (0x8000 down now, 0x0001 went down since the last ask).
class KeyReader
{
public:
	using Clock = std::chrono::steady_clock;

	static constexpr auto WANTED_FOR = std::chrono::seconds(1);  // after the last look at a key
	static constexpr auto EVERY = std::chrono::milliseconds(10);
	static constexpr auto EVERY_BEHIND = std::chrono::milliseconds(50);  // the game's window is not in front: only what is held matters

	struct Key
	{
		bool down = false;
		bool pressed = false;  // it went down since the last Take, maybe up again already
	};

	// Main thread. Down now, as last read; the first look at a key (or one after WANTED_FOR) asks for it itself.
	template <class F>
	[[nodiscard]] bool Down(std::uint32_t a_vk, Clock::time_point a_now, F&& a_read)
	{
		if (a_vk == 0 || a_vk >= keys.size()) {
			return false;
		}
		wanted[a_vk].store(a_now.time_since_epoch().count(), std::memory_order_relaxed);
		const auto state = keys[a_vk].load(std::memory_order_acquire);
		return (state & READ) != 0 ? (state & DOWN) != 0 : (a_read(a_vk) & 0x8000) != 0;
	}

	// The same, and whether it was pressed since the last Take of it: both of one read, so a press is never seen in halves.
	template <class F>
	[[nodiscard]] Key Take(std::uint32_t a_vk, Clock::time_point a_now, F&& a_read)
	{
		if (a_vk == 0 || a_vk >= keys.size()) {
			return {};
		}
		wanted[a_vk].store(a_now.time_since_epoch().count(), std::memory_order_relaxed);
		const auto state = keys[a_vk].fetch_and(static_cast<std::uint8_t>(~PRESSED), std::memory_order_acq_rel);
		if ((state & READ) == 0) {
			return { (a_read(a_vk) & 0x8000) != 0, false };
		}
		return { (state & DOWN) != 0, (state & PRESSED) != 0 };
	}

	// The reading thread, every EVERY: each key that is wanted.
	template <class F>
	void Pass(Clock::time_point a_now, F&& a_read)
	{
		for (std::uint32_t vk = 1; vk < keys.size(); ++vk) {
			const auto at = wanted[vk].load(std::memory_order_relaxed);
			if (at == 0) {
				continue;
			}
			if (a_now - Clock::time_point{ Clock::duration{ at } } > WANTED_FOR) {
				wanted[vk].store(0, std::memory_order_relaxed);
				keys[vk].store(0, std::memory_order_release);
				continue;
			}
			const auto answer = a_read(vk);
			const bool down = (answer & 0x8000) != 0;
			auto       was = keys[vk].load(std::memory_order_relaxed);
			for (;;) {
				// The first read's "since" goes back to before anybody looked.
				const bool pressed = (was & READ) != 0 && ((answer & 0x0001) != 0 || (down && (was & DOWN) == 0));
				const auto now = static_cast<std::uint8_t>(READ | (down ? DOWN : 0) | (was & PRESSED) | (pressed ? PRESSED : 0));
				if (keys[vk].compare_exchange_weak(was, now, std::memory_order_acq_rel)) {
					break;
				}
			}
		}
	}

private:
	static constexpr std::uint8_t DOWN = 1;
	static constexpr std::uint8_t PRESSED = 2;
	static constexpr std::uint8_t READ = 4;

	std::array<std::atomic<std::uint8_t>, 256>        keys{};
	std::array<std::atomic<Clock::duration::rep>, 256> wanted{};  // when it was last looked at (0: not wanted)
};
