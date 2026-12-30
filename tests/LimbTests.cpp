// Limbs shot off and heads burst, in every game: the message, what the server takes, keeps and tells a joiner (common/NpcLimbs.h),
// and when a game tells of one and takes it off its copy (src/game/LimbRules.h).

#include "ServerFixture.h"

#include "NpcLimbs.h"
#include "game/LimbRules.h"

#include <chrono>
#include <optional>
#include <vector>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	constexpr std::uint32_t RAIDER = 0x00019FD8;  // a plugin's NPC
	constexpr std::uint32_t OTHER = 0x00019FD9;
	constexpr std::uint16_t HEAD = 1 << 1, LEFT_ARM = 1 << 6, RIGHT_LEG = 1 << 13, TORSO = 1 << 0;

	using All = std::vector<Protocol::NpcLimbs>;
	using LimbRules::Cut;
	using LimbRules::Lost;

	std::vector<std::uint8_t> Lose(std::uint32_t a_ref, std::uint16_t a_gone, std::uint16_t a_burst = 0, bool a_alive = false)
	{
		return Protocol::Encode(Protocol::NpcLimbs{ 99, a_ref, a_gone, a_burst, a_alive }, MT::kReportLimbs);
	}

	std::vector<std::uint8_t> Dies(std::uint32_t a_ref)
	{
		return Protocol::Encode(Protocol::ActorDeath{ .refId = a_ref, .killed = true }, MT::kReportDeath);
	}

	std::vector<std::uint8_t> Claim(std::uint32_t a_ref)
	{
		return Protocol::Encode(std::vector<Protocol::ActorClaim>{ { a_ref, Protocol::ClaimReason::kUnowned } });
	}

	All Told(Fixture& a_f, PeerId a_peer)
	{
		return Decoded(Received(a_f, a_peer), MT::kLimbs, [](auto a_data) { return Protocol::DecodeNpcLimbs(a_data); });
	}
}

TEST("protocol: an NPC's lost limbs round trip, and what is refused")
{
	for (const auto type : { MT::kReportLimbs, MT::kLimbs }) {
		for (const auto& msg : { Protocol::NpcLimbs{ 7, RAIDER, HEAD, LEFT_ARM, true }, Protocol::NpcLimbs{ 7, 0xFF001234, 0, HEAD }, Protocol::NpcLimbs{ .refId = RAIDER } }) {
			CHECK(Protocol::DecodeNpcLimbs(Protocol::Encode(msg, type)) == msg);
		}
	}
	const auto refused = [](Protocol::NpcLimbs a_msg) { return !Protocol::DecodeNpcLimbs(Protocol::Encode(a_msg, MT::kLimbs)); };
	CHECK(refused({ 7, 0, HEAD }));
	CHECK(refused({ 7, Protocol::PLAYER_REF_ID, HEAD }));  // no player loses one
	CHECK(refused({ 7, RAIDER, 0, 0, true }));
	auto odd = Protocol::Encode(Protocol::NpcLimbs{ 7, RAIDER, HEAD }, MT::kLimbs);
	odd.back() = 2;
	CHECK(!Protocol::DecodeNpcLimbs(odd));
}

TEST("limbs: the server puts the games' reports together, and tells only what is new")
{
	NpcLimbs::Book book;
	CHECK(!book.Add({ 1, RAIDER }));
	CHECK((book.Add({ 1, RAIDER, HEAD }) == Protocol::NpcLimbs{ 1, RAIDER, HEAD }));
	CHECK(!book.Add({ 2, RAIDER, HEAD }));
	CHECK(!book.Add({ 2, RAIDER, 0, HEAD }));  // off already: how it went stays as first told
	CHECK((book.Add({ 2, RAIDER, HEAD, LEFT_ARM, true }) == Protocol::NpcLimbs{ 2, RAIDER, HEAD, LEFT_ARM, true }));
	CHECK((book.All().at(RAIDER) == Protocol::NpcLimbs{ 2, RAIDER, HEAD, LEFT_ARM, true }));
	CHECK(book.Forget(RAIDER));
	CHECK(!book.Forget(RAIDER));
	for (std::uint32_t i = 0; i < NpcLimbs::MAX_KEPT; ++i) {
		REQUIRE(book.Add({ 1, 0x00100000 + i, HEAD }));
	}
	CHECK(!book.Add({ 1, RAIDER, HEAD }));
	CHECK(book.Add({ 1, 0x00100000, LEFT_ARM }));
}

TEST("limbs: one shot off reaches the others and a joiner")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(RAIDER));
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Lose(RAIDER, LEFT_ARM, 0, true));
	CHECK((Told(f, 2) == All{ { alice, RAIDER, LEFT_ARM, 0, true } }));
	CHECK(Told(f, 1).empty());
	f.fake->Deliver(1, Lose(RAIDER, LEFT_ARM, 0, true));
	CHECK(Told(f, 2).empty());

	JoinAs(f, 3, "Carol");
	CHECK((Told(f, 3) == All{ { alice, RAIDER, LEFT_ARM, 0, true } }));
}

