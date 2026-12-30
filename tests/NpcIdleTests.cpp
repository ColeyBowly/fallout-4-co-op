// The idles NPCs play, in the other games: the message, who may send it, what a game tells, and when a copy plays one
// (src/game/NpcIdleRules.h).

#include "ServerFixture.h"

#include "game/NpcIdleRules.h"

#include <chrono>
#include <vector>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using NpcIdleRules::Copies;
	using NpcIdleRules::Copy;
	using NpcIdleRules::Do;
	using NpcIdleRules::Teller;
	using Says = std::vector<Protocol::NpcIdle>;

	constexpr std::uint32_t MARCY = 0x00019FD8;
	constexpr std::uint32_t SETTLER = 0xFF001234;
	constexpr std::uint32_t THINKS = 0x001E81AC;
	constexpr std::uint32_t COWERS = 0x000785F2;

	const NpcIdleRules::Clock::time_point T0{ 1h };
	const int                             BODY = 0, OTHER_BODY = 0;

	Copy Ready() { return { .figure = &BODY, .ready = true }; }

	Says Told(Fixture& a_f, PeerId a_peer)
	{
		return Decoded(Received(a_f, a_peer), MT::kNpcIdle, [](auto a_data) { return Protocol::DecodeNpcIdle(a_data); });
	}
}

TEST("protocol: an NPC's idle round trip, and what is refused")
{
	for (const auto& msg : { Protocol::NpcIdle{ 7, MARCY, THINKS }, Protocol::NpcIdle{ 7, SETTLER, 0 } }) {
		CHECK(Protocol::DecodeNpcIdle(Protocol::Encode(msg)) == msg);
	}
	const auto refused = [](Protocol::NpcIdle a_msg) { return !Protocol::DecodeNpcIdle(Protocol::Encode(a_msg)); };
	CHECK(refused({ 7, Protocol::PLAYER_REF_ID, THINKS }));
	CHECK(refused({ 7, 0, THINKS }));
	CHECK(refused({ 7, MARCY, 0xFF00115E }));  // made as a game runs: a spoken line's
}

TEST("npc idles: the server passes on what the game that runs the NPC says, and nobody else")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { MARCY, Protocol::ClaimReason::kUnowned } }));
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Protocol::Encode(Protocol::NpcIdle{ 99, MARCY, THINKS }));
	CHECK((Told(f, 2) == Says{ { alice, MARCY, THINKS } }));
	CHECK(Told(f, 1).empty());
	Clear(f, { 1, 2 });
	f.fake->Deliver(2, Protocol::Encode(Protocol::NpcIdle{ 99, MARCY, COWERS }));
	f.fake->Deliver(1, Protocol::Encode(Protocol::NpcIdle{ 99, SETTLER, COWERS }));
	CHECK(Told(f, 1).empty());
	CHECK(Told(f, 2).empty());
}

TEST("npc idles: told is what every game has, and what one actor plays alone")
{
	CHECK(NpcIdleRules::Tells(THINKS, true, false));
	CHECK(!NpcIdleRules::Tells(THINKS, false, false));     // the engine didn't take it
	CHECK(!NpcIdleRules::Tells(THINKS, true, true));       // a kill move
	CHECK(!NpcIdleRules::Tells(0xFF00115E, true, false));  // lips
}

TEST("npc idles: a stop is told of what was told, and not when the next one follows it")
{
	Teller teller;
	CHECK(teller.Take({ { MARCY, 0 } }, T0).empty());  // the engine stops many that never were
	CHECK((teller.Take({ { MARCY, 0 }, { MARCY, THINKS } }, T0) == Says{ { 0, MARCY, THINKS } }));
	CHECK((teller.Take({ { MARCY, 0 }, { SETTLER, THINKS }, { MARCY, COWERS } }, T0) == Says{ { 0, SETTLER, THINKS }, { 0, MARCY, COWERS } }));
	CHECK((teller.Take({ { MARCY, 0 }, { MARCY, 0 } }, T0) == Says{ { 0, MARCY, 0 } }));
	CHECK(teller.Take({ { MARCY, 0 } }, T0).empty());
}

TEST("npc idles: a crowd's is told a dozen a second at most")
{
	Teller                          teller;
	std::vector<NpcIdleRules::Seen> crowd;
	for (std::uint32_t i = 0; i < 40; ++i) {
		crowd.push_back({ 0xFF001000 + i, COWERS });
	}
	CHECK(teller.Take(crowd, T0).size() == Teller::MOST_A_SECOND);
	CHECK(teller.Take(crowd, T0 + 500ms).empty());
	CHECK(teller.Left() == 68);
	CHECK(teller.Take(crowd, T0 + 1s).size() == Teller::MOST_A_SECOND);
}

