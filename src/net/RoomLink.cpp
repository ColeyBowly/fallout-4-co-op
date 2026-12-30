#include "net/RoomLink.h"

#include "BanList.h"
#include "Config.h"
#include "EnetTransport.h"
#include "GameCheck.h"
#include "Startup.h"
#include "Text.h"
#include "game/ConsoleQueue.h"
#include "game/Hud.h"
#include "game/NewGame.h"
#include "game/OpenMenus.h"
#include "game/Story.h"
#include "game/UiMainMenuEntry.h"
#include "game/UiPanel.h"
#include "net/Identity.h"
#include "net/NameChoice.h"
#include "net/NetClient.h"
#include "net/Session.h"
#include "steam/Steam.h"
#include "steam/SteamTransport.h"

namespace RoomLink
{
	namespace
	{
		using PartyRoom::Clock;
		using PartyRoom::Guest;
		using PartyRoom::Pick;
		using PartyRoom::Stage;

		constexpr auto LOOK_EVERY = 250ms;       // how often our own progress is looked at
		constexpr auto LAST_WORDS = 150ms;       // what the closing link gets to deliver its last messages (lost, its end says the same: Guest::Lost)
		constexpr auto ANSWER_WITHIN = 25s;      // a host who hasn't answered by then isn't there
		constexpr auto HOST_OPENS_IN = 1500ms;   // from the party's end to the host's session being there to join
		constexpr auto LEAVE_MENU_WITHIN = 20s;  // from the start to the main menu's going: else the load didn't take

		// Our own party's link. Its thread keeps it alive through loading screens, which hold the main thread up.
		class Hosting
		{
		public:
			Hosting(PartyRoom::Host a_room, std::vector<std::unique_ptr<ServerTransport>> a_transports) :
				room(std::move(a_room)), transports(std::move(a_transports)), thread([this] { Run(); })
			{}

			~Hosting()
			{
				Close(false);
				thread.join();
			}

			Hosting(const Hosting&) = delete;
			Hosting& operator=(const Hosting&) = delete;

			template <class Fn>
			auto With(Fn&& a_fn)
			{
				std::scoped_lock l{ lock };
				return a_fn(room);
			}

			// The last word to everybody; the port is free once Closed.
			void Close(bool a_open)
			{
				std::scoped_lock l{ lock };
				if (!closeAt) {
					room.End(a_open);
					closeAt = Clock::now() + LAST_WORDS;
				}
			}

			[[nodiscard]] bool Closed() const { return closed; }

		private:
			void Run()
			{
				std::vector<TransportEvent> events;
				for (;;) {
					for (std::size_t i = 0; i < transports.size(); ++i) {
						events.clear();
						transports[i]->Poll(events, i == 0 ? 20 : 0);
						const auto key = [&](PeerId a_peer) { return (static_cast<std::uint64_t>(i) << 32) | a_peer; };
						std::scoped_lock l{ lock };
						for (const auto& event : events) {
							switch (event.type) {
							case TransportEvent::Type::kConnect:
								room.Connected(key(event.peer), transports[i]->IsLocal(event.peer) ? LOOPBACK_SOURCE : transports[i]->Source(event.peer), transports[i]->Identity(event.peer), Clock::now());
								REX::INFO("Party: a connection from {}", transports[i]->Describe(event.peer));
								break;
							case TransportEvent::Type::kDisconnect:
								room.Disconnected(key(event.peer));
								break;
							case TransportEvent::Type::kPacket:
								room.Packet(key(event.peer), event.data);
								break;
							}
						}
					}
					std::vector<PartyRoom::Outgoing> out;
					bool                             over = false;
					{
						std::scoped_lock l{ lock };
						room.Tick(Clock::now());
						out = room.Take();
						over = closeAt && Clock::now() >= *closeAt;
					}
					for (const auto& packet : out) {
						const auto& transport = transports[static_cast<std::size_t>(packet.peer >> 32)];
						const auto  peer = static_cast<PeerId>(packet.peer);
						if (!packet.data.empty()) {
							transport->Send(peer, packet.data, true);
						}
						if (packet.close) {
							transport->Disconnect(peer);
						}
					}
					if (over) {
						break;
					}
				}
				for (const auto& transport : transports) {
					transport->Close();
				}
				transports.clear();
				closed = true;
			}

