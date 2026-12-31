// A quest's scene goes on where it was when another game takes its people over (SceneFollow.h, kScenePhase).
#include "ServerFixture.h"
#include "Test.h"

#include "game/SceneFollow.h"

using namespace SceneFollow;
using namespace std::chrono_literals;

namespace
{
	constexpr std::uint32_t WALK = 0x0011807E;
	constexpr std::uint32_t NEXT = 0x001188B2;

	const Clock::time_point T0{ std::chrono::hours(1) };

	struct Game
	{
		std::map<std::uint32_t, Ours> scenes;

		Ours operator()(std::uint32_t a_scene) const
		{
			const auto it = scenes.find(a_scene);
			return it == scenes.end() ? Ours{} : it->second;
		}
	};

	Protocol::ScenePhase At(std::uint32_t a_scene, std::uint16_t a_phase) { return { .scene = a_scene, .phase = a_phase }; }
	Protocol::ScenePhase Over(std::uint32_t a_scene, std::uint16_t a_phase = 0) { return { .scene = a_scene, .phase = a_phase, .over = true }; }
}

TEST("scene follow: a scene we play is told when its phase changes, and again for who joins")
{
	Book book;
	Game game{ { { WALK, { true, true, 0, true } } } };
	CHECK((book.Tell({ { WALK, 0 } }, game, T0) == std::vector{ At(WALK, 0) }));
	CHECK(book.Tell({ { WALK, 0 } }, game, T0 + 1s).empty());
	CHECK((book.Tell({ { WALK, 3 } }, game, T0 + 2s) == std::vector{ At(WALK, 3) }));
	CHECK(book.Tell({ { WALK, 3 } }, game, T0 + 11s).empty());
	CHECK((book.Tell({ { WALK, 3 } }, game, T0 + 12s) == std::vector{ At(WALK, 3) }));
}

TEST("scene follow: a scene is over only when it ended with its NPCs still ours")
{
	Book book;
	Game game{ { { WALK, { true, true, 16, true } } } };
	(void)book.Tell({ { WALK, 16 } }, game, T0);
	game.scenes[WALK] = { true, false, 0, true };
	CHECK((book.Tell({}, game, T0 + 1s) == std::vector{ Over(WALK, 16) }));
	CHECK(book.Tell({}, game, T0 + 2s).empty());

	// They walked out of our game, and the scene went with them, or its quest stopped: no word.
	for (const Ours after : { Ours{ true, true, 4, false }, Ours{ true, false, 4, false }, Ours{ false, false, 4, true } }) {
		Book other;
		game.scenes[WALK] = { true, true, 4, true };
		(void)other.Tell({ { WALK, 4 } }, game, T0);
		game.scenes[WALK] = after;
		CHECK(other.Tell({}, game, T0 + 1s).empty());
	}
}

TEST("scene follow: our copy moves on once our game runs one of its people, not before, and once")
{
	Book book;
	Game game{ { { WALK, { true, true, 0, false } } } };
	book.Hear(At(WALK, 2), T0);
	book.Hear(At(WALK, 5), T0 + 1s);
	CHECK(book.Apply(game).empty());
	game.scenes[WALK].played = true;
	CHECK((book.Apply(game) == std::vector{ Act{ Act::Kind::kMove, WALK, 5 } }));
	CHECK(book.Apply(game).empty());
}

TEST("scene follow: the scene that is over stops before the one after it starts")
{
	Book book;
	Game game{ { { WALK, { true, true, 0, false } }, { NEXT, { true, false, 0, false } } } };
	book.Hear(Over(WALK, 16), T0);
	book.Hear(At(NEXT, 3), T0);
	CHECK(book.Apply(game).empty());
	game.scenes[WALK].played = game.scenes[NEXT].played = true;
	CHECK((book.Apply(game) == std::vector{ Act{ Act::Kind::kStop, WALK, 16 }, Act{ Act::Kind::kStart, NEXT, 3 } }));
}

