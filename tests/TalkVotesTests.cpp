#include "ServerFixture.h"
#include "Test.h"
#include "ConfigRead.h"
#include "game/HostRules.h"
#include "game/TalkVotes.h"

#include <string>
#include <vector>

// Conversations together: the book of whose choices are up and who suggests what (game/TalkVotes.h), and the way of both
// messages through a real server (kTalkChoices, kTalkSuggestion).

using namespace std::chrono_literals;
using namespace TestServer;
using Protocol::TalkChoices;
using Protocol::TalkSuggestion;
using TalkVotes::Board;
using TalkVotes::Teller;

namespace
{
	std::vector<TalkChoices> ChoicesTo(Fixture& a_f, PeerId a_peer)
	{
		return Decoded(Received(a_f, a_peer), MT::kTalkChoices, [](auto a_data) { return Protocol::DecodeTalkChoices(a_data); });
	}

	const TalkVotes::Clock::time_point START{ 1h };

	TalkChoices Up(std::uint32_t a_player, std::uint16_t a_number = 1)
	{
		return { a_player, a_number, { "YES", "NO", "", "WHY?" } };
	}
}

TEST("talk votes: a friend's suggestion stands on the choice it names, and a newer one takes its place")
{
	Board board;
	board.Hear(Up(1), START);
	CHECK(board.Suggest({ 2, 1, 1, 3 }));
	CHECK(board.Suggest({ 3, 1, 1, 0 }));
	CHECK(board.Of(1)->votes == (std::map<std::uint32_t, std::uint8_t>{ { 2, 3 }, { 3, 0 } }));
	CHECK(board.Suggest({ 2, 1, 1, 0 }));
	CHECK(board.Of(1)->votes.at(2) == 0);
	CHECK(board.Suggest({ 2, 1, 1, TalkSuggestion::NONE }));
	CHECK(board.Of(1)->votes.size() == 1);
}

TEST("talk votes: a suggestion for choices gone, for an empty place or from the talker themselves says nothing")
{
	Board board;
	CHECK(!board.Suggest({ 2, 1, 1, 0 }));  // nobody talks
	board.Hear(Up(1, 5), START);
	CHECK(!board.Suggest({ 2, 1, 4, 0 }));  // the choices before
	CHECK(!board.Suggest({ 2, 1, 5, 2 }));  // no such choice this time
	CHECK(!board.Suggest({ 2, 1, 5, 4 }));
	CHECK(!board.Suggest({ 1, 1, 5, 0 }));
	CHECK(board.Of(1)->votes.empty());
}

TEST("talk votes: suggestions last while the same choices are said again, and end with them")
{
	Board board;
	board.Hear(Up(1), START);
	board.Suggest({ 2, 1, 1, 0 });
	board.Hear(Up(1), START + 3s);
	CHECK(board.Of(1)->votes.size() == 1);
	board.Hear(Up(1, 2), START + 4s);
	CHECK(board.Of(1)->votes.empty());
	board.Hear({ 1, 3, {} }, START + 5s);
	CHECK(board.Of(1) == nullptr);
}

TEST("talk votes: the choice's own key again takes the suggestion back, and a key with no choice does nothing")
{
	Board board;
	CHECK(!board.Press(2, 1, 0));
	board.Hear(Up(1, 9), START);
	const auto first = board.Press(2, 1, 3);
	REQUIRE(first);
	CHECK((*first == TalkSuggestion{ 2, 1, 9, 3 }));
	board.Suggest(*first);
	CHECK((board.Press(2, 1, 0) == TalkSuggestion{ 2, 1, 9, 0 }));
	CHECK((board.Press(2, 1, 3) == TalkSuggestion{ 2, 1, 9, TalkSuggestion::NONE }));
	CHECK(!board.Press(2, 1, 2));
	CHECK(!board.Press(2, 1, 4));
	CHECK(!board.Press(1, 1, 0));
}

TEST("talk votes: the directional pad's ways are the arrow keys', whichever way the button is numbered")
{
	CHECK(TalkVotes::PadChoice(0x2) == 0u);
	CHECK(TalkVotes::PadChoice(0x8) == 1u);
	CHECK(TalkVotes::PadChoice(0x4) == 2u);
	CHECK(TalkVotes::PadChoice(0x10001) == 3u);
	for (const std::uint32_t other : { 0x0u, 0x3u, 0x10u, 0x1000u, 0x10000u }) {
		CHECK(!TalkVotes::PadChoice(other));
	}
}