			std::mutex                                    lock;
			PartyRoom::Host                               room;
			std::optional<Clock::time_point>              closeAt;
			std::vector<std::unique_ptr<ServerTransport>> transports;  // the thread's
			std::atomic<bool>                             closed{ false };
			std::thread                                   thread;  // last: it uses the rest
		};

		// A friend's party.
		struct Guesting_
		{
			std::string                       address;
			std::unique_ptr<ClientConnection> link;  // none once it is done with
			Guest                             room;
			PartyRoom::Me                     sent;
			bool                              sentAny = false;
			bool                              answered = false;
			Clock::time_point                 since = Clock::now();
			std::optional<Clock::time_point>  opensAt;  // our game waits this long before it joins
		};

		std::unique_ptr<Hosting>   hosting;
		std::unique_ptr<Hosting>   closing;  // our party that is over: its thread says goodbye
		std::unique_ptr<Guesting_> guest;
		Role                       role = Role::kNone;
		Choice                     choice;
		bool                       left = false;      // our game has begun to load
		bool                       leftMenu = false;  // and the main menu has gone since
		Clock::time_point          leftAt{};
		bool                       hostWhenIn = false;
		bool                       guesting = false;
		std::vector<PartyRoom::Known> letIns;
		PartyRoom::News            news;
		PartyRoom::Opening         openingAsked = PartyRoom::Opening::kFull;  // the host's last choice, for the next party
		Stage                      stage = Stage::kMenu;
		bool                       firstOutTold = false;
		std::uint32_t              ownSerial = 0;
		Clock::time_point          nextLook{};

		bool AtMainMenu()
		{
			return OpenMenus::MainMenuOpen() || UiMainMenuEntry::MainMenuThere();
		}

		bool InGame()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			return player && player->GetParentCell() && !AtMainMenu();
		}

		// What friends know us by before any character is loaded: the ini's name, else Steam's.
		std::string OurName()
		{
			return NameChoice::Choose(NameChoice::WantsCharacter(Config::Get().playerName) ? std::string{} : Config::Get().playerName, {}, Steam::PersonaName());
		}

		std::string OurGame()
		{
			const auto game = Startup::GetGameVersion();
			return game != StartupCheck::GAME ? StartupCheck::Name(game) : std::string{};
		}

		PartyRoom::Me OurMe()
		{
			PartyRoom::Me me;
			me.pick = choice.pick;
			if (choice.pick == Pick::kSave) {
				me.character = choice.save.name;
				me.level = static_cast<std::uint16_t>((std::min<std::uint32_t>)(choice.save.level, 0xFFFF));
			}
			me.stage = stage;
			return me;
		}

		Stage StageNow()
		{
			if (!left) {
				return Stage::kMenu;
			}
			if (!InGame()) {
				return Stage::kLoading;
			}
			if (!Story::InOpening()) {
				return Stage::kWorld;
			}
			if (Story::OutOfPod()) {
				return Stage::kWoke;
			}
			constexpr std::array<std::uint32_t, 3> VAULT{ Story::VAULT_111, 0x000CA260, 0x000D393F };  // as it is, before the bombs, and the pod's first waking
			const auto cell = RE::PlayerCharacter::GetSingleton()->GetParentCell();
			return std::ranges::contains(VAULT, cell->GetFormID()) ? Stage::kPod : Stage::kBefore;
		}

		void TellMe()
		{
			const auto me = OurMe();
			if (hosting) {
				hosting->With([&](PartyRoom::Host& a_room) { a_room.SetMe(me); });
			}
			if (guest && guest->link && guest->room.Now() == Guest::State::kIn && (!guest->sentAny || guest->sent != me)) {
				guest->link->Send(PartyRoom::Encode(me), true);
				guest->sent = me;
				guest->sentAny = true;
			}
		}

