#include "Test.h"

#include "PartyRoom.h"

#include <map>

// The party in the main menu (common/PartyRoom.h): who gets in, what each member is told, and how the start and what follows it go.

namespace
{
	using PartyRoom::Clock;
	using State = PartyRoom::Guest::State;

	// A host and its members with their packets passed by hand.
	struct Party
	{
		PartyRoom::Host                            host{ "Cole", "" };
		std::map<std::uint64_t, PartyRoom::Guest>  guests;
		std::map<std::uint64_t, std::size_t>  closed;
		Clock::time_point                     now = Clock::now();

		void Pass()
		{
			for (auto& packet : host.Take()) {
				if (!packet.data.empty()) {
					guests.at(packet.peer).Heard(packet.data);
				}
				if (packet.close) {
					++closed[packet.peer];
				}
			}
		}

		void Come(std::uint64_t a_peer, std::string a_name, std::uint64_t a_source = 0, std::uint64_t a_identity = 0, std::string a_version = std::string{ VersionCheck::OWN }, std::string a_game = {})
		{
			guests[a_peer] = {};
			host.Connected(a_peer, a_source, a_source ? 0 : 1000 + a_peer, now);
			host.Packet(a_peer, PartyRoom::Encode(PartyRoom::Hello{ std::move(a_version), std::move(a_game), std::move(a_name), a_identity ? a_identity : a_peer }));
			Pass();
		}

		PartyRoom::Guest& At(std::uint64_t a_peer) { return guests.at(a_peer); }
	};
}

TEST("room: every message reads back as it was written, and none cut short does")
{
	const PartyRoom::List list{ .you = 1, .opening = PartyRoom::Opening::kVault, .started = true, .members = { { 0, "Cole", { PartyRoom::Pick::kSave, "Nora", 12, PartyRoom::Stage::kMenu } }, { 1, "Sam", { PartyRoom::Pick::kNew, "", 0, PartyRoom::Stage::kPod } } } };
	const auto listed = PartyRoom::Decode(PartyRoom::Encode(list));
	CHECK(listed && listed->kind == PartyRoom::Kind::kList && listed->list == list);
	const auto hello = PartyRoom::Decode(PartyRoom::Encode(PartyRoom::Hello{ "1.2.3", "1.10.163", "Sam", 77 }));
	CHECK(hello && hello->hello.version == "1.2.3" && hello->hello.game == "1.10.163" && hello->hello.name == "Sam" && hello->hello.identity == 77u);
	const auto go = PartyRoom::Decode(PartyRoom::Encode(PartyRoom::Go{ PartyRoom::Opening::kVault, "hunter2" }));
	CHECK(go && go->go.opening == PartyRoom::Opening::kVault && go->go.password == "hunter2");
	const auto refused = PartyRoom::Decode(PartyRoom::Encode(PartyRoom::Refusal::kGame, "1.11.240"));
	CHECK(refused && refused->refusal == PartyRoom::Refusal::kGame && refused->detail == "1.11.240");
	CHECK(PartyRoom::Decode(PartyRoom::Encode(PartyRoom::Kind::kOpen))->kind == PartyRoom::Kind::kOpen);

	const auto whole = PartyRoom::Encode(list);
	for (std::size_t n = 0; n < whole.size(); ++n) {
		CHECK(!PartyRoom::Decode(std::span{ whole }.first(n)).has_value());
	}
	auto longer = whole;
	longer.push_back(0);
	CHECK(!PartyRoom::Decode(longer).has_value());
}

TEST("room: a session message is none of the party's, and the other way round")
{
	Protocol::Hello hello;
	CHECK(!PartyRoom::Ours(Protocol::Encode(hello)));
	CHECK(!PartyRoom::Decode(Protocol::Encode(hello)).has_value());
	CHECK(PartyRoom::Ours(PartyRoom::Encode(PartyRoom::Hello{})));
	CHECK(Protocol::PeekType(PartyRoom::Encode(PartyRoom::Hello{})) == PartyRoom::TYPE);
}

