// One-time finds go to every player (src/game/RareFinds.h): what each game does with a friend's report, the book of what
// was given with its own copy still out in the world, and the report through the real server.

#include "ServerFixture.h"

#include "game/RareFinds.h"

using namespace TestServer;

TEST("rare finds: a bobblehead, a magazine and the SPECIAL book, nothing else")
{
	CHECK(RareFinds::IsRare(RareFinds::SPECIAL_BOOK, false, false));
	CHECK(RareFinds::IsRare(0x00178B63, true, false));
	CHECK(RareFinds::IsRare(0x0008E741, false, true));
	CHECK(!RareFinds::IsRare(0x000ED65D, false, false));  // a quest's blueprints: a featured book, no perk
}

TEST("rare finds: ours is taken where it lies, given where it isn't loaded, and never had twice")
{
	using RareFinds::Step;
	CHECK(RareFinds::Decide({ .known = true, .lies = true }) == Step::kTakeOurs);
	CHECK(RareFinds::Decide({ .known = true, .lies = true, .carried = true }) == Step::kTakeOurs);  // the same issue lies in two places
	CHECK(RareFinds::Decide({ .known = true, .lies = false }) == Step::kNothing);
	CHECK(RareFinds::Decide({ .known = false }) == Step::kGive);
	CHECK(RareFinds::Decide({ .known = false, .carried = true }) == Step::kNothing);
}

TEST("rare finds: the book is saved and read back, by this load order's ids, without a gone plugin's")
{
	RareFinds::Book book;
	book.Add(0, 7, true);
	book.Add(0x001A62D5, RareFinds::SPECIAL_BOOK, true);
	book.Add(0x01001234, 0x01000001, false);
	book.Add(0x02001234, 0x02000001, true);
	CHECK(book.Size() == 3);
	const auto bytes = book.Save();

	RareFinds::Book back;
	const auto      moved = [](std::uint32_t a_id) -> std::optional<std::uint32_t> {
        switch (a_id >> 24) {
        case 1:
            return a_id + 0x02000000;
        case 2:
            return std::nullopt;
        default:
            return a_id;
        }
	};
	CHECK(back.Load(bytes, moved));
	CHECK(back.Size() == 2);
	CHECK(back.Has(0x001A62D5));
	CHECK(back.HasItem(RareFinds::SPECIAL_BOOK));
	CHECK(back.Has(0x03001234));
	CHECK(back.HasItem(0x03000001));
	// Taken out of the world once, by the item it was; had for good.
	CHECK(back.Out(0x001A62D5) == RareFinds::SPECIAL_BOOK);
	CHECK(back.Out(0x001A62D5) == RareFinds::SPECIAL_BOOK);  // until it is done
	back.TakenOut(0x001A62D5);
	CHECK(back.Out(0x001A62D5) == 0);
	CHECK(back.Has(0x001A62D5));
	CHECK(back.Out(0x03001234) == 0);  // found by our player: nothing lies there
	CHECK(back.Out(0x00000009) == 0);

	CHECK(!back.Load(std::vector<std::uint8_t>(5), moved));  // cut off
	CHECK(back.Size() == 0);
	CHECK(!back.Load(std::vector<std::uint8_t>((RareFinds::Book::MAX + 1) * RareFinds::Book::BYTES), moved));
}

