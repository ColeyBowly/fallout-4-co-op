#pragma once

#include "GameCheck.h"
#include "Name.h"
#include "Protocol.h"
#include "VersionCheck.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

// The party in the main menu: friends gather before any of them is in the world, each picks who they play, and the host
// starts everybody at the same moment. The session's own server can't do that: it opens once the host's game is in the
// world (the first game in it decides the session), so the party has a small link of its own, over the same transports, which
// closes as that server opens. While everyone loads, or plays the game's beginning in a world of their own, it goes on
// telling them how the others are getting on.
//
// Here are its messages and both sides' rules, free of the game (net/RoomLink.cpp runs them; tests/PartyRoomTests.cpp).
namespace PartyRoom
{
	using Clock = std::chrono::steady_clock;

	// What a message begins with: a type no message of the session's has, so neither reads the other's.
	inline constexpr auto TYPE = static_cast<Protocol::MessageType>(0x5353);
	// Raised when the messages change. A game with another one is told the versions differ.
	inline constexpr std::uint8_t NUMBER = 1;

	inline constexpr std::size_t MAX_MEMBERS = 8;   // the host too
	inline constexpr std::size_t MAX_WAITING = 8;   // joiners by address the host hasn't answered yet
	inline constexpr std::size_t MAX_PEERS = MAX_MEMBERS + MAX_WAITING + 4;
	inline constexpr std::size_t MAX_CHARACTER = 64;
	inline constexpr std::size_t MAX_GAME = 24;
	inline constexpr auto        HELLO_WITHIN = std::chrono::seconds{ 10 };  // a connection that says nothing is closed

	enum class Kind : std::uint8_t
	{
		kHello = 1,    // member -> host: who we are
		kMe = 2,       // member -> host: who we play, and how far we are
		kRefused = 3,  // host -> member: not let in; the link closes
		kWaiting = 4,  // host -> member: the host is asked whether to let us in
		kList = 5,     // host -> member: everybody in the party
		kGo = 6,       // host -> member: load now
		kPlaying = 7,  // host's session server -> member: the host is in the world already: pick who you play and come in
		kOpen = 8,     // host -> member: the host's world is open (the link closes, and the session's own connection takes over)
		kOver = 9,     // host -> member: the host closed the party
	};

	enum class Refusal : std::uint8_t
	{
		kNone = 0,
		kVersion = 1,  // detail: the host's version of the mod
		kGame = 2,     // detail: the host's version of the game
		kFull = 3,
		kNotLetIn = 4,
		kRemoved = 5,
		kBanned = 6,
	};

	// Who a member plays.
	enum class Pick : std::uint8_t
	{
		kNone = 0,
		kSave = 1,  // a character they have, from its newest save
		kNew = 2,   // a new one
	};

	// How far a member is.
	enum class Stage : std::uint8_t
	{
		kMenu = 0,
		kLoading = 1,
		kBefore = 2,  // a new character, before the bombs (making their looks, the house)
		kPod = 3,     // in the vault, up to the cryo pod's opening
		kWoke = 4,    // out of the pod
		kWorld = 5,   // in the world
		kCount
	};

	// Where new characters begin. The host's choice, the same for everybody.
	enum class Opening : std::uint8_t
	{
		kFull = 0,   // the game's own beginning, before the bombs
		kVault = 1,  // looks and name first, then straight into the vault
	};

	struct Me
	{
		Pick          pick = Pick::kNone;
		std::string   character;  // kSave: its name ("" for one without)
		std::uint16_t level = 0;  // kSave
		Stage         stage = Stage::kMenu;

		bool operator==(const Me&) const = default;
	};

	struct Member
	{
		std::uint8_t id = 0;  // 0: the host
		std::string  name;
		Me           me;

		bool operator==(const Member&) const = default;
	};

	struct Hello
	{
		std::string   version{ VersionCheck::OWN };
		std::string   game;  // as Protocol::Hello::gameVersion: "" for the one the mod is built for
		std::string   name;
		std::uint64_t identity = 0;  // Protocol::Hello::identity
	};

	struct List
	{
		std::uint8_t        you = 0;
		Opening             opening = Opening::kFull;
		bool                started = false;
		std::vector<Member> members;

		bool operator==(const List&) const = default;
	};