TEST("room: friends come in, pick, and everybody sees everybody")
{
	Party party;
	party.Come(1, "Sam");
	party.Come(2, "Alex");
	CHECK(party.At(1).Now() == State::kIn);
	CHECK(party.At(1).See().members.size() == 3u);
	CHECK(party.At(2).See().you == 2u);
	party.host.Packet(1, PartyRoom::Encode(PartyRoom::Me{ PartyRoom::Pick::kSave, "Nate", 7, PartyRoom::Stage::kMenu }));
	party.host.SetMe({ PartyRoom::Pick::kNew, "", 0, PartyRoom::Stage::kMenu });
	party.Pass();
	CHECK(party.At(2).See().members[1].me.character == "Nate");
	CHECK(party.At(2).See().members[0].me.pick == PartyRoom::Pick::kNew);
	CHECK(party.host.See().members == party.At(1).See().members);
	// One goes: the others see it, and the next one takes the number.
	party.host.Disconnected(1);
	party.Pass();
	CHECK(party.At(2).See().members.size() == 2u);
	party.Come(3, "Kim");
	CHECK(party.At(3).See().you == 1u);
}

TEST("room: a joiner by address waits for the host's answer, a Steam friend doesn't")
{
	Party party;
	party.Come(1, "Sam", 0x51);
	CHECK(party.At(1).Now() == State::kWaiting);
	CHECK(party.host.See().members.size() == 1u);
	CHECK(party.host.Waiting().size() == 1u);
	CHECK(party.host.Waiting()[0].name == "Sam");
	CHECK(party.host.LetIns().empty());
	party.host.Packet(1, PartyRoom::Encode(PartyRoom::Me{ PartyRoom::Pick::kNew }));  // not in yet: nobody hears it
	party.host.Answer(party.host.Waiting()[0].id, true);
	party.Pass();
	CHECK(party.At(1).Now() == State::kIn);
	CHECK((party.host.LetIns() == std::vector<PartyRoom::Known>{ { 1, 0x51 } }));
	party.Come(2, "Alex", 0x52);
	party.host.Answer(party.host.Waiting()[0].id, false);
	party.Pass();
	CHECK(party.At(2).Now() == State::kRefused);
	CHECK(party.At(2).Why() == PartyRoom::Refusal::kNotLetIn);
	CHECK(party.closed[2] == 1u);
	party.Come(3, "Kim");
	CHECK(party.At(3).Now() == State::kIn);
	CHECK(party.host.LetIns().size() == 1u);  // a Steam friend is never asked about, so there is nothing to pass on
}

TEST("room: another version, another game, a ban and a full party are told as they are")
{
	Party party;
	party.host = PartyRoom::Host{ "Cole", "", [](std::uint64_t a_identity, std::uint64_t) { return a_identity == 66; } };
	party.Come(1, "Old", 0, 0, "0.1.0");
	CHECK(party.At(1).Why() == PartyRoom::Refusal::kVersion);
	CHECK(party.At(1).Detail() == VersionCheck::OWN);
	party.Come(2, "OldGame", 0, 0, std::string{ VersionCheck::OWN }, "1.10.163");
	CHECK(party.At(2).Why() == PartyRoom::Refusal::kGame);
	CHECK(party.At(2).Detail() == GameCheck::TESTED);
	party.Come(3, "Banned", 0, 66);
	CHECK(party.At(3).Why() == PartyRoom::Refusal::kBanned);
	for (std::uint64_t peer = 10; peer < 10 + PartyRoom::MAX_MEMBERS - 1; ++peer) {
		party.Come(peer, "Friend");
		CHECK(party.At(peer).Now() == State::kIn);
	}
	party.Come(30, "One more");
	CHECK(party.At(30).Why() == PartyRoom::Refusal::kFull);
	CHECK(party.host.See().members.size() == PartyRoom::MAX_MEMBERS);
}

TEST("room: a member taken out by the host hears so and the rest see it")
{
	Party party;
	party.Come(1, "Sam");
	party.Come(2, "Alex");
	party.host.Remove(1);
	party.Pass();
	CHECK(party.At(1).Why() == PartyRoom::Refusal::kRemoved);
	CHECK(party.At(2).See().members.size() == 2u);
	party.At(1).Lost();
	CHECK(party.At(1).Now() == State::kRefused);  // the link going after it changes nothing
}

TEST("room: the start reaches everybody at once, and one who comes later may follow")
{
	Party party;
	party.Come(1, "Sam");
	CHECK(!party.At(1).MayStart());
	party.host.SetOpening(PartyRoom::Opening::kVault);
	party.host.Start("hunter2");
	party.Pass();
	CHECK(party.At(1).Went().has_value());
	CHECK(party.At(1).Went()->password == "hunter2");
	CHECK(party.At(1).Went()->opening == PartyRoom::Opening::kVault);
	CHECK(party.At(1).MayStart());
	CHECK(party.At(1).See().started);
	party.Come(2, "Alex", 0x52);
	CHECK(!party.At(2).Went().has_value());
	party.host.Answer(party.host.Waiting()[0].id, true);
	party.Pass();
	REQUIRE(party.At(2).Went().has_value());
	CHECK(party.At(2).Went()->password.empty());  // by address: the host's yes stands for it (Server::Options::letIn)
	// Where they begin is settled once some have started.
	party.host.SetOpening(PartyRoom::Opening::kFull);
	CHECK(party.host.See().opening == PartyRoom::Opening::kVault);
}