TEST("limbs: a corpse's are anyone's to tell, a living NPC's are not")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(RAIDER));
	Clear(f, { 1, 2 });
	f.fake->Deliver(2, Lose(RAIDER, HEAD));  // Bob has nothing to do with it
	f.fake->Deliver(2, Lose(OTHER, HEAD));   // nobody runs it, and it isn't dead
	CHECK(Told(f, 1).empty());

	f.fake->Deliver(1, Dies(RAIDER));
	f.fake->Deliver(2, Lose(RAIDER, RIGHT_LEG));
	CHECK((Told(f, 1) == All{ { bob, RAIDER, RIGHT_LEG } }));
}

TEST("limbs: our copy loses what the session says, once it lies dead too")
{
	CHECK(LimbRules::Applies(true, false, true));
	CHECK(!LimbRules::Applies(false, false, false));  // a head came off with the killing shot: the death is on its way
	CHECK(LimbRules::Applies(false, true, false));    // a ghoul that crawls on
	CHECK(!LimbRules::Applies(false, true, true));    // a robot's mend
	CHECK(!LimbRules::Tells(false, true));
	CHECK(LimbRules::Tells(true, true));

	CHECK((LimbRules::Missing({ LEFT_ARM | TORSO, HEAD }, {}) == std::vector<Cut>{ { 1, true }, { 6, false }, { 0, false } }));
	CHECK((LimbRules::Missing({ LEFT_ARM, HEAD }, { HEAD, 0 }) == std::vector<Cut>{ { 6, false } }));  // off already, one way or the other
	CHECK(LimbRules::Missing({ LEFT_ARM, HEAD }, {}, LEFT_ARM | HEAD).empty());
}

TEST("limbs: a game tells what is new, and never what it was told")
{
	LimbRules::Book book;
	CHECK(!book.Look(RAIDER, {}, true));
	CHECK((book.Look(RAIDER, { HEAD, 0 }, true) == Protocol::NpcLimbs{ 0, RAIDER, HEAD }));
	CHECK(!book.Look(RAIDER, { HEAD, 0 }, true));
	book.Heard({ 2, RAIDER, HEAD | LEFT_ARM });
	CHECK(!book.Look(RAIDER, { HEAD | LEFT_ARM, 0 }, true));
	CHECK((book.Look(RAIDER, { HEAD | LEFT_ARM, RIGHT_LEG }, false) == Protocol::NpcLimbs{ 0, RAIDER, HEAD | LEFT_ARM, RIGHT_LEG, true }));
	book.Heard({ .refId = RAIDER });  // it lives again
	CHECK(book.All().empty());
}

TEST("limbs: one the copy won't lose is tried a few times and then let be")
{
	LimbRules::Book book;
	auto            now = LimbRules::Clock::time_point{} + 1h;
	CHECK(book.Try(RAIDER, {}, now).empty());
	book.Heard({ 2, RAIDER, LEFT_ARM });
	for (std::uint32_t i = 0; i < LimbRules::TRIES; ++i) {
		CHECK((book.Try(RAIDER, {}, now) == std::vector<Cut>{ { 6, false } }));
		CHECK(book.Try(RAIDER, {}, now + 100ms).empty());  // the engine's own work takes a moment
		now += LimbRules::TRY_AGAIN;
	}
	CHECK(book.Try(RAIDER, {}, now).empty());
	CHECK(book.Try(RAIDER, {}, now + 1h).empty());
	book.Heard({ 2, RAIDER, HEAD });  // another is still tried
	CHECK((book.Try(RAIDER, {}, now) == std::vector<Cut>{ { 1, false } }));
	CHECK(book.Try(RAIDER, { HEAD, 0 }, now + 1h).empty());
	book.Afresh();
	CHECK(book.Try(RAIDER, {}, now).size() == 2);
}

TEST("limbs: our own spawn keeps its name for its body, by its handle, the newest of them")
{
	LimbRules::Fallen fallen;
	fallen.Add({ 0xFF000801, 0xFF000801, 77 });
	CHECK(fallen.IdOf(0xFF000801, 77) == 0xFF000801);
	CHECK(fallen.IdOf(0xFF000801, 78) == 0);  // the body is gone, and another has its form ID
	CHECK(fallen.Of(0xFF000801).handle == 77);
	CHECK(fallen.Of(0xFF000802).id == 0);
	fallen.Add({ 0xFF000802, 0xFF000801, 78 });
	CHECK(fallen.Size() == 1);
	CHECK(fallen.IdOf(0xFF000801, 78) == 0xFF000802);
	for (std::uint32_t i = 0; i < LimbRules::Fallen::MAX_KEPT; ++i) {
		fallen.Add({ 0xFF001000 + i, 0xFF001000 + i, 100 + i });
	}
	CHECK(fallen.Size() == LimbRules::Fallen::MAX_KEPT);
	CHECK(fallen.Of(0xFF000802).id == 0);
}
