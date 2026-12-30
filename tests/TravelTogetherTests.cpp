#include "Test.h"

#include "game/TravelTogether.h"

using namespace std::chrono_literals;
using TravelTogether::Follow;
using Step = Follow::Step;
namespace Kind = Protocol::LoadingKind;

TEST("travel together: only a fast travel of somebody who stood with us is offered")
{
	CHECK(TravelTogether::Offers(Kind::kFastTravel, 0.0f));
	CHECK(TravelTogether::Offers(Kind::kFastTravel, 5000.0f));
	CHECK(!TravelTogether::Offers(Kind::kFastTravel, 7000.0f));
	CHECK(!TravelTogether::Offers(Kind::kFastTravel, std::nullopt));  // in another place
	CHECK(!TravelTogether::Offers(Kind::kDoor, 100.0f));             // that door is right there
	CHECK(!TravelTogether::Offers(Kind::kSaveLoad, 100.0f));
	CHECK(!TravelTogether::Offers(Kind::kOther, 100.0f));
}

TEST("travel together: the teleport waits until the friend has arrived, and goes once")
{
	Follow     follow;
	const auto start = TravelTogether::Clock::time_point{} + 1h;
	CHECK(follow.Frame(true, false, start) == Step::kNone);  // nobody asked
	follow.Want(3, start);
	CHECK(follow.For() == 3u);
	CHECK(follow.Frame(true, true, start + 5s) == Step::kNone);
	CHECK(follow.Frame(true, false, start + 6s) == Step::kNone);  // just there
	CHECK(follow.Frame(true, true, start + 6500ms) == Step::kNone);  // a second loading screen
	CHECK(follow.Frame(true, false, start + 9s) == Step::kNone);
	CHECK(follow.Frame(true, false, start + 10s) == Step::kGo);
	CHECK(follow.For() == 0u);
	CHECK(follow.Frame(true, false, start + 11s) == Step::kNone);
}

TEST("travel together: a friend who never arrives, or leaves, is given up on")
{
	Follow     follow;
	const auto start = TravelTogether::Clock::time_point{} + 1h;
	follow.Want(3, start);
	CHECK(follow.Frame(true, true, start + 80s) == Step::kNone);
	CHECK(follow.Frame(true, true, start + 91s) == Step::kGiveUp);
	CHECK(follow.Frame(true, false, start + 92s) == Step::kNone);
	follow.Want(4, start);
	CHECK(follow.Frame(false, false, start + 1s) == Step::kGiveUp);
	follow.Want(5, start);
	follow.Reset();
	CHECK(follow.Frame(true, false, start + 5s) == Step::kNone);
}