		PartyRoom::List ListNow()
		{
			if (hosting) {
				return hosting->With([](PartyRoom::Host& a_room) { return a_room.See(); });
			}
			return guest ? guest->room.See() : PartyRoom::List{};
		}

		// Loads what our player picked. "" or why not.
		std::string Load(PartyRoom::Opening a_opening)
		{
			if (choice.pick == Pick::kSave) {
				if (!SaveList::Loadable(choice.save.file)) {
					return Text::Get("room.err_load");
				}
				NewGame::Cancel();
				ConsoleQueue::Run("load " + choice.save.file);
			} else if (const auto why = NewGame::Start(a_opening == PartyRoom::Opening::kVault); !why.empty()) {
				REX::WARN("Party: a new game can't be started: {}", why);
				return Text::Get("room.err_new_game");
			}
			left = true;
			leftMenu = false;
			leftAt = Clock::now();
			firstOutTold = false;
			++ownSerial;
			if (UiPanel::Showing()) {
				UiPanel::Close();
			}
			return {};
		}

		void DropGuest()
		{
			if (guest) {
				guest.reset();  // its connection ends in its destructor
				++ownSerial;
			}
		}

		void Reset()
		{
			choice = {};
			left = false;
			leftMenu = false;
			stage = Stage::kMenu;
			news = {};
			++ownSerial;
		}

		// Our own party's end, without waiting for its goodbyes.
		void CloseOurs(bool a_open)
		{
			if (hosting) {
				letIns = hosting->With([](PartyRoom::Host& a_room) { return a_room.LetIns(); });
				hosting->Close(a_open);
				closing = std::move(hosting);
			}
		}

		// The guest's own start: the session is pointed at the host, and our game loads.
		std::string Follow()
		{
			const auto went = guest->room.Went();
			const auto opening = went ? went->opening : guest->room.See().opening;
			if (const auto why = Load(opening); !why.empty()) {
				return why;
			}
			Session::JoinFromParty(guest->address, went ? went->password : std::string{});
			REX::INFO("Party: our game loads ({}), to join the host's", choice.pick == Pick::kNew ? "a new character" : "a saved character");
			return {};
		}

		void GuestFrame()
		{
			if (!guest) {
				return;
			}
			const auto before = guest->room.Now();
			if (guest->link) {
				bool lost = false;
				for (const auto& event : guest->link->Poll()) {
					switch (event.type) {
					case ClientConnection::Event::Type::kConnected:
						guest->link->Send(PartyRoom::Encode(PartyRoom::Hello{ .game = OurGame(), .name = OurName(), .identity = Session::OurPlayerId() }), true);
						break;
					case ClientConnection::Event::Type::kPacket:
						guest->answered = true;
						guest->room.Heard(event.data);
						break;
					case ClientConnection::Event::Type::kDisconnected:
						lost = true;
						break;
					}
				}
				if (!guest->answered && Clock::now() - guest->since >= ANSWER_WITHIN) {
					lost = true;
				}
				if (lost) {
					guest->room.Lost();
				}
				const auto now = guest->room.Now();
				if (lost || now == Guest::State::kPlaying || now == Guest::State::kRefused || now == Guest::State::kOver) {
					guest->link.reset();
					++ownSerial;
				}
			}
			if (guest->opensAt && Clock::now() >= *guest->opensAt) {
				guest->opensAt.reset();
				Session::RetryNow();
			}
			const auto now = guest->room.Now();
			if (now != before) {
				REX::INFO("Party: {}", now == Guest::State::kIn ? "in the host's party" : now == Guest::State::kWaiting ? "the host is asked to let us in" : now == Guest::State::kPlaying ? "the host's world is open" : now == Guest::State::kRefused ? "not let in" : now == Guest::State::kOver ? "over" : "connecting");
				if (left && now == Guest::State::kPlaying) {
					guest->opensAt = Clock::now() + HOST_OPENS_IN;
				}
				if (left && now == Guest::State::kOver) {
					Hud::Notify(Text::Get("room.over_hud"));
					Session::Leave();
				}
				if (now == Guest::State::kRefused || now == Guest::State::kOver) {
					Steam::Leave();
				}
			}
			// The host started, and we had picked: we go with the others.
			if (!left && now == Guest::State::kIn && guest->room.Went() && choice.pick != Pick::kNone) {
				if (const auto why = Follow(); !why.empty()) {
					choice = {};  // picked again, or another
					++ownSerial;
				}
			}
		}