TEST("talk votes: a pad press is ours or the game's as it goes down, and stays so until it is let go")
{
	TalkVotes::PadPress pad;
	auto                taken = pad.Look(0x1, true, true, true);
	CHECK(taken.ours);
	CHECK(taken.choice == 3u);
	taken = pad.Look(0x1, true, false, true);  // held: suggested once
	CHECK(taken.ours);
	CHECK(!taken.choice);
	CHECK(pad.Look(0x1, false, false, false).ours);  // the friend picked meanwhile: the game sees no lone release
	CHECK(!pad.Look(0x1, false, false, false).ours);
	CHECK(!pad.Look(0x2, true, true, false).ours);  // nobody to suggest to: the favorites open
	CHECK(!pad.Look(0x2, true, false, true).ours);
	CHECK(!pad.Look(0x2, false, false, true).ours);
	CHECK(!pad.Look(0x1000, true, true, true).ours);  // another button
}

TEST("talk votes: a friend who left takes their choices and their suggestions along, and choices not said again end")
{
	Board board;
	board.Hear(Up(1), START);
	board.Hear(Up(2), START);
	board.Suggest({ 3, 1, 1, 0 });
	board.Suggest({ 2, 1, 1, 0 });
	board.Gone(2);
	CHECK(board.Of(2) == nullptr);
	CHECK(board.Of(1)->votes.size() == 1);
	board.Hear(Up(4), START + TalkVotes::STALE);
	board.Expire(1, START + TalkVotes::STALE + 1ms);
	CHECK(board.Of(1) != nullptr);  // our own: this game knows when they end
	CHECK(board.Of(4) != nullptr);
	board.Expire(4, START + TalkVotes::STALE + 1ms);
	CHECK(board.Of(1) == nullptr);
}

TEST("talk votes: choices are said as they come and go, and again now and then while they are up")
{
	Teller              teller;
	const Teller::Texts texts{ "YES", "NO", "", "" };
	CHECK(!teller.Say(1, {}, START));  // nothing to say of no conversation
	const auto first = teller.Say(1, texts, START);
	REQUIRE(first);
	CHECK((*first == TalkChoices{ 1, 1, texts }));
	CHECK(!teller.Say(1, texts, START + 1s));
	CHECK(teller.Say(1, texts, START + TalkVotes::SAY_AGAIN) == first);
	const auto over = teller.Say(1, {}, START + 4s);
	REQUIRE(over);
	CHECK(!over->Any());
	CHECK(!teller.Say(1, {}, START + 1h));
	// The same question asked again is another one: a late suggestion for the first doesn't fit it.
	CHECK(teller.Say(1, texts, START + 5s)->number != first->number);
}

TEST("server: a player's choices go to the others under their own id, cleaned, and never back to them")
{
	Fixture f;
	f.HoldClock();
	const auto alice = f.Join(1, Fixture::MakeHello("Alice"));
	const auto bob = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(alice && bob);
	f.fake->Deliver(1, Protocol::Encode(TalkChoices{ bob->playerId, 4, { "<b>YES", "NO", "", " WHY? " } }));
	Sync(f, 1);
	const auto got = ChoicesTo(f, 2);
	REQUIRE(got.size() == 1);
	CHECK((got[0] == TalkChoices{ alice->playerId, 4, { "bYES", "NO", "", "WHY?" } }));
	CHECK(ChoicesTo(f, 1).empty());
}

TEST("server: a suggestion goes to everyone else under the sender's id, and one about nobody or oneself goes nowhere")
{
	Fixture f;
	f.HoldClock();
	const auto alice = f.Join(1, Fixture::MakeHello("Alice"));
	const auto bob = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(alice && bob);
	f.fake->Deliver(2, Protocol::Encode(TalkSuggestion{ alice->playerId, alice->playerId, 4, 1 }));
	f.fake->Deliver(2, Protocol::Encode(TalkSuggestion{ 0, bob->playerId, 4, 1 }));
	f.fake->Deliver(2, Protocol::Encode(TalkSuggestion{ 0, 9999, 4, 1 }));
	Sync(f, 2);
	const auto got = Decoded(Received(f, 1), MT::kTalkSuggestion, [](auto a_data) { return Protocol::DecodeTalkSuggestion(a_data); });
	REQUIRE(got.size() == 1);
	CHECK((got[0] == TalkSuggestion{ bob->playerId, alice->playerId, 4, 1 }));
}

TEST("server: a flood of choices is cut to its budget")
{
	Fixture f;
	f.HoldClock();
	REQUIRE(f.Join(1, Fixture::MakeHello("Alice")) && f.Join(2, Fixture::MakeHello("Bob")));
	for (std::uint16_t i = 0; i < 40; ++i) {
		f.fake->Deliver(1, Protocol::Encode(TalkChoices{ 0, i, { "YES" } }));
	}
	Sync(f, 1);
	CHECK(ChoicesTo(f, 2).size() == static_cast<std::size_t>(Protocol::TALK_WORD_BURST));
}