	struct Go
	{
		Opening     opening = Opening::kFull;
		std::string password;  // the session's, so nobody who was let into the party has to type it. Never logged or saved.
	};

	// One message as read. What its kind doesn't carry is left as it is.
	struct Message
	{
		Kind        kind{};
		std::uint8_t number = 0;
		Hello       hello;
		Me          me;
		Refusal     refusal = Refusal::kNone;
		std::string detail;
		List        list;
		Go          go;
	};

	namespace detail
	{
		inline Protocol::Writer Begin(Kind a_kind)
		{
			Protocol::Writer w{ TYPE };
			w.U8(NUMBER);
			w.U8(static_cast<std::uint8_t>(a_kind));
			return w;
		}

		inline void Put(Protocol::Writer& a_w, const Me& a_me)
		{
			a_w.U8(static_cast<std::uint8_t>(a_me.pick));
			a_w.Str(a_me.character, MAX_CHARACTER);
			a_w.U16(a_me.level);
			a_w.U8(static_cast<std::uint8_t>(a_me.stage));
		}

		// False: a value there is no such thing as.
		inline bool Take(Protocol::Reader& a_r, Me& a_me)
		{
			const auto pick = a_r.U8();
			a_me.character = a_r.Str(MAX_CHARACTER);
			a_me.level = a_r.U16();
			const auto stage = a_r.U8();
			a_me.pick = static_cast<Pick>(pick);
			a_me.stage = static_cast<Stage>(stage);
			return pick <= static_cast<std::uint8_t>(Pick::kNew) && stage < static_cast<std::uint8_t>(Stage::kCount);
		}

		inline bool TakeOpening(Protocol::Reader& a_r, Opening& a_opening)
		{
			const auto value = a_r.U8();
			a_opening = static_cast<Opening>(value);
			return value <= static_cast<std::uint8_t>(Opening::kVault);
		}
	}

	[[nodiscard]] inline std::vector<std::uint8_t> Encode(const Hello& a_hello)
	{
		auto w = detail::Begin(Kind::kHello);
		w.Str(a_hello.version, VersionCheck::MAX_LENGTH);
		w.Str(a_hello.game, MAX_GAME);
		w.Str(a_hello.name, Protocol::MAX_NAME_LENGTH);
		w.U64(a_hello.identity);
		return w.Data();
	}

	[[nodiscard]] inline std::vector<std::uint8_t> Encode(const Me& a_me)
	{
		auto w = detail::Begin(Kind::kMe);
		detail::Put(w, a_me);
		return w.Data();
	}

	[[nodiscard]] inline std::vector<std::uint8_t> Encode(Refusal a_refusal, std::string_view a_detail)
	{
		auto w = detail::Begin(Kind::kRefused);
		w.U8(static_cast<std::uint8_t>(a_refusal));
		w.Str(a_detail, VersionCheck::MAX_LENGTH);
		return w.Data();
	}