		// Our own progress, and the friends' as far as it helps our player.
		void ProgressFrame(Clock::time_point a_now)
		{
			if (a_now < nextLook) {
				return;
			}
			nextLook = a_now + LOOK_EVERY;
			if (role == Role::kNone) {
				return;
			}
			if (left) {
				if (!leftMenu) {
					leftMenu = !AtMainMenu();
					if (!leftMenu && a_now - leftAt >= LEAVE_MENU_WITHIN) {
						REX::WARN("Party: the load didn't start");
						left = false;
						choice = {};
						++ownSerial;
					}
				} else if (AtMainMenu()) {
					REX::INFO("Party: back at the main menu; the party is over");
					if (role == Role::kGuest && Session::GetStatus().localId != 0) {
						// In the host's session already, which waits for the next save as it does for anyone who joined in the world.
						DropGuest();
						role = Role::kNone;
						Reset();
						return;
					}
					if (role == Role::kGuest) {
						Session::Leave();
					}
					Leave();
					return;
				}
			}
			if (const auto now = StageNow(); now != stage) {
				stage = now;
				++ownSerial;
			}
			TellMe();
			if (!hosting && !(guest && guest->link)) {
				return;
			}
			const auto list = ListNow();
			for (const auto& item : news.Look(list)) {
				if (stage >= Stage::kBefore) {
					const auto key = item.stage == Stage::kPod ? "room.news_pod" : item.stage == Stage::kWoke ? "room.news_woke" : "room.news_world";
					Hud::Notify(Text::Format(key, { { "player", item.player } }));
				}
			}
			// Out before the host: the vault is still our own.
			if (stage == Stage::kWoke && guest && !std::exchange(firstOutTold, true)) {
				Hud::Notify(Text::Format("room.first_out", { { "player", list.members.empty() ? std::string{} : list.members.front().name } }));
			}
		}
	}

	std::string Open()
	{
		if (role == Role::kHost) {
			return {};
		}
		if (!AtMainMenu()) {
			return Text::Get("room.err_not_menu");
		}
		Leave();
		if (closing) {
			closing.reset();  // waits for its last words, a fraction of a second: the port is its until then
		}
		const auto& settings = Config::Get();
		const bool  steam = Session::GetStatus().steam;
		const auto  allowed = AddressAllowList::Parse(settings.allowedAddresses);
		if (!allowed.Usable()) {
			return Text::Get("host.err_allowed");
		}
		std::vector<std::unique_ptr<ServerTransport>> transports;
		if (steam) {
			transports.push_back(std::make_unique<SteamServerTransport>(PartyRoom::MAX_PEERS));
		}
		if (!steam || settings.directJoin) {
			std::string error;
			auto        udp = EnetServerTransport::Create(settings.port, PartyRoom::MAX_PEERS, false, error);
			if (udp) {
				udp->SetAllowList(allowed, [](std::string_view a_line) { REX::INFO("Party: {}", a_line); });
				transports.push_back(std::move(udp));
			} else {
				REX::WARN("Party: no joins by address: {}", error);
				if (!steam) {
					return Text::Format("host.err_port", { { "port", settings.port } });
				}
			}
		}
		auto bans = std::make_shared<BanList>();
		if (const auto folder = Identity::DataFolder()) {
			if (const auto why = bans->Load(*folder / (settings.devChannel ? "F4Multiplayer.dev.bans" : "F4Multiplayer.bans")); !why.empty()) {
				REX::WARN("Party: {}", why);
			}
		}
		hosting = std::make_unique<Hosting>(
			PartyRoom::Host{ OurName(), OurGame(), [bans](std::uint64_t a_identity, std::uint64_t a_account) { return bans->Find(a_account, a_identity) != nullptr; } }, std::move(transports));
		role = Role::kHost;
		Reset();
		letIns.clear();
		hosting->With([](PartyRoom::Host& a_room) { a_room.SetOpening(openingAsked); });
		if (steam) {
			Steam::StartHosting(PartyRoom::MAX_MEMBERS, settings.forceSteamRelay);
		}
		REX::INFO("Party: opened ({})", steam ? settings.directJoin ? "steam and by address" : "steam" : "udp");
		return {};
	}

	void Join(std::string a_address)
	{
		if (role == Role::kGuest && guest && guest->address == a_address && guest->link) {
			return;  // on the way there already
		}
		const auto host = SteamTransport::ParseAddress(a_address);
		// Not Leave: Steam's lobby we just entered is the host's.
		CloseOurs(false);
		DropGuest();
		hostWhenIn = false;
		Reset();
		role = Role::kGuest;
		guesting = true;
		guest = std::make_unique<Guesting_>();
		guest->address = std::move(a_address);
		if (host != 0) {
			if (!Steam::Reach(host, Config::Get().forceSteamRelay)) {
				guest->room.Lost();
				Hud::Notify(Text::Get("session.no_relay"));
				return;
			}
			guest->link = std::make_unique<SteamClient>();
		} else {
			guest->link = std::make_unique<NetClient>();
		}
		guest->link->Connect(guest->address, Config::Get().port);
		REX::INFO("Party: to a friend's ({})", host != 0 ? "steam" : "udp");
	}

	void Leave()
	{
		if (role == Role::kNone) {
			return;
		}
		REX::INFO("Party: left");
		const bool ours = role == Role::kHost;
		CloseOurs(false);
		letIns.clear();
		DropGuest();
		role = Role::kNone;
		hostWhenIn = false;
		guesting = false;
		Reset();
		NewGame::Cancel();
		if (ours) {
			if (!Session::GetStatus().hosting) {
				Steam::StopHosting();
			}
		} else {
			Steam::Leave();
		}
	}

	void Choose(Choice a_choice)
	{
		if (left) {
			return;
		}
		choice = std::move(a_choice);
		++ownSerial;
		TellMe();
	}

	void SetOpening(PartyRoom::Opening a_opening)
	{
		if (hosting) {
			openingAsked = a_opening;
			hosting->With([&](PartyRoom::Host& a_room) { a_room.SetOpening(a_opening); });
		}
	}

	void Answer(std::uint8_t a_id, bool a_letIn)
	{
		if (hosting) {
			hosting->With([&](PartyRoom::Host& a_room) { a_room.Answer(a_id, a_letIn); });
		}
	}

	void Remove(std::uint8_t a_id)
	{
		if (hosting) {
			hosting->With([&](PartyRoom::Host& a_room) { a_room.Remove(a_id); });
		}
	}

	std::string Start()
	{
		if (choice.pick == Pick::kNone) {
			return Text::Get("room.err_pick");
		}
		if (left || !AtMainMenu()) {
			return {};
		}
		if (role == Role::kGuest) {
			return guest && guest->room.MayStart() ? Follow() : std::string{};
		}
		if (role != Role::kHost || !hosting) {
			return {};
		}
		if (const auto why = Load(ListNow().opening); !why.empty()) {
			return why;
		}
		hostWhenIn = true;
		hosting->With([](PartyRoom::Host& a_room) { a_room.Start(Config::Get().password); });
		REX::INFO("Party: started, {} in it", ListNow().members.size());
		return {};
	}

	View Look()
	{
		View view;
		view.role = role;
		view.choice = choice;
		view.left = left;
		view.list = ListNow();
		if (role == Role::kGuest && guest) {
			view.state = guest->room.Now();
			view.refusal = guest->room.Why();
			view.detail = guest->room.Detail();
			view.noAnswer = !guest->answered;
			view.mayStart = guest->room.MayStart() && !left && choice.pick != Pick::kNone;
			view.hostName = !view.list.members.empty() ? view.list.members.front().name : Steam::NameOf(SteamTransport::ParseAddress(guest->address));
		} else if (role == Role::kHost && hosting) {
			view.waiting = hosting->With([](PartyRoom::Host& a_room) { return a_room.Waiting(); });
			view.mayStart = !left && choice.pick != Pick::kNone;
			view.hostName = view.list.members.empty() ? std::string{} : view.list.members.front().name;
		}
		return view;
	}

	std::uint32_t Serial()
	{
		return ownSerial + (hosting ? hosting->With([](PartyRoom::Host& a_room) { return a_room.Serial(); }) : 0) + (guest ? guest->room.Serial() : 0);
	}

	std::vector<SaveList::Save> Characters()
	{
		const auto folder = Identity::DataFolder();
		if (!folder) {
			return {};
		}
		// Where the game keeps them: a mod manager's profile can have its own folder.
		std::string saves = "Saves\\";
		if (const auto setting = RE::GetINISetting("sLocalSavePath:General"); setting && setting->GetType() == RE::Setting::SETTING_TYPE::kString && !setting->GetString().empty()) {
			saves = setting->GetString();
		}
		return SaveList::Look(folder->parent_path() / saves);
	}

	void Frame()
	{
		if (closing && closing->Closed()) {
			closing.reset();
		}
		GuestFrame();
		ProgressFrame(Clock::now());
	}

	bool HoldsConnection()
	{
		return guest && (guest->opensAt || (guest->link && guest->room.Now() != Guest::State::kPlaying));
	}

	bool Guesting()
	{
		return guesting;
	}

	bool HostsWhenIn()
	{
		return hostWhenIn;
	}

	bool MakeWay()
	{
		CloseOurs(true);
		if (closing && !closing->Closed()) {
			return false;
		}
		closing.reset();
		return true;
	}

	std::vector<PartyRoom::Known> LetIns()
	{
		return letIns;
	}

	void Forget()
	{
		if (role != Role::kNone || hostWhenIn || guesting) {
			Leave();
			hostWhenIn = false;
			guesting = false;
		}
	}

	void Shutdown()
	{
		hosting.reset();
		closing.reset();
		guest.reset();
	}

	std::vector<std::string> Lines()
	{
		std::vector<std::string> lines;
		if (!left || (!hosting && !(guest && guest->link))) {
			return lines;
		}
		const auto list = ListNow();
		for (const auto& member : list.members) {
			if (member.id != list.you) {
				static constexpr std::array KEYS{ "room.stage_menu", "room.stage_loading", "room.stage_before", "room.stage_pod", "room.stage_woke", "room.stage_world" };
				static_assert(KEYS.size() == static_cast<std::size_t>(Stage::kCount));
				lines.push_back(Text::Format("room.member", { { "player", member.name }, { "what", Text::Get(KEYS[static_cast<std::size_t>(member.me.stage)]) } }));
			}
		}
		return lines;
	}

	std::string Describe()
	{
		const auto view = Look();
		std::string members;
		for (const auto& member : view.list.members) {
			members += std::format("{}{}:pick={},stage={}", members.empty() ? "" : " ", member.id, static_cast<int>(member.me.pick), static_cast<int>(member.me.stage));
		}
		return std::format("room: role={} state={} refusal={} link={} opening={} started={} left={} hostWhenIn={} guesting={} waiting={} members=[{}] {}", static_cast<int>(role), static_cast<int>(view.state),
			static_cast<int>(view.refusal), guest ? guest->link != nullptr : hosting != nullptr, static_cast<int>(view.list.opening), view.list.started, left, hostWhenIn, guesting, view.waiting.size(), members, NewGame::Describe());
	}
}