namespace
{
	using TalkVotes::Ballot;
	using TalkVotes::Outcome;
	constexpr std::array<std::uint32_t, 1> ONE{ 2 };
	constexpr std::array<std::uint32_t, 2> TWO{ 2, 3 };
	constexpr std::array<std::uint32_t, 4> FOUR{ 2, 3, 4, 5 };

	Board Voting(std::initializer_list<std::pair<std::uint32_t, std::uint8_t>> a_votes)
	{
		Board board;
		board.Hear(Up(1), START);
		for (const auto& [who, choice] : a_votes) {
			CHECK(board.Suggest({ who, 1, 1, choice }, true));
		}
		return board;
	}
}

TEST("talk votes: the most votes win, and the talker's own pick wins a tie")
{
	CHECK(Outcome(*Voting({ { 1, 0 }, { 2, 3 }, { 3, 3 } }).Of(1), 1, TWO, START) == std::optional<std::size_t>{ 3 });
	CHECK(Outcome(*Voting({ { 1, 0 }, { 2, 0 }, { 3, 3 } }).Of(1), 1, TWO, START) == std::optional<std::size_t>{ 0 });
	CHECK(Outcome(*Voting({ { 1, 0 }, { 2, 3 } }).Of(1), 1, ONE, START) == std::optional<std::size_t>{ 0 });  // two players who disagree
	CHECK(Outcome(*Voting({ { 1, 1 }, { 2, 3 }, { 3, 3 }, { 4, 0 }, { 5, 0 } }).Of(1), 1, FOUR, START) == std::optional<std::size_t>{ 1 });  // a tie of others
}

TEST("talk votes: a vote is over once all have voted or its time is up, and never before the talker has picked")
{
	const auto friends = Voting({ { 2, 3 }, { 3, 3 } });
	CHECK(!Outcome(*friends.Of(1), 1, TWO, START));
	CHECK(!Outcome(*friends.Of(1), 1, TWO, START + 1h));  // the talker still reads
	const auto one = Voting({ { 1, 0 }, { 2, 3 } });
	CHECK(!Outcome(*one.Of(1), 1, TWO, START + 9s));
	CHECK(Outcome(*one.Of(1), 1, TWO, START + 10s) == std::optional<std::size_t>{ 0 });
	CHECK(Outcome(*one.Of(1), 1, ONE, START + 1s).has_value());  // the third went out of hearing
	CHECK(one.Of(1)->Left(START) == 10);
	CHECK(one.Of(1)->Left(START + 9500ms) == 1);
	CHECK(one.Of(1)->Left(START + 10s) == 0);
	// The same choices said again don't start the time anew; other ones do.
	Board board;
	board.Hear(Up(1), START);
	board.Hear(Up(1), START + 3s);
	CHECK(board.Of(1)->Left(START + 3s) == 7);
	board.Hear(Up(1, 2), START + 4s);
	CHECK(board.Of(1)->Left(START + 4s) == 10);
}

TEST("talk votes: the talker's press is held back as their vote, can be changed, and the winner is given once")
{
	Board board;
	board.Hear(Up(1), START);
	Ballot ballot;
	CHECK(ballot.Holds(board.Of(1), ONE, START));
	CHECK(!ballot.Holds(board.Of(1), {}, START));  // nobody beside us: the game's own
	auto step = ballot.Frame(board.Of(1), 1, ONE, 0, START + 1s);
	REQUIRE(step.vote);
	CHECK(*step.vote == 0 && !step.give);
	board.Suggest({ 1, 1, 1, 0 }, true);
	CHECK(!ballot.Frame(board.Of(1), 1, ONE, std::nullopt, START + 2s).give);
	step = ballot.Frame(board.Of(1), 1, ONE, 1, START + 3s);  // thought better of it
	REQUIRE(step.vote);
	board.Suggest({ 1, 1, 1, 1 }, true);
	board.Suggest({ 2, 1, 1, 1 });
	step = ballot.Frame(board.Of(1), 1, ONE, std::nullopt, START + 4s);
	CHECK(step.give == std::optional<std::size_t>{ 1 });
	CHECK(!ballot.Holds(board.Of(1), ONE, START + 4s));  // the press that gives it goes through
	CHECK(!ballot.Frame(board.Of(1), 1, ONE, std::nullopt, START + 4100ms).give);
	// The next choices are held again.
	board.Hear(TalkChoices{ 1, 1, {} }, START + 5s);
	(void)ballot.Frame(board.Of(1), 1, ONE, std::nullopt, START + 5s);
	board.Hear(Up(1, 2), START + 6s);
	CHECK(!ballot.Frame(board.Of(1), 1, ONE, std::nullopt, START + 6s).give);
	CHECK(ballot.Holds(board.Of(1), ONE, START + 6s));
}

