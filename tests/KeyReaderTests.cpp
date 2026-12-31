// The hotkeys' reads on a thread of their own (src/game/KeyReader.h).

#include "Test.h"

#include "game/KeyReader.h"

using namespace std::chrono_literals;

namespace
{
	KeyReader::Clock::time_point T(int a_ms) { return KeyReader::Clock::time_point{} + 1h + std::chrono::milliseconds(a_ms); }

	struct Keyboard
	{
		int answer = 0;
		int asks = 0;
		int operator()(std::uint32_t) { return ++asks, answer; }
	};
}

TEST("key reader: only the first look at a key asks Windows on the main thread")
{
	KeyReader reader;
	Keyboard  main, thread;
	reader.Pass(T(0), thread);
	CHECK(thread.asks == 0);  // nobody wants any
	main.answer = 0x8000;
	CHECK(reader.Down(0x70, T(0), main));
	CHECK(main.asks == 1);
	thread.answer = 0x8000;
	reader.Pass(T(10), thread);
	CHECK(thread.asks == 1);
	for (int i = 0; i < 60; ++i) {
		CHECK(reader.Down(0x70, T(20 + i), main));
	}
	CHECK(main.asks == 1);
	CHECK(!reader.Down(0, T(20), main));
	CHECK(!reader.Down(256, T(20), main));
	CHECK(main.asks == 1);
}

TEST("key reader: a tap between two frames is told once, with the key's state of the same read")
{
	KeyReader reader;
	Keyboard  main, thread;
	CHECK(!reader.Take('B', T(0), main).pressed);
	thread.answer = 0x0001;  // pressed at some time before anybody looked
	reader.Pass(T(5), thread);
	CHECK(!reader.Take('B', T(6), main).pressed);
	reader.Pass(T(10), thread);  // down and up again since
	thread.answer = 0;
	reader.Pass(T(20), thread);
	auto key = reader.Take('B', T(25), main);
	CHECK(key.pressed);
	CHECK(!key.down);
	CHECK(!reader.Take('B', T(30), main).pressed);
	// Held: one press, down until let go.
	thread.answer = 0x8000;
	reader.Pass(T(40), thread);
	key = reader.Take('B', T(41), main);
	CHECK(key.pressed);
	CHECK(key.down);
	reader.Pass(T(50), thread);
	key = reader.Take('B', T(51), main);
	CHECK(!key.pressed);
	CHECK(key.down);
	thread.answer = 0;
	reader.Pass(T(60), thread);
	CHECK(!reader.Take('B', T(61), main).down);
}

TEST("key reader: a key nobody looks at any more is asked for no longer, and what was read of it is forgotten")
{
	KeyReader reader;
	Keyboard  main, thread;
	CHECK(!reader.Down('W', T(0), main));
	thread.answer = 0x8000;
	reader.Pass(T(10), thread);
	reader.Pass(T(900), thread);
	CHECK(thread.asks == 2);
	reader.Pass(T(1100), thread);
	reader.Pass(T(1200), thread);
	CHECK(thread.asks == 2);
	CHECK(!reader.Down('W', T(5000), main));  // asked for anew: up by now
	CHECK(main.asks == 2);
}