TEST("rare finds: what a friend found waits until it is ours, through a load and a moment disconnected, never twice")
{
	using RareFinds::Find;
	constexpr Find BOOK{ 0x001A62D5, RareFinds::SPECIAL_BOOK, 2 };
	constexpr Find HEAD{ 0x00178B70, 0x00178B63, 2 };

	RareFinds::Book  had;
	RareFinds::Heard heard;
	heard.Session(5, 77);
	CHECK(!heard.Next(had));
	CHECK(heard.Hear(BOOK));
	CHECK(heard.Hear(HEAD));
	CHECK(heard.Hear(HEAD));  // told again: still one
	CHECK(heard.Waiting(had) == 2);
	CHECK(heard.Next(had) == BOOK);
	heard.Session(5, 77);  // the link was down a moment
	CHECK(heard.Next(had) == BOOK);

	// Into the inventory: ours. The item stored or sold since changes nothing.
	had.Add(BOOK.ref, BOOK.base, true);
	heard.Done(BOOK.ref);
	CHECK(heard.Next(had) == HEAD);
	CHECK(heard.Hear(BOOK));  // its finder loaded a save from before it
	CHECK(heard.Next(had) == HEAD);

	// A save of ours from before both: both again.
	had.Clear();
	heard.Loaded();
	CHECK(heard.Waiting(had) == 2);
	CHECK(!heard.Next(had));  // not before the loaded world is known to be the session's
	heard.In();
	CHECK(heard.Next(had));

	heard.Left();  // on their own again
	CHECK(!heard.Next(had));
	heard.Session(5, 77);
	CHECK(heard.Next(had));
	heard.Session(5, 78);  // back with another character: what the first one's friends found is not for them
	CHECK(!heard.Next(had));
	CHECK(heard.Hear(BOOK));
	heard.Session(6, 78);  // and another session's finds are theirs
	CHECK(!heard.Next(had));
}

TEST("rare finds: one that doesn't come is tried after the others, and left until a load in the end")
{
	RareFinds::Book  had;
	RareFinds::Heard heard;
	heard.Session(5, 77);
	CHECK(heard.Hear({ 1, 11, 2 }));
	CHECK(heard.Hear({ 2, 12, 2 }));
	CHECK(heard.Failed(1));
	CHECK(heard.Next(had)->ref == 2);
	heard.Done(2);
	CHECK(heard.Next(had)->ref == 1);
	CHECK(heard.Failed(1));
	CHECK(!heard.Failed(1));
	CHECK(!heard.Next(had));
	CHECK(!heard.Failed(9));
	heard.Loaded();
	heard.In();
	CHECK(heard.Next(had)->ref == 2);
}

TEST("rare finds: the server tells the others what was found and by whom, once")
{
	constexpr std::uint32_t REF = 0x001A62D5;
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	const auto report = Protocol::Encode(Protocol::RefPickedUp{ .refId = REF, .found = RareFinds::SPECIAL_BOOK }, MT::kReportPickup);
	f.fake->Deliver(1, report);
	const auto told = Decoded(Received(f, 2), MT::kRefPickedUp, Protocol::DecodeRefPickedUp);
	REQUIRE(told.size() == 1);
	CHECK(told[0].refId == REF);
	CHECK(told[0].found == RareFinds::SPECIAL_BOOK);
	CHECK(told[0].playerId != 0);
	// Found again after its finder loaded a save from before it: told again. Any other item is told once.
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, report);
	CHECK(Decoded(Received(f, 2), MT::kRefPickedUp, Protocol::DecodeRefPickedUp).size() == 1);
	const auto other = Protocol::Encode(Protocol::RefPickedUp{ .refId = REF + 1 }, MT::kReportPickup);
	f.fake->Deliver(1, other);
	f.fake->Deliver(1, other);
	CHECK(Decoded(Received(f, 2), MT::kRefPickedUp, Protocol::DecodeRefPickedUp).size() == 1);
}

TEST("rare finds: a full book takes no more, and a new game's character gets none of the last one's")
{
	RareFinds::Book book;
	for (std::uint32_t i = 1; i <= RareFinds::Book::MAX; ++i) {
		CHECK(!book.Full());
		CHECK(book.Add(i, 0x1000 + i, false));
	}
	CHECK(book.Full());
	CHECK(!book.Add(0xFFFF, 1, false));
	CHECK(!book.Has(0xFFFF));
	CHECK(book.Add(1, 0x1001, true));  // one it has is still set

	RareFinds::Heard heard;
	heard.Session(7, 1);
	CHECK(heard.Hear({ 0x20, 0x30, 2 }));
	heard.Loaded();
	heard.NewCharacter();
	heard.In();
	CHECK(!heard.Next({}));
	CHECK(heard.Hear({ 0x21, 0x31, 2 }));  // what is found from then on is theirs
	CHECK(heard.Next({}));
}