TEST("talk votes: a press held back is never lost")
{
	// Before the choices could be read: it waits for them, and goes through if they never come.
	Ballot ballot;
	CHECK(ballot.Holds(nullptr, ONE, START));
	auto step = ballot.Frame(nullptr, 1, ONE, 3, START);
	CHECK(!step.vote && !step.give);
	step = ballot.Frame(nullptr, 1, ONE, std::nullopt, START + 600ms);
	CHECK(step.give == std::optional<std::size_t>{ 3 });
	CHECK(!ballot.Holds(nullptr, ONE, START + 600ms));
	Board board;
	board.Hear(Up(1), START);
	Ballot late;
	(void)late.Frame(nullptr, 1, ONE, 3, START);
	CHECK(late.Frame(board.Of(1), 1, ONE, std::nullopt, START + 100ms).vote == std::optional<std::size_t>{ 3 });
	// An answer the menu didn't take is given again, a few times, and then the talker's own presses are the game's.
	board.Suggest({ 1, 1, 1, 3 }, true);
	int gives = 0;
	for (auto now = START + 200ms; now < START + 10s; now += 100ms) {
		gives += late.Frame(board.Of(1), 1, {}, std::nullopt, now).give ? 1 : 0;
	}
	CHECK(gives == Ballot::GIVE_TRIES);
	CHECK(!late.Holds(board.Of(1), ONE, START + 10s));
	// A single answer is no vote.
	Board one;
	one.Hear({ 1, 1, { "GO ON", "", "", "" } }, START);
	CHECK(!Ballot{}.Holds(one.Of(1), ONE, START));
}

TEST("talk votes: bTalkVotes is the host's rule, off unless they say, and goes to a session that runs")
{
	Config::Settings settings;
	CHECK(!Protocol::SessionRules{}.talkVotes);
	CHECK(!HostRules::FromSettings(settings).talkVotes);
	Config::Read("bTalkVotes = true\n", settings, [](bool, const std::string&) {});
	const auto rules = HostRules::FromSettings(settings);
	CHECK(rules.talkVotes);
	CHECK(HostRules::Describe(rules).find("talkVotes=true") != std::string::npos);
	CHECK(Protocol::SessionRules{}.WithLive(HostRules::LiveFrom(settings).rules).talkVotes);
	for (const bool kept : { false, true }) {
		const Protocol::Welcome said{ 3, 4, false, true, Protocol::SessionRules{ .storageKept = kept, .talkVotes = true }, 7 };
		const auto              read = Protocol::DecodeWelcome(Protocol::Encode(said));
		REQUIRE(read);
		CHECK(read->rules == said.rules);
	}
}

TEST("server: the talker's own vote goes to the others only while the host's vote is on")
{
	Server::Options options;
	options.rules.talkVotes = true;
	Fixture f{ options };
	f.HoldClock();
	const auto alice = f.Join(1, Fixture::MakeHello("Alice"));
	const auto bob = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(alice && bob);
	f.fake->Deliver(1, Protocol::Encode(TalkSuggestion{ 0, alice->playerId, 4, 1 }));
	Sync(f, 1);
	const auto got = Decoded(Received(f, 2), MT::kTalkSuggestion, [](auto a_data) { return Protocol::DecodeTalkSuggestion(a_data); });
	REQUIRE(got.size() == 1);
	CHECK((got[0] == TalkSuggestion{ alice->playerId, alice->playerId, 4, 1 }));
}

TEST("talk votes: a dialogue mod's list is four choices from the top key down, or none friends can answer")
{
	using TalkVotes::ListAnswer;
	const std::vector<ListAnswer> two{ { "I'll find your son." }, { "Not my problem." } };
	const auto                    got = TalkVotes::FromList(two);
	REQUIRE(got);
	CHECK((*got)[3] == "I'll find your son." && (*got)[2] == "Not my problem." && (*got)[1].empty() && (*got)[0].empty());
	CHECK(TalkVotes::FromList({}).has_value());
	CHECK(TalkVotes::FromList(std::vector<ListAnswer>(4, { "x" })).has_value());
	CHECK(!TalkVotes::FromList(std::vector<ListAnswer>(5, { "x" })));
	CHECK(!TalkVotes::FromList(std::vector<ListAnswer>{ { "Pay" , true } }));
}
