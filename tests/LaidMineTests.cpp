// The mines a friend has laid are seen in every game (LaidMineRules.h), and what tells of them (kLaidMines).

#include "ServerFixture.h"
#include "Test.h"

#include "game/LaidMineRules.h"

#include <limits>

using namespace std::chrono_literals;

namespace
{
	const LaidMineRules::Clock::time_point T0{ 1000s };

	Protocol::LaidMine Mine(float a_x) { return { .base = 0x000E56C3, .worldspace = 0x3C, .position = { a_x, 0.0f, 10.0f }, .rotation = { 0.0f, 0.0f, 1.0f } }; }
}

TEST("laid mines: told once it lies still, again for a joiner, and that it is gone at once")
{
	LaidMineRules::Teller teller;
	CHECK(!teller.Take({}, T0));                         // none: nothing to say
	CHECK(!teller.Take({ { 7, Mine(0.0f) } }, T0));      // just thrown: a grenade perhaps
	CHECK(!teller.Take({ { 7, Mine(50.0f) } }, T0 + 2s));  // still rolling
	CHECK(!teller.Take({ { 7, Mine(50.5f) } }, T0 + 5s));
	const auto told = teller.Take({ { 7, Mine(50.5f) } }, T0 + 6s);
	REQUIRE(told.has_value());
	REQUIRE(told->mines.size() == 1);
	CHECK(told->mines[0].position[0] == 50.0f);
	CHECK(!teller.Take({ { 7, Mine(50.5f) } }, T0 + 7s));
	CHECK(teller.Take({ { 7, Mine(50.5f) } }, T0 + 17s).has_value());  // whoever joined meanwhile
	const auto gone = teller.Take({}, T0 + 18s);
	REQUIRE(gone.has_value());
	CHECK(gone->mines.empty());
	CHECK(!teller.Take({}, T0 + 60s));
}

TEST("laid mines: the newest when there are too many, and none a message can't carry")
{
	LaidMineRules::Teller           teller;
	std::vector<LaidMineRules::Seen> seen;
	for (std::uint32_t i = 0; i < Protocol::MAX_LAID_MINES + 4; ++i) {
		seen.push_back({ i + 1, Mine(100.0f * i) });
		CHECK(!teller.Take(seen, T0 + std::chrono::milliseconds(i)));
	}
	auto broken = Mine(5.0f);
	broken.base = 0xFF000801;  // made at run time: no other game has it
	seen.push_back({ 99, broken });
	const auto told = teller.Take(seen, T0 + 10s);
	REQUIRE(told.has_value());
	REQUIRE(told->mines.size() == Protocol::MAX_LAID_MINES);
	CHECK(told->mines[0].position[0] == 100.0f * (Protocol::MAX_LAID_MINES + 3));
}

TEST("laid mines: shown while their player says so, and never as the piece they hold")
{
	LaidMineRules::Shown shown;
	shown.Hear({ 2, { Mine(0.0f), Mine(9.0f) } }, T0);
	const auto now = shown.Now(T0 + 1s);
	REQUIRE(now.size() == 2);
	CHECK(now[0].slot == 1 && now[1].slot == 2 && now[1].pose.position[0] == 9.0f && now[0].fade == 1.0f);
	CHECK(shown.Now(T0 + LaidMineRules::SILENCE).empty());  // their game hangs, or is gone
	shown.Hear({ 2, {} }, T0 + 2s);
	CHECK(shown.Now(T0 + 2s).empty());
	shown.Hear({ 3, { Mine(0.0f) } }, T0);
	shown.Left(3);
	CHECK(shown.Now(T0).empty());
	CHECK(LaidMineRules::SILENCE > 2 * LaidMineRules::AGAIN);
}

TEST("laid mines: a message with a broken mine or too many is no message")
{
	using namespace Protocol;
	CHECK(DecodeLaidMines(Encode(LaidMines{ 2, { Mine(1.0f) } })).has_value());
	CHECK(DecodeLaidMines(Encode(LaidMines{ 2, {} })).has_value());
	auto nowhere = Mine(1.0f);
	nowhere.worldspace = 0;
	CHECK(!DecodeLaidMines(Encode(LaidMines{ 2, { nowhere } })).has_value());
	auto infinite = Mine(1.0f);
	infinite.position[2] = std::numeric_limits<float>::infinity();
	CHECK(!DecodeLaidMines(Encode(LaidMines{ 2, { infinite } })).has_value());
	CHECK(!DecodeLaidMines(Encode(LaidMines{ 2, std::vector<LaidMine>(MAX_LAID_MINES + 1, Mine(1.0f)) })).has_value());
}

TEST("laid mines: the server passes them to the others as the sender's own")
{
	using namespace TestServer;
	Fixture f;
	f.HoldClock();
	const auto alice = f.Join(1, Fixture::MakeHello("Alice"));
	const auto bob = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(alice && bob);
	f.fake->Deliver(1, Protocol::Encode(Protocol::LaidMines{ bob->playerId, { Mine(4.0f) } }));
	Sync(f, 1);
	const auto of = [&](PeerId a_peer) { return Decoded(Received(f, a_peer), MT::kLaidMines, [](auto a_data) { return Protocol::DecodeLaidMines(a_data); }); };
	const auto got = of(2);
	REQUIRE(got.size() == 1);
	CHECK((got[0] == Protocol::LaidMines{ alice->playerId, { Mine(4.0f) } }));
	CHECK(of(1).empty());
}