TEST("npc idles: a copy plays one once, and is stopped as its owner's is")
{
	Copies copies;
	CHECK(copies.Step(MARCY, Ready(), T0) == Do::kNothing);
	copies.On(MARCY, THINKS, T0);
	CHECK(copies.IdleOf(MARCY) == THINKS);
	CHECK(copies.Step(MARCY, Ready(), T0) == Do::kPlay);
	CHECK(copies.Step(MARCY, Ready(), T0 + 16ms) == Do::kNothing);
	copies.On(MARCY, THINKS, T0 + 20s);  // the same again
	CHECK(copies.Step(MARCY, Ready(), T0 + 20s) == Do::kPlay);
	copies.On(MARCY, 0, T0 + 21s);
	CHECK(copies.Step(MARCY, Ready(), T0 + 21s) == Do::kStop);
	CHECK(copies.Step(MARCY, Ready(), T0 + 21s) == Do::kNothing);
	CHECK(copies.Size() == 0);
	// Stopped before it was played: nothing at all.
	copies.On(MARCY, THINKS, T0 + 30s);
	copies.On(MARCY, 0, T0 + 30s);
	CHECK(copies.Step(MARCY, Ready(), T0 + 30s) == Do::kNothing);
}

TEST("npc idles: a copy that is busy lets it be; one loaded later still shows it")
{
	Copies copies;
	auto   busy = Ready();
	busy.ready = false;
	copies.On(MARCY, THINKS, T0);
	CHECK(copies.Step(MARCY, busy, T0) == Do::kNothing);
	CHECK(copies.Step(MARCY, Ready(), T0 + 2s) == Do::kPlay);
	copies.On(MARCY, THINKS, T0 + 10s);
	CHECK(copies.Step(MARCY, busy, T0 + 10s) == Do::kNothing);
	CHECK(copies.Step(MARCY, busy, T0 + 14s) == Do::kNothing);
	CHECK(copies.Step(MARCY, Ready(), T0 + 15s) == Do::kNothing);  // the moment is gone
	// A hostage with their hands up before our player came near.
	copies.On(SETTLER, COWERS, T0);
	CHECK(copies.Step(SETTLER, {}, T0 + 1s) == Do::kNothing);
	CHECK(copies.Step(SETTLER, Ready(), T0 + 3min) == Do::kPlay);
	// Loaded anew meanwhile: played on the new figure.
	auto again = Ready();
	again.figure = &OTHER_BODY;
	CHECK(copies.Step(SETTLER, again, T0 + 4min) == Do::kPlay);
	copies.On(SETTLER, COWERS, T0 + 5min);
	CHECK(copies.Step(SETTLER, Ready(), T0 + 16min) == Do::kNothing);
}

TEST("npc idles: over as its owner's walks on, but for a step at its beginning")
{
	Copies copies;
	auto   walks = Ready();
	walks.walks = true;
	copies.On(MARCY, THINKS, T0);
	CHECK(copies.Step(MARCY, walks, T0) == Do::kPlay);
	CHECK(copies.Step(MARCY, walks, T0 + 1s) == Do::kNothing);
	CHECK(copies.IdleOf(MARCY) == THINKS);
	CHECK(copies.Step(MARCY, walks, T0 + 2s) == Do::kNothing);
	CHECK(copies.IdleOf(MARCY) == 0);
}

TEST("npc idles: one this game's own script began on the copy isn't begun again")
{
	Copies copies;
	auto   own = Ready();
	own.itself = true;
	copies.On(MARCY, COWERS, T0);
	CHECK(copies.Step(MARCY, own, T0) == Do::kNothing);
	CHECK(copies.Step(MARCY, Ready(), T0 + 5s) == Do::kNothing);
	copies.On(MARCY, 0, T0 + 6s);
	CHECK(copies.Step(MARCY, Ready(), T0 + 6s) == Do::kStop);
}

TEST("npc idles: hands held up for longer than one is remembered unplayed still come down")
{
	Copies copies;
	copies.On(SETTLER, COWERS, T0);
	CHECK(copies.Step(SETTLER, Ready(), T0) == Do::kPlay);
	CHECK(copies.Step(SETTLER, Ready(), T0 + 12min) == Do::kNothing);
	CHECK(copies.PlaysOn(SETTLER, &BODY));
	CHECK(!copies.PlaysOn(SETTLER, nullptr));
	CHECK(!copies.PlaysOn(MARCY, &BODY));
	copies.On(SETTLER, 0, T0 + 13min);
	CHECK(copies.Step(SETTLER, Ready(), T0 + 13min) == Do::kStop);
	CHECK(!copies.PlaysOn(SETTLER, &BODY));
}

TEST("npc idles: one we stopped running isn't ours to say stopped, and makes room")
{
	Teller teller;
	CHECK(teller.Take({ { MARCY, COWERS } }, T0).size() == 1);
	teller.Forget(MARCY);
	CHECK(teller.Take({ { MARCY, 0 } }, T0).empty());
}