TEST("room: the host's world opening lets the members in, its end before the start sends them away")
{
	Party party;
	party.Come(1, "Sam");
	party.host.Start("");
	party.host.End(true);
	party.Pass();
	CHECK(party.At(1).Now() == State::kPlaying);
	CHECK(party.closed[1] == 1u);

	Party other;
	other.Come(1, "Sam");
	other.host.End(false);
	other.Pass();
	CHECK(other.At(1).Now() == State::kOver);
	CHECK(!other.At(1).MayStart());
}

TEST("room: a lost link after the start is the host's world opening, before it the party is gone")
{
	Party party;
	party.Come(1, "Sam");
	party.Come(2, "Alex");
	party.At(2).Lost();
	CHECK(party.At(2).Now() == State::kOver);
	party.host.Start("");
	party.Pass();
	party.At(1).Lost();
	CHECK(party.At(1).Now() == State::kPlaying);
}

TEST("room: a host already in the world lets a member pick and come in")
{
	PartyRoom::Guest guest;
	guest.Heard(PartyRoom::Encode(PartyRoom::Kind::kPlaying));  // the session's server says so
	CHECK(guest.Now() == State::kPlaying);
	CHECK(guest.MayStart());
	guest.Lost();
	CHECK(guest.Now() == State::kPlaying);
}

TEST("room: a game in the world already that joins the session is told the host isn't there yet")
{
	PartyRoom::Host host{ "Cole", "" };
	host.Connected(1, 0, 5, Clock::now());
	host.Packet(1, Protocol::Encode(Protocol::Hello{}));
	const auto out = host.Take();
	CHECK(out.size() == 1u);
	CHECK(out[0].close);
	CHECK(Protocol::PeekType(out[0].data) == Protocol::MessageType::kReject);
}

TEST("room: nonsense and silence end a connection and reach nobody")
{
	PartyRoom::Host host{ "Cole", "" };
	const auto now = Clock::now();
	host.Connected(1, 0, 0, now);
	const std::vector<std::uint8_t> junk{ 1, 2, 3 };
	host.Packet(1, junk);
	CHECK(host.Take().at(0).close);
	host.Connected(2, 0, 0, now);
	host.Tick(now + std::chrono::seconds{ 1 });
	CHECK(host.Take().empty());
	host.Tick(now + PartyRoom::HELLO_WITHIN);
	CHECK(host.Take().at(0).close);
	host.Packet(2, PartyRoom::Encode(PartyRoom::Hello{}));  // on its way as it closed
	CHECK(host.Take().empty());
	CHECK(host.See().members.size() == 1u);
}

TEST("room: a game back before its old link was given up is one member, not two")
{
	Party party;
	party.Come(1, "Sam", 0, 500);
	party.guests[2] = {};
	party.host.Connected(2, 0, 1001, party.now);  // the same account as peer 1's
	party.host.Packet(2, PartyRoom::Encode(PartyRoom::Hello{ std::string{ VersionCheck::OWN }, "", "Sam", 500 }));
	party.Pass();
	CHECK(party.host.See().members.size() == 2u);
	CHECK(party.closed[1] == 1u);
}

TEST("room: news of the others comes once, and only what our player can use")
{
	PartyRoom::News news;
	PartyRoom::List list{ .you = 0, .members = { { 0, "Cole", {} }, { 1, "Sam", {} } } };
	CHECK(news.Look(list).empty());
	list.members[1].me.stage = PartyRoom::Stage::kBefore;
	CHECK(news.Look(list).empty());
	list.members[1].me.stage = PartyRoom::Stage::kPod;
	CHECK((news.Look(list) == std::vector<PartyRoom::News::Item>{ { "Sam", PartyRoom::Stage::kPod } }));
	CHECK(news.Look(list).empty());
	list.members[1].me.stage = PartyRoom::Stage::kWoke;
	list.members[0].me.stage = PartyRoom::Stage::kWoke;  // our own is no news
	CHECK((news.Look(list) == std::vector<PartyRoom::News::Item>{ { "Sam", PartyRoom::Stage::kWoke } }));
}