	[[nodiscard]] inline std::vector<std::uint8_t> Encode(const List& a_list)
	{
		auto w = detail::Begin(Kind::kList);
		w.U8(a_list.you);
		w.U8(static_cast<std::uint8_t>(a_list.opening));
		w.U8(a_list.started ? 1 : 0);
		const auto count = (std::min)(a_list.members.size(), MAX_MEMBERS);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U8(a_list.members[i].id);
			w.Str(a_list.members[i].name, Protocol::MAX_NAME_LENGTH);
			detail::Put(w, a_list.members[i].me);
		}
		return w.Data();
	}

	[[nodiscard]] inline std::vector<std::uint8_t> Encode(const Go& a_go)
	{
		auto w = detail::Begin(Kind::kGo);
		w.U8(static_cast<std::uint8_t>(a_go.opening));
		w.Str(a_go.password, Protocol::MAX_PASSWORD_LENGTH);
		return w.Data();
	}

	// kWaiting, kPlaying, kOpen, kOver: nothing but the kind.
	[[nodiscard]] inline std::vector<std::uint8_t> Encode(Kind a_kind)
	{
		return detail::Begin(a_kind).Data();
	}

	// Whether a packet is one of the party's, whatever its number.
	[[nodiscard]] inline bool Ours(std::span<const std::uint8_t> a_data)
	{
		Protocol::Reader r{ a_data };
		return r.Type() == TYPE && r.Ok();
	}

	// None: not one of the party's, cut short, or with a value there is no such thing as. One with another number is read as
	// far as its kind: what follows may be anything.
	[[nodiscard]] inline std::optional<Message> Decode(std::span<const std::uint8_t> a_data)
	{
		Protocol::Reader r{ a_data };
		if (r.Type() != TYPE) {
			return std::nullopt;
		}
		Message message;
		message.number = r.U8();
		message.kind = static_cast<Kind>(r.U8());
		if (!r.Ok()) {
			return std::nullopt;
		}
		if (message.number != NUMBER) {
			return message;
		}
		bool good = true;
		switch (message.kind) {
		case Kind::kHello:
			message.hello.version = r.Str(VersionCheck::MAX_LENGTH);
			message.hello.game = r.Str(MAX_GAME);
			message.hello.name = r.Str(Protocol::MAX_NAME_LENGTH);
			message.hello.identity = r.U64();
			break;
		case Kind::kMe:
			good = detail::Take(r, message.me);
			break;
		case Kind::kRefused:
			message.refusal = static_cast<Refusal>(r.U8());
			message.detail = r.Str(VersionCheck::MAX_LENGTH);
			break;
		case Kind::kList:
			{
				message.list.you = r.U8();
				good = detail::TakeOpening(r, message.list.opening);
				message.list.started = r.U8() != 0;
				const auto count = r.U8();
				good = good && count <= MAX_MEMBERS;
				for (std::size_t i = 0; good && r.Ok() && i < count; ++i) {
					Member member;
					member.id = r.U8();
					member.name = r.Str(Protocol::MAX_NAME_LENGTH);
					good = detail::Take(r, member.me);
					message.list.members.push_back(std::move(member));
				}
				break;
			}
		case Kind::kGo:
			good = detail::TakeOpening(r, message.go.opening);
			message.go.password = r.Str(Protocol::MAX_PASSWORD_LENGTH);
			break;
		case Kind::kWaiting:
		case Kind::kPlaying:
		case Kind::kOpen:
		case Kind::kOver:
			break;
		default:
			good = false;
			break;
		}
		return good && r.AtEnd() ? std::optional{ std::move(message) } : std::nullopt;
	}

	// A packet for a member, and whether their link closes after it.
	struct Outgoing
	{
		std::uint64_t             peer = 0;
		std::vector<std::uint8_t> data;
		bool                      close = false;
	};

	// Who the host let into the party: the session's server lets them in without asking again.
	struct Known
	{
		std::uint64_t identity = 0;
		std::uint64_t source = 0;  // ServerTransport::Source: the same address for both of this run's links

		bool operator==(const Known&) const = default;
	};

	// The host's side.
	class Host
	{
	public:
		struct Asking
		{
			std::uint8_t id = 0;
			std::string  name;

			bool operator==(const Asking&) const = default;
		};

		// a_banned: whether an identity or a Steam account (0: none) is on the host's ban list.
		Host(std::string a_name, std::string a_game, std::function<bool(std::uint64_t a_identity, std::uint64_t a_account)> a_banned = {}) :
			game(std::move(a_game)), banned(std::move(a_banned))
		{
			host.name = std::move(a_name);
		}

		// --- The link's events. What is to be sent for them is taken with Take.

		// a_source: ServerTransport::Source, 0 for a Steam friend or this machine, who are not asked about. a_account: their Steam ID, or 0.
		void Connected(std::uint64_t a_peer, std::uint64_t a_source, std::uint64_t a_account, Clock::time_point a_now)
		{
			peers[a_peer] = Peer{ .source = a_source, .account = a_account, .since = a_now };
		}

		void Disconnected(std::uint64_t a_peer)
		{
			if (const auto it = peers.find(a_peer); it != peers.end()) {
				const bool in = it->second.state == State::kIn;
				peers.erase(it);
				if (in) {
					Tell();
				}
				++serial;
			}
		}

		void Packet(std::uint64_t a_peer, std::span<const std::uint8_t> a_data)
		{
			const auto it = peers.find(a_peer);
			if (it == peers.end() || it->second.state == State::kClosing) {
				return;
			}
			auto& peer = it->second;
			if (!Ours(a_data)) {
				// A game that is in the world already joins the session: the host isn't there yet, and it asks again on its own.
				if (const auto type = Protocol::PeekType(a_data); type == Protocol::MessageType::kHello && peer.state == State::kNew) {
					Close(a_peer, Protocol::Encode(Protocol::Reject{ std::string{ Protocol::REJECT_HOST_NOT_READY } }));
				} else {
					Close(a_peer, {});
				}
				return;
			}
			const auto message = Decode(a_data);
			if (!message) {
				Close(a_peer, {});
				return;
			}
			if (message->number != NUMBER) {
				Close(a_peer, Encode(Refusal::kVersion, VersionCheck::OWN));
				return;
			}
			if (message->kind == Kind::kHello && peer.state == State::kNew) {
				Hear(a_peer, peer, message->hello);
			} else if (message->kind == Kind::kMe && peer.state == State::kIn) {
				if (peer.member.me != message->me) {
					peer.member.me = message->me;
					Tell();
				}
			}
			// Anything else (a member's hello again, a word before being let in) says nothing new.
		}

		// Now and then: connections that never said who they are.
		void Tick(Clock::time_point a_now)
		{
			for (auto& [id, peer] : peers) {
				if (peer.state == State::kNew && a_now - peer.since >= HELLO_WITHIN) {
					Close(id, {});
				}
			}
		}

		// --- The host's choices.

		void SetMe(const Me& a_me)
		{
			if (host.me != a_me) {
				host.me = a_me;
				Tell();
			}
		}

		void SetOpening(Opening a_opening)
		{
			if (!started && opening != a_opening) {
				opening = a_opening;
				Tell();
			}
		}

		// The host's answer about a joiner by address.
		void Answer(std::uint8_t a_id, bool a_letIn)
		{
			for (auto& [id, peer] : peers) {
				if (peer.state == State::kAsking && peer.member.id == a_id) {
					if (!a_letIn) {
						Close(id, Encode(Refusal::kNotLetIn, {}));
					} else if (Count() >= MAX_MEMBERS) {
						Close(id, Encode(Refusal::kFull, {}));
					} else {
						LetIn(id, peer);
					}
					++serial;
					return;
				}
			}
		}

		void Remove(std::uint8_t a_id)
		{
			for (auto& [id, peer] : peers) {
				if (peer.state == State::kIn && peer.member.id == a_id) {
					Close(id, Encode(Refusal::kRemoved, {}));
					Tell();
					return;
				}
			}
		}

		// Everybody loads now. One who hasn't picked yet does so and follows, and so does one who comes after this.
		void Start(std::string a_password)
		{
			started = true;
			password = std::move(a_password);
			for (const auto& [id, peer] : peers) {
				if (peer.state == State::kIn) {
					out.push_back({ id, Encode(GoFor(peer)) });
				}
			}
			Tell();
		}

		// a_open: the host's world opens, so everybody is to come in. Else the party is over.
		void End(bool a_open)
		{
			for (auto& [id, peer] : peers) {
				if (peer.state != State::kClosing) {
					Close(id, Encode(a_open ? Kind::kOpen : Kind::kOver));
				}
			}
		}

		// --- What there is to see.

		[[nodiscard]] std::vector<Outgoing> Take() { return std::exchange(out, {}); }

		[[nodiscard]] List See() const { return ListFor(0); }

		[[nodiscard]] std::vector<Asking> Waiting() const
		{
			std::vector<Asking> asking;
			for (const auto& [id, peer] : peers) {
				if (peer.state == State::kAsking) {
					asking.push_back({ peer.member.id, peer.member.name });
				}
			}
			std::ranges::sort(asking, {}, &Asking::id);
			return asking;
		}

		// The joiners by address who are in: a Steam friend needs no word of the host's.
		[[nodiscard]] std::vector<Known> LetIns() const
		{
			std::vector<Known> known;
			for (const auto& [id, peer] : peers) {
				if (peer.state == State::kIn && peer.source != 0 && peer.identity != 0) {
					known.push_back({ peer.identity, peer.source });
				}
			}
			return known;
		}

		[[nodiscard]] bool          Started() const { return started; }
		[[nodiscard]] std::uint32_t Serial() const { return serial; }  // goes up when there is something new to see

	private:
		enum class State : std::uint8_t
		{
			kNew,      // connected, no hello yet
			kAsking,   // the host is asked
			kIn,
			kClosing,  // told why, the link is closing
		};

		struct Peer
		{
			State             state = State::kNew;
			std::uint64_t     source = 0;
			std::uint64_t     account = 0;
			std::uint64_t     identity = 0;
			Clock::time_point since{};
			Member            member;
		};

		[[nodiscard]] std::size_t Count() const
		{
			return 1 + static_cast<std::size_t>(std::ranges::count_if(peers, [](const auto& a_entry) { return a_entry.second.state == State::kIn; }));
		}

		void Hear(std::uint64_t a_id, Peer& a_peer, const Hello& a_hello)
		{
			if (VersionCheck::Compare(VersionCheck::OWN, a_hello.version) != VersionCheck::Verdict::kJoins) {
				Close(a_id, Encode(Refusal::kVersion, VersionCheck::OWN));
				return;
			}
			const auto ours = GameCheck::Said(game);
			if (const auto theirs = GameCheck::Said(a_hello.game); !theirs || !ours || *theirs != *ours) {
				Close(a_id, Encode(Refusal::kGame, ours.value_or(std::string{ GameCheck::TESTED })));
				return;
			}
			if (banned && banned(a_hello.identity, a_peer.account)) {
				Close(a_id, Encode(Refusal::kBanned, {}));
				return;
			}
			if (Count() >= MAX_MEMBERS) {
				Close(a_id, Encode(Refusal::kFull, {}));
				return;
			}
			// The same game again (its link broke, and it is back before that was noticed): the old one goes.
			for (auto& [id, peer] : peers) {
				if (id != a_id && a_hello.identity != 0 && peer.identity == a_hello.identity && peer.source == a_peer.source && peer.account == a_peer.account &&
					(peer.state == State::kIn || peer.state == State::kAsking)) {
					Close(id, {});
				}
			}
			a_peer.identity = a_hello.identity;
			a_peer.member.id = FreeId();
			a_peer.member.name = Name::Shown(a_hello.name, a_peer.member.id + 1u);
			if (a_peer.source != 0) {
				if (Waiting().size() >= MAX_WAITING) {
					Close(a_id, Encode(Refusal::kFull, {}));
					return;
				}
				a_peer.state = State::kAsking;
				out.push_back({ a_id, Encode(Kind::kWaiting) });
				++serial;
				return;
			}
			LetIn(a_id, a_peer);
		}

		// The session's password goes only over Steam's private connection. A friend by address needs none: the host let them in
		// (LetIns), and their link can be read on the way.
		[[nodiscard]] Go GoFor(const Peer& a_peer) const { return { opening, a_peer.source == 0 ? password : std::string{} }; }

		void LetIn(std::uint64_t a_id, Peer& a_peer)
		{
			a_peer.state = State::kIn;
			if (started) {
				out.push_back({ a_id, Encode(GoFor(a_peer)) });
			}
			Tell();
		}

		// The lowest number nobody has. 0 is the host.
		[[nodiscard]] std::uint8_t FreeId() const
		{
			std::uint8_t id = 1;
			while (std::ranges::any_of(peers, [&](const auto& a_entry) { return a_entry.second.member.id == id; })) {
				++id;
			}
			return id;
		}

		[[nodiscard]] List ListFor(std::uint8_t a_you) const
		{
			List list{ .you = a_you, .opening = opening, .started = started, .members = { host } };
			for (const auto& [id, peer] : peers) {
				if (peer.state == State::kIn) {
					list.members.push_back(peer.member);
				}
			}
			std::ranges::sort(list.members, {}, &Member::id);
			return list;
		}

		void Tell()
		{
			++serial;
			for (const auto& [id, peer] : peers) {
				if (peer.state == State::kIn) {
					out.push_back({ id, Encode(ListFor(peer.member.id)) });
				}
			}
		}

		void Close(std::uint64_t a_peer, std::vector<std::uint8_t> a_last)
		{
			if (const auto it = peers.find(a_peer); it != peers.end()) {
				it->second.state = State::kClosing;
				it->second.member.id = 0;
			}
			out.push_back({ a_peer, std::move(a_last), true });
		}

		Member                                  host;
		std::string                             game;
		std::function<bool(std::uint64_t, std::uint64_t)> banned;
		Opening                                 opening = Opening::kFull;
		bool                                    started = false;
		std::string                             password;
		std::unordered_map<std::uint64_t, Peer> peers;
		std::vector<Outgoing>                   out;
		std::uint32_t                           serial = 0;
	};

	// A member's side: what the host's messages mean.
	class Guest
	{
	public:
		enum class State : std::uint8_t
		{
			kConnecting,
			kWaiting,  // the host is asked whether to let us in
			kIn,       // in the party (List says who is), or let go (Went)
			kPlaying,  // the host's world is open: we may go in when we like
			kRefused,  // Why, Detail
			kOver,     // the host closed the party, or the link was lost before the start
		};

		void Heard(std::span<const std::uint8_t> a_data)
		{
			const auto message = Decode(a_data);
			if (!message || Ended()) {
				return;
			}
			if (message->number != NUMBER) {
				Refuse(Refusal::kVersion, {});
				return;
			}
			switch (message->kind) {
			case Kind::kRefused:
				Refuse(message->refusal, message->detail);
				break;
			case Kind::kWaiting:
				if (state == State::kConnecting) {
					Set(State::kWaiting);
				}
				break;
			case Kind::kList:
				if (state != State::kPlaying) {
					state = State::kIn;
					list = message->list;
					++serial;
				}
				break;
			case Kind::kGo:
				go = message->go;
				list.opening = go->opening;
				++serial;
				break;
			case Kind::kPlaying:
			case Kind::kOpen:
				Set(State::kPlaying);
				break;
			case Kind::kOver:
				Set(State::kOver);
				break;
			default:
				break;  // a member's own messages
			}
		}

		// The link ended. After the start it is the host's world opening (its last word may have been lost with it), and before
		// it the party is gone.
		void Lost()
		{
			if (!Ended() && state != State::kPlaying) {
				Set(go ? State::kPlaying : State::kOver);
			}
		}

		[[nodiscard]] State                    Now() const { return state; }
		[[nodiscard]] Refusal                  Why() const { return why; }
		[[nodiscard]] const std::string&       Detail() const { return detail; }
		[[nodiscard]] const List&              See() const { return list; }
		[[nodiscard]] const std::optional<Go>& Went() const { return go; }  // the host started
		// Whether our own start is ours to press: the host is in or on the way, and we hadn't picked at the start.
		[[nodiscard]] bool          MayStart() const { return state == State::kPlaying || (state == State::kIn && go.has_value()); }
		[[nodiscard]] std::uint32_t Serial() const { return serial; }

	private:
		[[nodiscard]] bool Ended() const { return state == State::kRefused || state == State::kOver; }

		void Set(State a_state)
		{
			state = a_state;
			++serial;
		}

		void Refuse(Refusal a_why, std::string a_detail)
		{
			why = a_why;
			detail = std::move(a_detail);
			Set(State::kRefused);
		}

		State             state = State::kConnecting;
		Refusal           why = Refusal::kNone;
		std::string       detail;
		List              list;
		std::optional<Go> go;
		std::uint32_t     serial = 0;
	};

	// What of the others' progress is worth a line to our player while they load or play the beginning: a friend in the pod, or
	// out of it and waiting. Each once.
	class News
	{
	public:
		struct Item
		{
			std::string player;
			Stage       stage{};

			bool operator==(const Item&) const = default;
		};

		[[nodiscard]] std::vector<Item> Look(const List& a_list)
		{
			std::vector<Item> items;
			for (const auto& member : a_list.members) {
				if (member.id == a_list.you) {
					continue;
				}
				auto& told = seen[member.id];
				if (told.name != member.name) {
					told = { member.name, Stage::kMenu };  // the number is somebody else's now
				}
				if (member.me.stage > told.stage) {
					told.stage = member.me.stage;
					if (member.me.stage == Stage::kPod || member.me.stage == Stage::kWoke || member.me.stage == Stage::kWorld) {
						items.push_back({ member.name, member.me.stage });
					}
				} else if (member.me.stage < told.stage) {
					told.stage = member.me.stage;  // loaded another save
				}
			}
			return items;
		}

	private:
		struct Told
		{
			std::string name;
			Stage       stage = Stage::kMenu;
		};
		std::unordered_map<std::uint8_t, Told> seen;
	};
}
