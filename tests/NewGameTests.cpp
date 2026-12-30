#include "Test.h"

#include "game/NewGame.h"

// The way from the mirror straight to the vault's pod, when a party's host chose it.

namespace
{
	using NewGame::Clock;
	using NewGame::Skip;
	using Do = Skip::Do;

	struct Run
	{
		Skip              skip;
		Skip::Facts       facts;
		Clock::time_point now{};

		// What the skip does within a_long, looked at ten times a second.
		std::vector<Do> For(std::chrono::milliseconds a_long)
		{
			std::vector<Do> done;
			for (std::chrono::milliseconds t{}; t < a_long; t += std::chrono::milliseconds{ 100 }) {
				now += std::chrono::milliseconds{ 100 };
				if (const auto what = skip.Next(facts, now); what != Do::kNothing) {
					done.push_back(what);
				}
			}
			return done;
		}
	};
	using namespace std::chrono_literals;
	const std::vector<Do> NOTHING;
}

TEST("new game: straight to the vault goes by the mirror, the sheet and the vault's own steps")
{
	Run run;
	CHECK(run.For(10s) == NOTHING);  // not asked for
	run.skip.Start();
	run.facts.intro = true;
	CHECK((run.For(2s) == std::vector<Do>{ Do::kHideIntro }));  // once
	run.facts.intro = false;
	run.facts.inGame = run.facts.settled = true;
	CHECK(run.For(60s) == NOTHING);  // however long until the mirror
	run.facts.mirror = true;
	CHECK(run.For(300s) == NOTHING);  // and before it: never with the face editor open, which crashes the game
	run.facts.mirror = false;
	CHECK((run.For(2s) == std::vector<Do>{ Do::kNameSheet }));
	run.facts.sheet = true;
	CHECK(run.For(60s) == NOTHING);
	run.facts.sheet = false;
	CHECK((run.For(2s) == std::vector<Do>{ Do::kToTheVault }));
	run.facts.inGame = false;
	CHECK(run.For(20s) == NOTHING);
	run.facts.inGame = run.facts.inTheVault = true;
	CHECK((run.For(4s) == std::vector<Do>{ Do::kArrive }));
	CHECK(run.For(10s) == NOTHING);
	CHECK((run.For(3s) == std::vector<Do>{ Do::kToThePod }));
	CHECK(!run.skip.Going());
	CHECK(run.For(60s) == NOTHING);
}

TEST("new game: the mirror opened again in between is waited out")
{
	Run run;
	run.skip.Start();
	run.facts.inGame = run.facts.settled = run.facts.mirror = true;
	run.For(1s);
	run.facts.mirror = false;
	run.For(1s);
	run.facts.mirror = true;  // back in it
	CHECK(run.For(30s) == NOTHING);
	run.facts.mirror = false;
	run.facts.settled = false;  // a question is up
	CHECK(run.For(30s) == NOTHING);
	run.facts.settled = true;
	CHECK((run.For(3s) == std::vector<Do>{ Do::kNameSheet }));
}

TEST("new game: a sheet that never comes doesn't hold the way up, and a called off skip does nothing")
{
	Run run;
	run.skip.Start();
	run.facts.inGame = run.facts.settled = run.facts.mirror = true;
	run.For(1s);
	run.facts.mirror = false;
	CHECK((run.For(2s) == std::vector<Do>{ Do::kNameSheet }));
	CHECK(run.For(5s) == NOTHING);
	CHECK((run.For(3s) == std::vector<Do>{ Do::kToTheVault }));
	run.skip.Stop();
	run.facts.inTheVault = true;
	CHECK(run.For(60s) == NOTHING);
}