TEST("scene follow: never back, and nothing for a quest that does not run here")
{
	Book book;
	Game game{ { { WALK, { true, true, 5, true } }, { NEXT, { false, false, 0, true } } } };
	book.Hear(At(WALK, 5), T0);
	book.Hear(At(NEXT, 3), T0);
	CHECK(book.Apply(game).empty());
	game.scenes[WALK].phase = 0;  // started again here since: their old word says nothing of that
	CHECK(book.Apply(game).empty());
}

TEST("scene follow: a scene that ended here is not started again by a word that crossed ours, but goes on further")
{
	Book book;
	Game game{ { { WALK, { true, true, 7, true } } } };
	(void)book.Tell({ { WALK, 7 } }, game, T0);
	game.scenes[WALK] = { true, false, 0, true };
	(void)book.Tell({}, game, T0 + 1s);
	book.Hear(At(WALK, 6), T0 + 2s);
	CHECK(book.Apply(game).empty());
	book.Hear(At(WALK, 9), T0 + 3s);  // another scene came back to it
	CHECK((book.Apply(game) == std::vector{ Act{ Act::Kind::kStart, WALK, 9 } }));
	book.Hear(At(WALK, 6), T0 + 30s);
	CHECK((book.Apply(game) == std::vector{ Act{ Act::Kind::kStart, WALK, 6 } }));
}

TEST("scene follow: an end heard while our copy was not going on ends no later run of it")
{
	Book book;
	Game game{ { { WALK, { true, false, 0, false } } } };
	book.Hear(Over(WALK), T0);
	CHECK(book.Apply(game).empty());
	game.scenes[WALK] = { true, true, 0, true };
	CHECK(book.Apply(game).empty());
}

TEST("scene follow: no more words are kept than it can use, the oldest goes")
{
	Book book;
	Game game;
	for (std::uint32_t i = 0; i <= MOST; ++i) {
		book.Hear(At(0x1000 + i, 1), T0 + std::chrono::seconds(i));
		game.scenes[0x1000 + i] = { true, true, 0, true };
	}
	const auto acts = book.Apply(game);
	CHECK(acts.size() == MOST);
	CHECK(std::ranges::none_of(acts, [](const Act& a_act) { return a_act.scene == 0x1000; }));
}

TEST("scene follow: the word reads back, and a scene that is none is refused")
{
	const Protocol::ScenePhase word{ 2, WALK, 16, true };
	CHECK((Protocol::DecodeScenePhase(Protocol::Encode(word)) == std::optional{ word }));
	CHECK(!Protocol::DecodeScenePhase(Protocol::Encode(Protocol::ScenePhase{ 2, 0, 1 })));
	CHECK(!Protocol::DecodeScenePhase(Protocol::Encode(Protocol::ScenePhase{ 2, 0xFF000801, 1 })));
	CHECK(!Protocol::DecodeScenePhase(Protocol::Encode(Protocol::ScenePhase{ 2, WALK, Protocol::MAX_SCENE_PHASE + 1 })));
}

TEST("scene follow: the server passes the word to the others as the sender's own")
{
	using namespace TestServer;
	Fixture f;
	f.HoldClock();
	const auto alice = f.Join(1, Fixture::MakeHello("Alice"));
	const auto bob = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(alice && bob);
	f.fake->Deliver(1, Protocol::Encode(Protocol::ScenePhase{ bob->playerId, WALK, 4 }));
	Sync(f, 1);
	const auto of = [&](PeerId a_peer) { return Decoded(Received(f, a_peer), MT::kScenePhase, [](auto a_data) { return Protocol::DecodeScenePhase(a_data); }); };
	const auto got = of(2);
	REQUIRE(got.size() == 1);
	CHECK((got[0] == Protocol::ScenePhase{ alice->playerId, WALK, 4 }));
	CHECK(of(1).empty());
}
