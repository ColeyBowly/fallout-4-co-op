#include "ServerFixture.h"
#include "Test.h"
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
