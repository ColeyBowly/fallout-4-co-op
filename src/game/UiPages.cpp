#include "ModIdentity.h"
#include "game/Clipboard.h"
#include "game/Trades.h"
#include "game/UiPages.h"

#include "BugReport.h"
#include "ReportBundle.h"
#include "ReportSend.h"
#include "net/FriendReports.h"
#include "Config.h"
#include "game/Downed.h"
#include "game/Emotes.h"
#include "game/HostRules.h"
#include "game/Hotkeys.h"
#include "game/Hud.h"
#include "game/GameKeys.h"
#include "game/UiKeyNames.h"
#include "AddressAllowList.h"
#include "game/UiAddressEntry.h"
#include "game/UiPasswordEntry.h"
#include "game/UiSettingsRows.h"
#include "game/UiPanel.h"
#include "game/Voice.h"
#include "game/VoiceSteps.h"
#include "game/VatsTargets.h"
#include "game/WeaponFire.h"
#include "game/OpenMenus.h"
#include "game/Party.h"
#include "game/Puppets.h"
#include "game/RemotePlayers.h"
#include "ChatRules.h"
#include "game/Chat.h"
#include "game/Together.h"
#include "game/UiChatEntry.h"
#include "LocalAddress.h"
#include "GameCheck.h"
#include "Startup.h"
#include "VersionCheck.h"
#include "game/UiMainMenuEntry.h"
#include "net/RoomLink.h"
#include "net/Session.h"
#include "Platform.h"
#include "steam/Steam.h"
#include "steam/SteamTransport.h"
#include "Text.h"
#include "Updater.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>

namespace UiPages
{
	namespace
	{
		constexpr std::size_t MAX_BUTTONS = 4;  // what MessageMenuManager::Create takes
		constexpr auto        HEADER = ModIdentity::NAME;

		// A button and what it does. The action runs on the main thread in Frame, after the box has
		// closed; an empty action just closes the menu.
		struct Button
		{
			std::string           label;
			std::function<void()> action;
			std::string           hint = {};  // the panel shows it while the button is chosen; a box has only its body
			std::string           value = {};  // the panel shows it in a column of its own on the row (a key)
			bool                  listed = false;  // not one of the rows: the panel's list of players presses it (ShowMainPage)
			bool                  dimmed = false;  // the panel shows it greyed out (its action should only draw the page again)
		};

		struct ButtonPress
		{
			std::uint32_t serial;
			std::uint32_t button;
		};

		// The engine calls this with the index of the button pressed, from whichever thread runs the
		// menu; the press waits here for Frame. The engine owns the object (reference counted with
		// the box's data), and a serial tells a stale box's press apart from the current page's.
		class Callback final : public RE::IMessageBoxCallback
		{
		public:
			explicit Callback(std::uint32_t a_serial) :
				serial(a_serial)
			{}

			void operator()(std::uint8_t a_button) override
			{
				std::scoped_lock l{ pressedLock };
				pressed = ButtonPress{ serial, a_button };
			}

			static inline std::mutex           pressedLock;
			static inline std::optional<ButtonPress> pressed;

		private:
			std::uint32_t serial;
		};

		std::uint32_t       serial = 0;
		std::vector<Button> buttons;  // the page showing, by button index
		std::uint32_t       pagesShown = 0;
		std::uint32_t       pressesHandled = 0;
		std::string         notice;    // shown once at the top of the main page (why hosting failed)
		std::string         lastBody;  // the page showing, for Describe
		// The menu key was pressed while the UI was held (a loading screen, a save or load, the moments after; see
		// UiHold): the box is one of the game's menus, and is shown once the UI has settled, from Frame.
		bool                openWaiting = false;
		bool                keyWaiting = false;  // the same for the panel, asked for with the menu key
		bool                updateAsked = false;  // the panel opens on the update's page
		bool                chatAsked = false;  // the panel opens on the chat, not on the main page
		bool                reportAsked = false;  // the panel opens on the page to report a bug
		std::string         typedReport;  // what happened, as typed for a bug report; kept until one is written, never logged
		std::chrono::steady_clock::time_point chatOpened{};
		std::string         typedChat;  // kept when the box is closed without sending; never logged
		std::optional<Together::Choices> togetherAsked;  // the panel opens on the list about this friend, not on the main page
		bool                inPanel = false;  // the pages go to the panel (MPMenu) rather than to message boxes
		std::string         typedPassword;           // the password page's text so far
		// A dialog to type in is showing, with the keys going to it: the password, the address to join, or one to allow.
		enum class Typing
		{
			kNone,
			kPassword,
			kAddress,
			kAllow,
			kChat,
			kReport
		};
		Typing              typing = Typing::kNone;
		std::string         typedAddress;  // the address dialog's text so far: whole in its box, nowhere else, never logged
		std::string         typedAllow;    // the same for an address or range to allow (host controls)
		// The join-by-address page shows the recent addresses whole while its button is held (and for a moment, so a tap shows
		// too), and the allowed addresses' page its list.
		bool                onAddressPage = false;
		bool                onAllowPage = false;
		bool                addressesShown = false;
		std::chrono::steady_clock::time_point addressesShownAt{};
		UiPanel::Page        nextPage;         // what the next page has besides its text and rows, in the panel: Show takes it, panel or not

		// "Join a friend" first asks Steam for the friends' rich presence (a host's names their lobby,
		// and Steam hands it out only once asked), then shows the page when the answers are in or
		// after a moment. Nothing is on screen meanwhile, so the moment is short.
		using Clock = std::chrono::steady_clock;
		constexpr auto PRESENCE_WAIT = 1500ms;
		struct PendingJoin
		{
			std::size_t       page;
			Clock::time_point deadline;
			std::uint32_t     updatesBefore;
			std::size_t       asked;
		};
		std::optional<PendingJoin> pendingJoin;

		// Host controls: a command goes to our own server, and the page after it waits for the server's answer (a new
		// Session::HostControls) or a moment, so it shows what is true. a_done hears the answer (a HUD line saying what
		// happened); nothing is on screen meanwhile, as for the join page.
		constexpr auto HOST_WAIT = 1000ms;
		struct PendingHost
		{
			std::function<void()>                          show;
			std::function<void(const Protocol::HostInfo&)> done;
			Clock::time_point                              deadline;
			std::uint32_t                                  serial;
		};
		std::optional<PendingHost> pendingHost;
		// Players just kicked or banned: their leaving comes a moment after the server's answer, so the player list
		// leaves them out meanwhile. Forgotten when the host controls are opened again from the main page.
		std::vector<std::uint32_t> justRemoved;

		// Names and reject reasons come from other players: the box's text field reads markup, so
		// '<' and '>' and control characters (other than line breaks) are dropped, as the HUD does.
		std::string Clean(std::string_view a_text)
		{
			std::string clean;
			clean.reserve(a_text.size());
			for (const unsigned char c : a_text) {
				if ((c >= 0x20 && c != 0x7F && c != '<' && c != '>') || c == '\n') {
					clean.push_back(static_cast<char>(c));
				}
			}
			return clean;
		}

		bool mainShowing = false;  // the main page is the one showing
		bool                         roomShowing = false;  // the party's page is (net/RoomLink.h)
		std::pair<std::uint32_t, bool> roomDrawn{};        // RoomLink::Serial and whether Steam's lobby was open, as it was drawn
		bool buildersShowing = false;  // the page of who may build is the one showing, in the panel (Host controls)
		std::uint32_t buildersDrawn = 0;  // Session::BuildersSerial as it was drawn
		int listeningFor = -1;     // the Keybinds row waiting for its key
		bool voiceShowing = false;  // the Voice page of Settings is the one showing, in the panel (its mic test lasts as long)
		Clock::time_point nextVoiceDraw{};
		// The pages of a bug report with friends' logs, in the panel: how our own goes, or the question of a friend's (by its
		// number); redrawn as either changes.
		bool              reportShowing = false;
		std::uint64_t     reportAskShowing = 0;
		std::string       reportBody;
		ReportShare::Asker::State reportCollecting{};
		ReportSend::Stage reportStage = ReportSend::Stage::kNone;  // how its sending goes, as that page says it
		// The page of a report being sent, drawn again as that goes on; none while another page shows.
		std::function<void()> sendPage;
		ReportSend::Stage     sendShowing = ReportSend::Stage::kNone;
		Clock::time_point nextReportCheck{};
		std::string       updateBody;  // the update's page as it was drawn, "" while another shows; redrawn as it changes
		Clock::time_point nextUpdateCheck{};
		bool modsShowing = false;  // the Mods page is the one showing, in the panel
		std::string modsBody;      // what it says, to redraw when the host's answer changes that
		Clock::time_point nextModsCheck{};

		void Show(const std::string& a_body, std::vector<Button> a_buttons)
		{
			auto page = std::exchange(nextPage, {});
			mainShowing = false;  // ShowMainPage says so after this
			roomShowing = false;  // ShowRoom says so after this
			buildersShowing = false;  // ShowBuilders says so after this
			listeningFor = -1;    // ShowKeybinds says so after this
			voiceShowing = false; // ShowGroup says so after this
			modsShowing = false;  // ShowMods says so after this
			updateBody.clear();   // ShowUpdate says so after this
			reportShowing = false;  // ShowFriendReport says so after this
			reportAskShowing = 0;   // ShowReportAsk says so after this
			sendPage = {};          // ShowReport says so after this
			// The panel: no limit on buttons, and the first, the page's way back (see ShowPaged), is Esc rather than a row.
			if (inPanel) {
				// A redraw of the same rows in place (the main page as a friend's distance changes) keeps the serial, so a
				// press made as it was drawn still counts: by its place, it means the same button.
				const auto sameRows = [&] {
					if (!page.keepRow || a_buttons.size() != buttons.size()) {
						return false;
					}
					for (std::size_t i = 0; i < buttons.size(); ++i) {
						if (Clean(a_buttons[i].label) != buttons[i].label || a_buttons[i].listed != buttons[i].listed) {
							return false;
						}
					}
					return true;
				}();
				buttons = std::move(a_buttons);
				std::vector<std::string> rows;
				std::vector<std::string> hints;
				std::vector<bool>        dimmed;
				for (std::size_t i = 0; i < buttons.size(); ++i) {
					buttons[i].label = Clean(buttons[i].label);
					if (i > 0 && !buttons[i].listed) {
						// Clean leaves no tab in either, so the movie can split them.
						rows.push_back(buttons[i].value.empty() ? buttons[i].label : buttons[i].label + "\t" + Clean(buttons[i].value));
						hints.push_back(Clean(buttons[i].hint));
						dimmed.push_back(buttons[i].dimmed);
					}
				}
				if (!sameRows) {
					++serial;
				}
				++pagesShown;
				lastBody = Clean(a_body);
				page.serial = serial;
				page.body = lastBody;
				page.rows = std::move(rows);
				page.hints = std::move(hints);
				page.dimmed = std::move(dimmed);
				UiPanel::SetPage(std::move(page));
				UiPanel::CaptureKey(false);
				UiPanel::CaptureText(false);
				typing = Typing::kNone;
				onAddressPage = false;
				onAllowPage = false;
				addressesShown = false;
				return;
			}
			const auto manager = RE::MessageMenuManager::GetSingleton();
			if (!manager) {
				Hud::Notify(Text::Get("menu.unavailable"));
				return;
			}
			if (a_buttons.size() > MAX_BUTTONS) {
				a_buttons.resize(MAX_BUTTONS);
			}
			buttons = std::move(a_buttons);
			for (auto& button : buttons) {
				button.label = Clean(button.label);  // friends' names end up on buttons
			}
			++serial;
			++pagesShown;
			const auto label = [&](std::size_t a_index) -> const char* { return a_index < buttons.size() ? buttons[a_index].label.c_str() : nullptr; };
			const auto body = Clean(a_body);
			lastBody = body;
			// The game's own warning dialog, with our text and buttons. It copies the strings and keeps
			// the callback alive for as long as the box exists.
			manager->Create(HEADER, body.c_str(), new Callback(serial), RE::WARNING_TYPES::kDefault, label(0), label(1), label(2), label(3));
		}

		// The game's message box over the panel, with one button that just closes it: the serial no page ever has, so no press.
		void ShowMain();

		// Over the page showing, in the panel; in a box it's the page itself, the title dropped. The first of a_buttons is the way back.
		void ShowDialog(std::string a_title, const std::string& a_text, std::vector<Button> a_buttons)
		{
			nextPage.dialog = true;
			nextPage.title = Clean(a_title);
			Show(a_text, std::move(a_buttons));
		}

		void Popup(const std::string& a_text)
		{
			if (inPanel) {
				const auto back = [] {
					nextPage.keepRow = true;
					ShowMain();
				};
				ShowDialog(HEADER, a_text, { { Text::Get("menu.back"), back }, { Text::Get("menu.close"), back } });
				return;
			}
			if (const auto manager = RE::MessageMenuManager::GetSingleton()) {
				const auto text = Clean(a_text);
				const auto close = Text::Get("menu.close");
				manager->Create(HEADER, text.c_str(), new Callback(0), RE::WARNING_TYPES::kDefault, close.c_str(), nullptr, nullptr, nullptr);
			}
		}

		void ShowAbout();
		void ShowKeybinds(int a_listening, std::string a_said);
		void ShowJoin(std::size_t a_page);
		void ShowSettings(std::size_t a_page);

		// The way to the join page: ask Steam about the friends first (see PendingJoin).
		void RequestJoin(std::size_t a_page)
		{
			const auto asked = Steam::RefreshFriends();
			if (asked == 0) {
				ShowJoin(a_page);  // nobody online, or no Steam: nothing to wait for
				return;
			}
			// The panel shows the wait; a box can't, and nothing is on screen for the moment.
			if (inPanel) {
				Show(Text::Get("menu.searching"), { { Text::Get("menu.back"), [] {
														 pendingJoin.reset();
														 ShowMain();
													 } } });
			}
			pendingJoin = PendingJoin{ a_page, Clock::now() + PRESENCE_WAIT, Steam::PresenceUpdates(), asked };
		}

		// The first button of every page is the harmless one (Back or Close): the game's back key, Tab,
		// presses the first button of a message box, and a player who leaves this menu the way they
		// leave every other menu must not host, leave or stop hosting by accident (two players did).
		// A list longer than a page: two entries per page with "More" to turn it (three when they all
		// fit on one), and "Back" first. a_page wraps around.
		void ShowPaged(const std::string& a_body, std::vector<Button> a_entries, std::size_t a_page, void (*a_turn)(std::size_t), Button a_back)
		{
			if (inPanel) {  // its list scrolls: every entry on the one page
				a_entries.insert(a_entries.begin(), std::move(a_back));
				Show(a_body, std::move(a_entries));
				return;
			}
			const std::size_t perPage = a_entries.size() > MAX_BUTTONS - 1 ? MAX_BUTTONS - 2 : MAX_BUTTONS - 1;
			const std::size_t pages = (std::max<std::size_t>)(1, (a_entries.size() + perPage - 1) / perPage);
			const std::size_t page = a_page % pages;
			std::vector<Button> shown;
			shown.push_back(std::move(a_back));
			for (std::size_t i = page * perPage; i < a_entries.size() && i < (page + 1) * perPage; ++i) {
				shown.push_back(std::move(a_entries[i]));
			}
			if (pages > 1) {
				shown.push_back({ Text::Format("menu.more", { { "page", page + 1 }, { "pages", pages } }), [=] { a_turn(page + 1); } });
			}
			Show(a_body, std::move(shown));
		}

		std::string OnOff(bool a_on)
		{
			return Text::Get(a_on ? "menu.on" : "menu.off");
		}

		// "Sam's game (Steam)" or "192.168.1.5:7779".
		std::string DescribeAddress(const std::string& a_address)
		{
			if (const auto id = SteamTransport::ParseAddress(a_address)) {
				const auto name = Steam::NameOf(id);
				return name.empty() ? Text::Format("menu.address_steam_unnamed", { { "id", id } }) : Text::Format("menu.address_steam_named", { { "player", name } });
			}
			return UiAddressEntry::Masked(a_address, Config::Get().port);  // an address is never shown whole outside its own box
		}

		std::string StatusBody()
		{
			const auto& settings = Config::Get();
			const auto  status = Session::GetStatus();
			std::string body;
			if (status.hosting) {
				if (!status.steam) {
					body += Text::Format(settings.transport == "enet" ? "menu.hosting_udp" : "menu.hosting_udp_nosteam", { { "port", settings.port } });
				} else if (Steam::LobbyOpen()) {
					body += Text::Get("menu.hosting_steam");
				} else {
					body += Text::Get("menu.hosting_steam_opening");
				}
				if (status.link != Session::Status::Link::kJoined) {
					body += "\n" + Text::Get("menu.own_game_connecting");
				}
			} else {
				switch (status.link) {
				case Session::Status::Link::kNone:
					body += Text::Get(status.hostWaiting ? "menu.host_waiting" : "menu.not_in_session");
					break;
				case Session::Status::Link::kConnecting:
					body += Text::Format(status.inWorld ? "menu.connecting" : "menu.join_waiting", { { "address", DescribeAddress(status.address) } });
					if (!status.rejectReason.empty()) {
						body += "\n" + Text::Format(status.retrySoon ? "menu.refused_soon" : "menu.refused_later", { { "reason", Text::Reject(status.rejectReason) } });
					} else if (status.failure != Session::Status::Failure::kNone) {
						std::string_view host;
						std::uint16_t    port = settings.port;
						static_cast<void>(UiAddressEntry::Split(status.address, host, port, settings.port));
						body += "\n" + Text::Format(status.failure == Session::Status::Failure::kBadName ? "session.bad_name" : "session.no_answer", { { "port", port } });
					}
					break;
				case Session::Status::Link::kConnected:
					body += Text::Format("menu.connected", { { "address", DescribeAddress(status.address) } });
					break;
				case Session::Status::Link::kJoined:
					body += Text::Format("menu.in_session", { { "address", DescribeAddress(status.address) } });
					if (const auto ping = Party::RoundTripMs()) {
						body += " (" + Text::Format("party.ping_info", { { "ms", ping } }) + ")";
					}
					break;
				}
			}
			// The panel lists them beside its rows (PanelPlayersList), and keeps this to a line.
			const auto players = Party::PlayerLines();
			if (status.link == Session::Status::Link::kJoined && !inPanel) {
				body += players.empty() ? "\n" + Text::Get("menu.nobody_else") : "\n" + Text::Format("menu.with_you", { { "n", players.size() } });
				for (const auto& line : players) {
					body += "\n" + line;
				}
				// The host's rules for being down, when they are not the defaults.
				if (const auto rules = HostRules::Summary(HostRules::Get()); HostRules::InSession() && !rules.empty()) {
					body += "\n" + rules;
				}
			}
			return body;
		}

		// The list beside the main page's rows, while in a session: the players, or that there are none, and the host's rules.
		std::vector<std::string> PanelPlayersList()
		{
			std::vector<std::string> rows;
			if (Session::GetStatus().link != Session::Status::Link::kJoined) {
				return RoomLink::Lines();  // those we started with from the main menu, while everyone loads or plays the beginning
			}
			rows = Party::PanelPlayers();
			if (rows.empty()) {
				rows.push_back(Text::Get("menu.nobody_else"));
			}
			if (const auto rules = HostRules::Summary(HostRules::Get()); HostRules::InSession() && !rules.empty()) {
				rows.push_back(rules);
			}
			return rows;
		}

		// What our player gave a friend whose game hasn't taken it yet (Trades): the row that takes it back.
		std::string TakeBackRow(std::uint32_t a_friend, std::size_t a_n)
		{
			auto name = Trades::NameOf(a_friend);
			if (name.empty()) {
				name = Text::Get("trade.friend_gone");
			}
			return Text::Format("menu.take_back", { { "player", name }, { "n", a_n } });
		}

		// What the main page says, to redraw it when that changes.
		std::string MainPageNow()
		{
			auto now = StatusBody() + "\n" + BugReport::ReadyFile();
			for (const auto& row : PanelPlayersList()) {
				now += "\n" + row;
			}
			for (const auto& [id, n] : Trades::Waits()) {
				now += "\n" + TakeBackRow(id, n);
			}
			// A friend's question for our log, and ours on its way, each have a row.
			const auto question = FriendReports::Waiting();
			return now + std::format("\n{} {} {}", question ? question->serial : 0, FriendReports::Sending(), Updater::Offers());
		}

		void Host()
		{
			std::string failed;
			// Remembered (bHost = true in the ini, so the next launch hosts again) only once our own game is in the session:
			// a start that crashes must not host again at every launch (Session::StartHosting).
			if (const auto error = Session::StartHosting(true); !error.empty()) {
				failed = Text::Format("menu.host_failed", { { "error", error } });
				if (!inPanel) {
					notice = failed;
				}
			} else {
				Config::Mutable().host = true;  // as bHost would at startup, for this launch: hosting follows a character change
				if (Session::AsksToGoBack()) {
					return;  // the menu closes, so the question (an earlier save, or more quests) can be put up
				}
			}
			nextPage.keepRow = inPanel;
			ShowMain();
			if (inPanel && !failed.empty()) {
				Popup(failed);  // the panel's text is one line of status
			}
		}

		void StopHosting()
		{
			Session::StopHosting();
			Config::Mutable().host = false;
			Config::Write("bHost", "false");
			ShowMain();
		}

		// Our mods compared with the host's (Session::HostMods), a page of names at a time (ModDiff::Pages). "Back"
		// first; "Ask the host again" while in the session; "More" to turn the page.
		void ShowMods(std::size_t a_page)
		{
			const auto diff = Session::HostMods();
			if (!diff) {
				ShowMain();  // gone meanwhile (another server, or let in with the host's load order)
				return;
			}
			// The panel scrolls: everything on one page, and asking the host again stays on it until the answer redraws it.
			constexpr std::size_t ALL_NAMES = 1'000'000;
			const auto  pages = inPanel ? ModDiff::Pages(*diff, ALL_NAMES) : ModDiff::Pages(*diff);
			const auto  page = a_page % pages.size();
			std::vector<Button> choices;
			choices.push_back({ Text::Get("menu.back"), ShowMain });
			if (Session::GetStatus().link == Session::Status::Link::kJoined && !Session::GetStatus().hosting) {
				choices.push_back({ Text::Get("menu.mods_ask"), [page] {
									   Session::AskHostMods();
									   if (inPanel) {
										   nextPage.keepRow = true;
										   ShowMods(page);
									   }
								   } });
			}
			if (pages.size() > 1) {
				choices.push_back({ Text::Format("menu.more", { { "page", page + 1 }, { "pages", pages.size() } }), [=] { ShowMods(page + 1); } });
			}
			Show(pages[page], std::move(choices));
			modsShowing = inPanel;
			modsBody = pages[page];
		}

		// --- Host controls (while hosting): kick, ban and unban players, lock the session, set or remove the password. Each
		// goes to our own server (Session::SendHostCommand), which takes them from the host's game only.

		void ShowHostControls(std::size_t a_page);
		void ShowPasswordPage();
		void ShowHostPlayers(std::size_t a_page);
		void ShowBans(std::size_t a_page);
		void ShowJoinWaiting(std::size_t a_page);
		void ShowBuilders(std::size_t a_page);
		const UiSettingsRows::Row& WhoBuildsRow();
		const UiSettingsRows::Row& FriendlyFireRow();
		void ChooseValue(const UiSettingsRows::Row& a_row, std::string_view a_value);

		// Sends a_command, then shows a_show once the server has answered (a_done hears the answer first), or after a
		// moment without one. Not hosting any more: the main page.
		void HostDo(const Protocol::HostCommand& a_command, std::function<void()> a_show, std::function<void(const Protocol::HostInfo&)> a_done = {})
		{
			if (!Session::SendHostCommand(a_command)) {
				ShowMain();
				return;
			}
			pendingHost = PendingHost{ std::move(a_show), std::move(a_done), Clock::now() + HOST_WAIT, Session::HostControlsSerial() };
		}

		// What the HUD says of a command's answer: a_doneKey (with a_args) when it went through, else why not.
		void SayResult(const Protocol::HostInfo& a_info, const char* a_doneKey, std::initializer_list<Text::Arg> a_args)
		{
			switch (a_info.result) {
			case Protocol::HostResult::kDone:
				if (a_doneKey) {
					Hud::Notify(Text::Format(a_doneKey, a_args));
				}
				break;
			case Protocol::HostResult::kNotSaved:
				Hud::Notify(Text::Get("menu.hc_not_saved"));
				break;
			case Protocol::HostResult::kNoIdentity:
				Hud::Notify(Text::Format("menu.hc_no_identity", a_args));
				break;
			case Protocol::HostResult::kNoSuchPlayer:
				Hud::Notify(Text::Get("menu.hc_gone"));
				break;
			default:
				break;
			}
		}

		// "Password: k7m2qp9x ..." or "No password ...": the password is the ini's (the server only says one is set).
		std::string PasswordLine(const Protocol::HostInfo& a_info)
		{
			const auto& password = Config::Get().password;
			if (!a_info.password) {
				return Text::Get("menu.hc_no_password");
			}
			if (inPanel) {
				return Text::Get("menu.pw_line");  // shown only when asked for (ShowPasswordPage)
			}
			return Text::Format("menu.hc_password", { { "password", password.empty() ? std::string{ "?" } : password } });
		}

		// A made-up password (the box can't take typing): eight letters and digits that can't be mistaken for each other.
		std::string NewPassword()
		{
			static constexpr std::string_view LETTERS = "abcdefghjkmnpqrstuvwxyz23456789";
			std::random_device                rd;
			std::string                       password;
			for (int i = 0; i < 8; ++i) {
				password += LETTERS[rd() % LETTERS.size()];
			}
			return password;
		}

		// The password the host chose, for the ini (read at the next start) and the server (for the next join).
		void SetPassword(const std::string& a_password)
		{
			Config::Mutable().password = a_password;
			Config::Write("sPassword", a_password);
			HostDo({ Protocol::HostAction::kSetPassword, 0, 0, a_password }, [] {
				if (inPanel) {
					ShowPasswordPage();
				} else {
					ShowHostControls(0);
				}
			});
		}

		// What the host controls say of joining by address, when the port is open: where, and that there is no password.
		std::string DirectLine(const Protocol::HostInfo& a_info)
		{
			const auto& settings = Config::Get();
			const auto  address = LocalAddress::Default();
			auto        line = address.empty() ? Text::Format("menu.hosting_direct_noaddr", { { "port", settings.port } }) :
			                                     Text::Format("menu.hosting_direct", { { "address", address }, { "port", settings.port } });
			if (!a_info.password) {
				line += " " + Text::Get("menu.direct_no_password");
			}
			return line;
		}

		// Joins by address on or off from the host controls, after a word on what it means. With no password, one is made up
		// and the server has it before the port opens, so nobody gets in without one. Going off drops only those who came in
		// by address.
		void ShowDirectConfirm(bool a_on)
		{
			const Button back{ Text::Get("menu.back"), [] { ShowHostControls(0); } };
			if (!a_on) {
				Show(Text::Get("menu.direct_off_confirm"), { back, { Text::Get("menu.direct_turn_off"), [] {
																	  (void)Session::SetDirectJoin(false);  // a failure is logged there, and the page shows the state it left
																	  ShowHostControls(0);
																  } } });
				return;
			}
			const auto open = [] {
				if (!Session::SetDirectJoin(true).empty()) {
					Show(Text::Get("session.direct_failed"), { { Text::Get("menu.back"), [] { ShowHostControls(0); } } });
					return;
				}
				ShowHostControls(0);
			};
			Show(Text::Format("menu.direct_confirm", { { "port", Config::Get().port } }), { back, { Text::Get("menu.direct_turn_on"), [open] {
																								 if (!Config::Get().password.empty()) {
																									 open();
																									 return;
																								 }
																								 const auto made = NewPassword();
																								 Config::Mutable().password = made;
																								 Config::Write("sPassword", made);
																								 HostDo({ Protocol::HostAction::kSetPassword, 0, 0, made }, open);
																							 } } });
		}

		// Back to where the password page was opened from.
		void LeavePasswordPage()
		{
			if (Session::GetStatus().hosting) {
				ShowHostControls(0);
			} else {
				nextPage.keepRow = true;
				ShowSettings(0);
			}
		}

		void SavePassword(const std::string& a_password)
		{
			if (Session::GetStatus().hosting) {
				SetPassword(a_password);
			} else {
				// A join by address the host refused for the password: the typed one is that join's alone, kept in memory (our own
				// host password, sPassword, is never answered to a server someone else runs). Otherwise it is sPassword, ours for
				// hosting and for Steam friends' sessions.
				const bool joining = Session::GetStatus().link == Session::Status::Link::kConnecting;
				if (!joining || !Session::SetJoinPassword(a_password)) {
					Config::Mutable().password = a_password;
					Config::Write("sPassword", a_password);
				}
				// A join the host refused for the password tries again with the new one at once.
				if (joining) {
					Session::RetryNow();
				}
				ShowPasswordPage();
			}
		}

		// The dialog to type one in: what's typed shows as it comes.
		void ShowPasswordInput()
		{
			std::vector<Button> rows{ { Text::Get("menu.back"), ShowPasswordPage } };
			rows.push_back({ Text::Get("menu.pw_save"), [] {
								if (typedPassword.empty()) {
									nextPage.keepRow = true;
									ShowPasswordInput();
								} else {
									SavePassword(typedPassword);
								}
							} });
			// For a gamepad, which can't type: it goes in the box, and the row chosen goes back to Save.
			rows.push_back({ Text::Get("menu.pw_make_up"), [] {
								typedPassword = NewPassword();
								ShowPasswordInput();
							} });
			nextPage.input = true;
			nextPage.inputText = typedPassword;
			ShowDialog(Text::Get("menu.hc_password_button"), Text::Get("menu.pw_save_hint"), std::move(rows));
			typing = Typing::kPassword;
			UiPanel::CaptureText(true);
		}

		// The password is for hosting and for joining alike: the ini has one.
		void ShowPasswordPage()
		{
			const bool          any = !Config::Get().password.empty();
			std::vector<Button> rows{ { Text::Get("menu.back"), LeavePasswordPage } };
			if (any) {
				rows.push_back({ Text::Get("menu.pw_view"), [] {
									ShowDialog(Text::Get("menu.hc_password_button"), Config::Get().password,
										{ { Text::Get("menu.back"), ShowPasswordPage }, { Text::Get("menu.close"), ShowPasswordPage } });
									lastBody = {};  // not for the dev channel's report (Describe)
								},
					Text::Get("menu.pw_view_hint") });
			}
			rows.push_back({ Text::Get(any ? "menu.pw_change" : "menu.pw_set"), [] {
								typedPassword.clear();
								ShowPasswordInput();
							},
				Text::Get("menu.pw_setting_hint") });
			if (any) {
				rows.push_back({ Text::Get("menu.pw_remove"), [] {
									ShowDialog(Text::Get("menu.pw_remove"), Text::Get("menu.pw_remove_ask"),
										{ { Text::Get("menu.back"), ShowPasswordPage }, { Text::Get("menu.pw_remove"), [] { SavePassword({}); } }, { Text::Get("menu.back"), ShowPasswordPage } });
								},
					Text::Get("menu.hc_no_password") });
			}
			Show({}, std::move(rows));
		}

		void ShowHostPassword()
		{
			if (inPanel) {
				ShowPasswordPage();
				return;
			}
			const auto info = Session::HostControls();
			if (!info) {
				ShowHostControls(0);
				return;
			}
			const auto body = PasswordLine(*info) + "\n" + Text::Get("menu.hc_password_page") + "\n" + Text::Get("menu.settings_saved");
			std::vector<Button> choices{ { Text::Get("menu.back"), [] { ShowHostControls(0); } }, { Text::Get("menu.hc_new_password"), [] { SetPassword(NewPassword()); } } };
			if (info->password) {
				choices.push_back({ Text::Get("menu.hc_remove_password"), [] { SetPassword({}); } });
			}
			Show(body, std::move(choices));
		}

		// The action that kicks or bans a player, then shows a_after.
		std::function<void()> RemovePlayer(std::uint32_t a_id, const std::string& a_name, bool a_ban, std::function<void()> a_after)
		{
			return [a_id, a_name, a_ban, a_after] {
				HostDo({ a_ban ? Protocol::HostAction::kBan : Protocol::HostAction::kKick, a_id }, a_after,
					[a_id, a_name, a_ban](const Protocol::HostInfo& a_info) {
						if (a_info.result == Protocol::HostResult::kDone || a_info.result == Protocol::HostResult::kNotSaved ||
							a_info.result == Protocol::HostResult::kNoIdentity) {
							justRemoved.push_back(a_id);
						}
						SayResult(a_info, a_ban ? "menu.hc_banned_hud" : "menu.hc_kicked", { { "player", a_name } });
					});
			};
		}

		// A player chosen in the panel's list: what can be done with them.
		void ShowPlayer(std::uint32_t a_id)
		{
			const auto name = RemotePlayers::NameOf(a_id);
			const auto line = Party::PlayerLine(a_id);
			if (name.empty() || line.empty()) {
				ShowMain();  // gone meanwhile
				return;
			}
			auto problem = Party::TeleportProblem();
			std::vector<Button> rows{ { Text::Get("menu.back"), ShowMain },
				{ Text::Format("menu.teleport_to", { { "player", name } }), [a_id] { Party::TeleportTo(a_id); }, std::move(problem) } };
			if (Session::GetStatus().hosting) {
				// What each does, as the Kick or ban page says it.
				rows.push_back({ Text::Format("menu.hc_kick", { { "player", name } }), RemovePlayer(a_id, name, false, ShowMain), Text::Get("menu.hc_kick_hint") });
				rows.push_back({ Text::Format("menu.hc_ban", { { "player", name } }), RemovePlayer(a_id, name, true, ShowMain), Text::Get("menu.hc_ban_hint") });
			}
			nextPage.header = Party::PanelPlayer(a_id);
			Show({}, std::move(rows));
		}

		// One player: kick or ban them.
		void ShowHostPlayer(std::uint32_t a_id)
		{
			const auto name = RemotePlayers::NameOf(a_id);
			if (name.empty() || std::ranges::contains(justRemoved, a_id)) {
				ShowHostPlayers(0);  // gone meanwhile
				return;
			}
			const auto removed = [a_id, name](bool a_ban) { return RemovePlayer(a_id, name, a_ban, [] { ShowHostPlayers(0); }); };
			Show(name + "\n" + Text::Get("menu.hc_kick_hint") + "\n" + Text::Get("menu.hc_ban_hint"),
				{ { Text::Get("menu.back"), [] { ShowHostPlayers(0); } }, { Text::Format("menu.hc_kick", { { "player", name } }), removed(false) },
					{ Text::Format("menu.hc_ban", { { "player", name } }), removed(true) } });
		}

		// Everyone else in the session, a button each.
		void ShowHostPlayers(std::size_t a_page)
		{
			std::string         body = Text::Get("menu.hc_pick_player");
			std::vector<Button> entries;
			for (const auto& player : RemotePlayers::List()) {
				if (std::ranges::contains(justRemoved, player.id)) {
					continue;
				}
				if (!inPanel) {
					body += "\n" + player.name;  // the panel has room for them on its rows alone
				}
				entries.push_back({ player.name, [id = player.id] { ShowHostPlayer(id); } });
			}
			if (entries.empty()) {
				Show(Text::Get("menu.hc_nobody"), { { Text::Get("menu.back"), [] { ShowHostControls(0); } } });
				return;
			}
			ShowPaged(body, std::move(entries), a_page, ShowHostPlayers, { Text::Get("menu.back"), [] { ShowHostControls(0); } });
		}

		// "Sam (~3fa2c1)" while the server that banned them runs, "~3fa2c1, banned 2026-10-18" after.
		std::string BanLabel(const Protocol::HostInfo::Ban& a_ban)
		{
			if (!a_ban.name.empty()) {
				return Text::Format("menu.hc_ban_named", { { "player", a_ban.name }, { "alias", a_ban.alias } });
			}
			const std::chrono::year_month_day day{ std::chrono::floor<std::chrono::days>(std::chrono::sys_seconds{ std::chrono::seconds{ a_ban.bannedAt } }) };
			const auto date = std::format("{:04}-{:02}-{:02}", static_cast<int>(day.year()), static_cast<unsigned>(day.month()), static_cast<unsigned>(day.day()));
			return Text::Format("menu.hc_ban_unnamed", { { "alias", a_ban.alias }, { "date", date } });
		}

		// The bans, newest first: pressing one lifts it.
		void ShowBans(std::size_t a_page)
		{
			const auto info = Session::HostControls();
			if (!info) {
				ShowHostControls(0);
				return;
			}
			if (info->list.empty()) {
				Show(Text::Get("menu.hc_no_bans"), { { Text::Get("menu.back"), [] { ShowHostControls(0); } } });
				return;
			}
			std::string         body = Text::Format("menu.hc_bans_page", { { "n", info->bans } });
			std::vector<Button> entries;
			for (const auto& ban : info->list) {
				const auto label = BanLabel(ban);
				if (!inPanel) {
					body += "\n" + label;  // the panel has room for them on its rows alone
				}
				entries.push_back({ Text::Format("menu.hc_unban", { { "who", label } }), [id = ban.id, label] {
									   HostDo({ Protocol::HostAction::kUnban, 0, id }, [] { ShowBans(0); },
										   [label](const Protocol::HostInfo& a_info) { SayResult(a_info, "menu.hc_unbanned", { { "who", label } }); });
								   } });
			}
			if (info->list.size() > 1) {
				entries.push_back({ Text::Get("menu.hc_unban_all"), [] {
									   HostDo({ Protocol::HostAction::kUnban, 0, 0 }, [] { ShowHostControls(0); },
										   [](const Protocol::HostInfo& a_info) { SayResult(a_info, nullptr, {}); });
								   } });
			}
			ShowPaged(body, std::move(entries), a_page, ShowBans, { Text::Get("menu.back"), [] { ShowHostControls(0); } });
		}

		// One joiner by address who waits for the host: let in, or turned away (the server tells them).
		void ShowJoinAsk(std::uint32_t a_id, const std::string& a_name)
		{
			const auto answer = [a_id](Protocol::HostAction a_action) {
				return [a_id, a_action] { HostDo({ a_action, a_id }, [] { ShowJoinWaiting(0); }); };
			};
			Show(Text::Format("menu.join_ask", { { "name", a_name } }),
				{ { Text::Get("menu.back"), [] { ShowJoinWaiting(0); } }, { Text::Format("menu.join_let_in", { { "name", a_name } }), answer(Protocol::HostAction::kAdmit) },
					{ Text::Format("menu.join_refuse", { { "name", a_name } }), answer(Protocol::HostAction::kRefuse) } });
		}

		// The joiners by address who wait for the host's word, a button each.
		void ShowJoinWaiting(std::size_t a_page)
		{
			const auto info = Session::HostControls();
			if (!info || info->waiting.empty()) {
				Show(Text::Get("menu.join_nobody"), { { Text::Get("menu.back"), [] { ShowHostControls(0); } } });
				return;
			}
			std::vector<Button> entries;
			std::string         body = Text::Get("menu.join_pick");
			for (const auto& waiting : info->waiting) {
				if (!inPanel) {
					body += "\n" + waiting.name;
				}
				entries.push_back({ waiting.name, [id = waiting.id, name = waiting.name] { ShowJoinAsk(id, name); } });
			}
			ShowPaged(body, std::move(entries), a_page, ShowJoinWaiting, { Text::Get("menu.back"), [] { ShowHostControls(0); } });
		}

		// --- The allowed addresses (sAllowedAddresses, common/AddressAllowList.h): who may join by address. Kept in the ini,
		// and our server takes each change for its next connection (Session::SetAllowedAddresses), with nothing sent to it
		// over the network. Shown masked except while the show button is held, as the recent addresses to join are; typed
		// in a dialog of their own (digits, dots and one /).

		AddressAllowList AllowList()
		{
			return AddressAllowList::Parse(Config::Get().allowedAddresses);
		}

		// "255.255.255.255/32" at most.
		constexpr std::size_t MAX_ALLOW_TYPED = 18;

		bool AddAllowTyped(std::string& a_typed, std::uint32_t a_character)
		{
			if (!((a_character >= '0' && a_character <= '9') || a_character == '.' || a_character == '/') || a_typed.size() >= MAX_ALLOW_TYPED) {
				return false;
			}
			a_typed.push_back(static_cast<char>(a_character));
			return true;
		}

		void ShowAllowPage(std::size_t a_page, bool a_reveal);

		void ShowAllowList(std::size_t a_page)
		{
			ShowAllowPage(a_page, false);
		}

		// The list off, or its last entry taken off (the same): every address can join again, so it is asked first.
		void ShowAllowOffConfirm()
		{
			Show(Text::Get("menu.allow_off_confirm"), { { Text::Get("menu.back"), [] { ShowAllowList(0); } }, { Text::Get("menu.allow_off_button"), [] {
																						Session::SetAllowedAddresses({});
																						ShowAllowList(0);
																					} } });
		}

		// The dialog to type an address or a range in: the whole of it shows, as it comes.
		void ShowAllowInput(std::string a_hint)
		{
			std::vector<Button> rows{ { Text::Get("menu.back"), [] {
										   typedAllow.clear();
										   ShowAllowList(0);
									   } } };
			rows.push_back({ Text::Get("menu.allow_add_button"), [] {
								std::string reason;
								const auto  range = AddressAllowList::ParseOne(typedAllow, reason);
								if (!range) {
									nextPage.keepRow = true;
									ShowAllowInput(Text::Get("menu.allow_bad"));
									return;
								}
								auto list = AllowList();
								list.Add(*range);  // one on the list already changes nothing
								typedAllow.clear();
								Session::SetAllowedAddresses(list.ToText());
								ShowAllowList(0);
							} });
			nextPage.input = true;
			nextPage.inputText = typedAllow;
			ShowDialog(Text::Get("menu.allow_add"), a_hint.empty() ? Text::Get("menu.allow_add_hint") : a_hint, std::move(rows));
			typing = Typing::kAllow;
			UiPanel::CaptureText(true);
		}

		// The list: add one (the panel only: the box can't type), take one off, show them whole, or turn the list off.
		void ShowAllowPage(std::size_t a_page, bool a_reveal)
		{
			if (!Session::GetStatus().hosting) {
				ShowMain();
				return;
			}
			const auto  list = AllowList();
			const auto& ranges = list.Ranges();
			std::string body = ranges.empty() ? Text::Get("menu.allow_page_all") : Text::Format("menu.allow_page_n", { { "n", ranges.size() } });
			std::vector<Button> entries;
			if (inPanel) {
				entries.push_back({ Text::Get("menu.allow_add"), [] {
									   typedAllow.clear();
									   ShowAllowInput({});
								   },
					Text::Get("menu.allow_add_hint") });
			}
			for (const auto& range : ranges) {
				const auto shown = a_reveal ? AddressAllowList::Text(range) : AddressAllowList::Masked(range);
				if (!inPanel) {
					body += "\n" + shown;  // the panel has room for them on its rows alone
				}
				entries.push_back({ Text::Format("menu.allow_remove", { { "address", shown } }), [range] {
									   auto now = AllowList();
									   if (now.Ranges().size() <= 1) {
										   ShowAllowOffConfirm();  // the last one: the list goes off
										   return;
									   }
									   now.Remove(range);
									   Session::SetAllowedAddresses(now.ToText());
									   ShowAllowList(0);
								   } });
			}
			if (!ranges.empty()) {
				if (inPanel) {
					entries.push_back({ Text::Get("menu.addr_show"), [] {
										   addressesShownAt = std::chrono::steady_clock::now();
										   nextPage.keepRow = true;
										   ShowAllowPage(0, true);
									   } });
				}
				entries.push_back({ Text::Get("menu.allow_off"), ShowAllowOffConfirm });
			}
			ShowPaged(body, std::move(entries), a_page, ShowAllowList, { Text::Get("menu.back"), [] { ShowHostControls(0); } });
			onAllowPage = true;  // after Show, which clears them
			addressesShown = a_reveal;
		}

		// The host controls' first page: the session's lock, password and bans, and a button for each.
		void ShowHostControls(std::size_t a_page)
		{
			if (!Session::GetStatus().hosting) {
				ShowMain();
				return;
			}
			const auto info = Session::HostControls();
			if (!info) {
				// Not heard from our server yet (our own game still joining it): asked again, and said so.
				Session::AskHostControls();
				Show(Text::Get("menu.hc_waiting"), { { Text::Get("menu.back"), ShowMain }, { Text::Get("menu.look_again"), [] { ShowHostControls(0); } } });
				return;
			}
			std::size_t others = 0;
			for (const auto& player : RemotePlayers::List()) {
				others += !std::ranges::contains(justRemoved, player.id);
			}
			// In the panel, what each row is about shows beside it when chosen.
			const auto lockLine = Text::Get(info->locked ? "menu.hc_locked" : "menu.hc_open");
			const auto bansLine = Text::Format("menu.hc_banned", { { "n", info->bans } });
			const auto status = Session::GetStatus();
			const auto directLine = status.direct && status.steam ? DirectLine(*info) : std::string{};
			const auto allowed = AllowList().Ranges().size();
			const auto allowLine = allowed == 0 ? Text::Get("menu.allow_row_all") : Text::Format("menu.allow_row_n", { { "n", allowed } });
			const auto body = inPanel ? std::string{} :
			                            lockLine + "\n" + PasswordLine(*info) + "\n" + bansLine + "\n" + allowLine + (directLine.empty() ? "" : "\n" + directLine);
			std::vector<Button> entries;
			if (!info->waiting.empty()) {
				// First, so the host sees it: someone by address waits to be let in.
				entries.push_back({ Text::Format("menu.join_asks", { { "n", info->waiting.size() } }), [] { ShowJoinWaiting(0); }, Text::Get("menu.join_pick") });
			}
			entries.push_back({ Text::Format("menu.hc_players", { { "n", others } }), [] { ShowHostPlayers(0); }, Text::Get("menu.hc_pick_player") });
			entries.push_back({ Text::Format("menu.hc_builders", { { "state", UiSettingsRows::Shown(WhoBuildsRow(), Config::Get()) } }), [] { ShowBuilders(0); }, Text::Get("menu.who_builds_what") });
			entries.push_back({ Text::Format("menu.setting_button", { { "name", Text::Get("menu.friendly_fire") }, { "state", OnOff(Config::Get().friendlyFire) } }), [a_page] {
								   ChooseValue(FriendlyFireRow(), Config::Get().friendlyFire ? "false" : "true");
								   nextPage.keepRow = true;
								   ShowHostControls(a_page);
							   },
				Text::Get("menu.friendly_fire_what") });
			entries.push_back({ Text::Get(info->locked ? "menu.hc_unlock" : "menu.hc_lock"), [locked = info->locked, a_page] {
								   HostDo({ locked ? Protocol::HostAction::kUnlock : Protocol::HostAction::kLock }, [a_page] {
									   nextPage.keepRow = true;
									   ShowHostControls(a_page);
								   });
							   },
				lockLine });
			entries.push_back({ Text::Get("menu.hc_password_button"), ShowHostPassword, PasswordLine(*info) });
			entries.push_back({ Text::Format("menu.hc_bans", { { "n", info->bans } }), [] { ShowBans(0); }, bansLine });
			entries.push_back({ allowLine, [] { ShowAllowList(0); }, Text::Get("menu.allow_hint") });
			if (status.steam) {
				// Without Steam the port is open already, and the page says so in the status line.
				const bool on = status.direct;
				entries.push_back({ Text::Format("menu.direct", { { "state", OnOff(on) } }), [on] { ShowDirectConfirm(!on); },
					on ? directLine : Text::Format("menu.direct_confirm", { { "port", Config::Get().port } }) });
			}
			ShowPaged(body, std::move(entries), a_page, ShowHostControls, { Text::Get("menu.back"), ShowMain });
		}

		void ShowMainPage(std::size_t a_page);

		void ShowMain()
		{
			ShowMainPage(0);
		}

		// More buttons than a box has (the Mods button, when our mods differ from the host's, besides Leave, Join
		// someone else and Settings) turn into pages, "Close" first on each.
		// What the mod is, from a file of ours, with its name and version over it.
		// This version's release notes, packaged beside the about text as markdown; "" if it has none.
		std::string ReleaseNotes()
		{
			std::ifstream in{ Platform::GamePath("Data/F4SE/Plugins/F4Multiplayer/release-notes.md"), std::ios::binary };
			return { std::istreambuf_iterator<char>{ in }, std::istreambuf_iterator<char>{} };
		}

		void ShowReleaseNotes()
		{
			nextPage.framed = true;
			nextPage.markdown = true;
			Show(ReleaseNotes(), { { Text::Get("menu.back"), ShowAbout } });
		}

		std::string FriendReportBody();
		void (*reportBack)() = nullptr;  // where the page to report a bug was opened from
		std::string reportSaid;           // what our player typed about it, for its post (ReportSend)

		// Sends our report, and those of friends that came with it, to where the mod's maker reads them (ReportSend).
		void SendReport(const std::string& a_file, bool a_friends)
		{
			const auto             status = Session::GetStatus();
			const auto             player = RE::PlayerCharacter::GetSingleton();
			const auto             location = player ? player->currentLocation : nullptr;
			const auto             friends = RemotePlayers::List().size();
			const std::string_view role = status.hosting ? "host" : status.link == Session::Status::Link::kJoined ? "guest" : "not in a session";
			ReportPost::Report     report{ .said = reportSaid };
			report.facts.emplace_back("Version", std::format("{}", F4SE::GetPluginVersion()));
			report.facts.emplace_back("Player", friends != 0 ? std::format("{}, {} here", role, friends + 1) : std::string{ role });
			report.facts.emplace_back("Place", !status.inWorld ? "main menu" : location && location->GetFullName() && *location->GetFullName() ? location->GetFullName() : "no named place");
			std::vector<std::string> files{ a_file };
			if (const auto stamp = ReportBundle::Stamp(a_file, ReportBundle::FILE_PREFIX); a_friends && stamp) {
				for (const auto& entry : FriendReports::Ours().Friends()) {
					if (entry.stage == ReportShare::Stage::kSaved) {
						files.push_back(ReportBundle::FriendFile(*stamp, entry.id));
					}
				}
			}
			ReportSend::Send(std::move(report), std::move(files));
		}

		std::string SendingText()
		{
			switch (ReportSend::Now()) {
			case ReportSend::Stage::kSending:
				return Text::Get("report.post_sending");
			case ReportSend::Stage::kSent:
				return Text::Get("report.post_sent");
			case ReportSend::Stage::kFailed:
				return Text::Get("report.post_failed");
			default:
				return {};
			}
		}

		void ShowReport(const std::string& a_file, bool a_friends, void (*a_back)())
		{
			std::vector<Button> rows{ { Text::Get("menu.back"), a_back } };
			if (a_file.empty()) {
				rows.push_back({ Text::Get("menu.close"), a_back });
				ShowDialog(Text::Get("menu.bug_report"), Text::Get("menu.report_failed_text"), std::move(rows));
				return;
			}
			const auto open = [a_file, a_friends, a_back](BugReport::Destination a_where) {
				BugReport::Open(a_where);
				nextPage.keepRow = true;
				ShowReport(a_file, a_friends, a_back);
			};
			const auto sending = ReportSend::Now();
			// With friends' logs it can go once every friend's is here or isn't coming: it goes once.
			const auto collecting = FriendReports::Ours().Now();
			const bool sent = sending == ReportSend::Stage::kSent;
			const bool all = !a_friends || (collecting != ReportShare::Asker::State::kAsking && collecting != ReportShare::Asker::State::kOpen &&
											   std::ranges::none_of(FriendReports::Ours().Friends(), [](const auto& a_friend) { return a_friend.stage == ReportShare::Stage::kReceived; }));
			if (all && sending != ReportSend::Stage::kSending && sending != ReportSend::Stage::kSent && ReportSend::Can()) {
				rows.push_back({ Text::Get("menu.report_send"), [a_file, a_friends, a_back] {
									SendReport(a_file, a_friends);
									ShowReport(a_file, a_friends, a_back);
								} });
			}
			rows.push_back({ Text::Get("menu.report_folder"), [open] { open(BugReport::Destination::kFolder); } });
			if (!ModIdentity::BUG_REPORT.empty() && !sent) {
				rows.push_back({ Text::Get("menu.report_page"), [open] { open(BugReport::Destination::kForm); } });
			}
			const auto title = Text::Get(a_friends ? "menu.report_friends_title" : "menu.report_written");
			auto       body = a_friends ? FriendReportBody() : Text::Format(sent ? "report.post_copy" : "menu.report_written_text", { { "file", a_file } });
			if (const auto said = SendingText(); !said.empty()) {
				body = said + "\n\n" + body;
			}
			Show(title + "\n\n" + body + (sent ? std::string{} : "\n\n" + Text::Get("menu.report_privacy")), std::move(rows));
			if (a_friends) {
				reportShowing = true;
				reportBody = FriendReportBody();
				reportStage = sending;
				reportCollecting = collecting;
			} else if (sending == ReportSend::Stage::kSending) {
				sendShowing = sending;
				sendPage = [a_file, a_back] { ShowReport(a_file, false, a_back); };
			}
		}

		void AskFriendReports();

		// The page to report a bug from: what happened in the player's words, then the file, with friends' logs when they are here.
		void ShowReportStart(void (*a_back)(), bool a_needWords = false)
		{
			if (!inPanel) {
				ShowReport(BugReport::Write(BugReport::Why::kAsked).file, false, a_back);  // a message box takes no typing
				return;
			}
			reportBack = a_back;
			ReportSend::Forget();
			const auto say = [] {
				auto typed = std::exchange(typedReport, {});
				reportSaid = BugReport::Scrubbed(typed);  // the post's first lines, as the file has them
				BugReport::Say(std::move(typed));
			};
			std::vector<Button> rows{ { Text::Get("menu.back"), a_back } };
			if (ReportSend::Can()) {
				rows.push_back({ Text::Get("menu.report_send"), [say] {
									if (typedReport.find_first_not_of(' ') == std::string::npos) {
										ShowReportStart(reportBack, true);  // a report of nothing but logs says little
										return;
									}
									say();
									const auto file = BugReport::Write(BugReport::Why::kAsked).file;
									if (!file.empty()) {
										SendReport(file, false);
									}
									ShowReport(file, false, reportBack);
								} });
			}
			rows.push_back({ Text::Get("menu.report_write"), [say] {
								say();
								ShowReport(BugReport::Write(BugReport::Why::kAsked).file, false, reportBack);
							} });
			if (Session::GetStatus().link == Session::Status::Link::kJoined && !RemotePlayers::List().empty()) {
				rows.push_back({ Text::Get("menu.report_friends"), [say] {
									say();
									AskFriendReports();
								} });
			}
			nextPage.input = true;
			nextPage.inputText = UiChatEntry::Tail(typedReport);
			ShowDialog(Text::Get("menu.bug_report"), Text::Get(a_needWords ? "report.post_say_first" : "menu.report_say"), std::move(rows));
			lastBody = {};  // not for the dev channel's report (Describe)
			typing = Typing::kReport;
			UiPanel::CaptureText(true);
		}

		void WriteBugReport(void (*a_back)())
		{
			ShowReportStart(a_back);
		}

		// A bug report with friends' logs (net/FriendReports.h): how each friend's goes, a line each.
		std::string FriendReportBody()
		{
			using State = ReportShare::Asker::State;
			using Stage = ReportShare::Stage;
			const auto& ours = FriendReports::Ours();
			const auto  state = ours.Now();
			auto        body = Text::Format("menu.report_friends_text", { { "file", FriendReports::OurFile() } }) + "\n";
			if (state == State::kRefused) {
				return body + "\n" + Text::Get("menu.report_friends_refused");
			}
			if (state == State::kOver && ours.Friends().empty()) {
				return body + "\n" + Text::Get("menu.report_friends_nobody");
			}
			for (const auto& entry : ours.Friends()) {
				const auto line = [&]() -> std::string_view {
					switch (entry.stage) {
					case Stage::kWaiting:
						return "report.stage_waiting";
					case Stage::kNext:
						return "report.stage_next";
					case Stage::kSaved:
						return "report.stage_saved";
					case Stage::kFailed:
						return "report.stage_failed";
					case Stage::kNo:
						return "report.stage_no";
					case Stage::kCant:
						return "report.stage_cant";
					case Stage::kStopped:
						return "report.stage_stopped";
					case Stage::kNoAnswer:
						return "report.stage_no_answer";
					default:
						return {};
					}
				}();
				body += "\n" + (line.empty() ? Text::Format("report.stage_sending", { { "player", entry.name }, { "percent", entry.Percent() } }) : Text::Format(line, { { "player", entry.name } }));
			}
			return body;
		}

		void ShowFriendReport()
		{
			ShowReport(FriendReports::OurFile(), true, ShowAbout);
		}

		// The About page's "Write one with friends' logs": ours is written now, and the others are asked in their own games.
		void AskFriendReports()
		{
			ShowReport(FriendReports::Ask(Session::LocalId()).file, true, ShowAbout);
		}

		// A friend asks for our log: the question, answered only by a press on this very page. Back is no answer.
		void ShowReportAsk()
		{
			const auto question = FriendReports::Waiting();
			if (!question) {
				Show(Text::Get("menu.report_over"), { { Text::Get("menu.back"), ShowMain } });
				return;
			}
			const auto asked = question->serial;
			const auto name = question->name;
			Show(Text::Format("menu.report_ask", { { "player", name } }),
				{ { Text::Get("menu.back"), ShowMain },
					{ Text::Get("menu.report_dont_send"), [asked] {
						 if (FriendReports::No(asked)) {
							 ShowMain();
						 } else {
							 ShowReportAsk();  // another question by now, or none
						 }
					 } },
					{ Text::Get("menu.report_send"), [asked, name] {
						 std::string file;
						 switch (FriendReports::Yes(asked, file)) {
						 case FriendReports::Sent::kSending:
							 Show(Text::Format("menu.report_sending_text", { { "player", name }, { "file", file } }), { { Text::Get("menu.back"), ShowMain } });
							 break;
						 case FriendReports::Sent::kFailed:
							 Show(Text::Get("menu.report_cant_text"), { { Text::Get("menu.back"), ShowMain } });
							 break;
						 case FriendReports::Sent::kOver:
							 ShowReportAsk();
							 break;
						 }
					 } } });
			reportAskShowing = asked;
		}

		// The update button's page (Updater.h).
		std::string UpdateBody()
		{
			using Updater::Stage;
			const auto now = Updater::Now();
			const auto say = [&](std::string_view a_key) {
				return Text::Format(a_key, { { "version", now.version } });
			};
			switch (now.stage) {
			case Stage::kOut:
				return Text::Format("update.out", { { "version", now.version }, { "own", Text::OwnVersion() } }) + (Updater::ManagedElsewhere() ? "\n\n" + Text::Get("update.managed") : "");
			case Stage::kGetting:
				return Text::Format("update.getting", { { "version", now.version }, { "percent", now.percent } });
			case Stage::kPlacing:
				return Text::Get("update.placing");
			case Stage::kDone:
				return say("update.done");
			case Stage::kUnreached:
				return Text::Get("update.unreached");
			case Stage::kDamaged:
				return Text::Get("update.damaged");
			case Stage::kNotPlaced:
				return Text::Get("update.not_placed");
			case Stage::kCurrent:
				return Text::Format("update.current", { { "version", Text::OwnVersion() } });
			default:
				return Text::Get("update.asking");
			}
		}

		void ShowUpdate()
		{
			using Updater::Stage;
			const auto          stage = Updater::Now().stage;
			const auto          body = UpdateBody();
			std::vector<Button> rows{ { Text::Get("menu.back"), ShowMain } };
			const bool          busy = stage == Stage::kAsking || stage == Stage::kGetting || stage == Stage::kPlacing;
			if (Updater::Offers() && !busy && stage != Stage::kDone) {
				if (!Updater::ManagedElsewhere()) {
					rows.push_back({ Text::Get("update.now"), [] {
										Updater::Get();
										ShowUpdate();
									} });
				}
				rows.push_back({ Text::Get("update.page"), [] {
									Updater::OpenPage();
									nextPage.keepRow = true;
									ShowUpdate();
								} });
			} else if (!busy && stage != Stage::kDone) {
				rows.push_back({ Text::Get("menu.update"), [] {
									Updater::Ask();
									ShowUpdate();
								} });
			} else {
				rows.push_back({ Text::Get("menu.close"), {} });
			}
			Show(body, std::move(rows));
			updateBody = body;
		}

		void ShowAbout()
		{
			std::ifstream in{ Platform::GamePath("Data/F4SE/Plugins/F4Multiplayer/about.txt"), std::ios::binary };
			std::string   body{ std::istreambuf_iterator<char>{ in }, std::istreambuf_iterator<char>{} };
			if (body.empty()) {
				body = Text::Get("menu.about_missing");
			}
			body = std::format("{}  v{}\n{}\n{}\n\n{}", ModIdentity::NAME, Text::OwnVersion(), ModIdentity::PROJECT, ModIdentity::CREDIT, body);
			if (!ModIdentity::NEXUS.empty()) {
				body += "\n" + std::string{ ModIdentity::NEXUS };
			}
			nextPage.framed = true;
			std::vector<Button> rows{ { Text::Get("menu.back"), ShowMain } };
			if (inPanel && !ReleaseNotes().empty()) {
				rows.push_back({ Text::Get("menu.release_notes"), ShowReleaseNotes });
			}
			rows.push_back({ Text::Get("menu.bug_report"), [] { WriteBugReport(ShowAbout); }, Text::Get("menu.bug_report_hint") });
			// The developer HUD, a tool for testing and bug reports rather than for play, so here and not in Settings. F11
			// flips it too.
			const bool hud = Config::Get().developerHud;
			rows.push_back({ Text::Format("menu.setting_button", { { "name", Text::Get("menu.developer_hud") }, { "state", OnOff(hud) } }), [hud] {
								Config::Mutable().developerHud = !hud;
								Config::Write("bDeveloperHud", !hud ? "true" : "false");
								nextPage.keepRow = true;
								ShowAbout();
							},
				Text::Get("menu.developer_hud_what") });
			if (Session::GetStatus().link == Session::Status::Link::kJoined && !RemotePlayers::List().empty()) {
				rows.push_back({ Text::Get("menu.report_friends"), [] {
									// Nothing typed for this one: not what an earlier report was about.
									reportSaid.clear();
									ReportSend::Forget();
									AskFriendReports();
								},
					Text::Get("menu.report_friends_hint") });
			}
			Show(body, std::move(rows));
		}

		// --- The party in the main menu (net/RoomLink.h).

		bool AtMainMenu()
		{
			return UiMainMenuEntry::MainMenuThere() && !Session::GetStatus().inWorld;
		}

		std::string PickName(PartyRoom::Pick a_pick, const std::string& a_name, std::uint32_t a_level)
		{
			switch (a_pick) {
			case PartyRoom::Pick::kSave:
				return Text::Format("room.pick_save", { { "name", a_name.empty() ? Text::Get("room.unnamed") : a_name }, { "level", a_level } });
			case PartyRoom::Pick::kNew:
				return Text::Get("room.pick_new");
			default:
				return Text::Get("room.pick_none");
			}
		}

		void ShowRoom();

		// Who our player plays: a new character, or one of theirs, from its newest save.
		void ShowCharacters(std::size_t a_page)
		{
			std::vector<Button> entries;
			entries.push_back({ Text::Get("room.pick_new"), [] {
								   RoomLink::Choose({ .pick = PartyRoom::Pick::kNew });
								   ShowRoom();
							   },
				Text::Get("room.pick_new_hint") });
			for (const auto& save : RoomLink::Characters()) {
				Button row{ PickName(PartyRoom::Pick::kSave, save.name, save.level), [save] {
							   RoomLink::Choose({ .pick = PartyRoom::Pick::kSave, .save = save });
							   ShowRoom();
						   },
					Text::Get("room.pick_save_hint") };
				row.value = save.place;
				entries.push_back(std::move(row));
			}
			ShowPaged(Text::Get("room.pick_text"), std::move(entries), a_page, ShowCharacters, { Text::Get("menu.back"), ShowRoom });
		}

		// The host's: where the party's new characters start.
		void ShowOpening()
		{
			std::vector<Button> entries;
			for (const auto& [opening, name, what] : { std::tuple{ PartyRoom::Opening::kFull, "room.opening_full", "room.opening_full_hint" }, std::tuple{ PartyRoom::Opening::kVault, "room.opening_vault", "room.opening_vault_hint" } }) {
				entries.push_back({ Text::Get(name), [opening] {
									   RoomLink::SetOpening(opening);
									   ShowRoom();
								   },
					Text::Get(what) });
			}
			ShowPaged(Text::Get("room.opening_text"), std::move(entries), 0, [](std::size_t) { ShowOpening(); }, { Text::Get("menu.back"), ShowRoom });
		}

		void ShowRemoval(std::size_t a_page)
		{
			std::vector<Button> entries;
			for (const auto& member : RoomLink::Look().list.members) {
				if (member.id != 0) {
					entries.push_back({ member.name, [id = member.id] {
										   RoomLink::Remove(id);
										   ShowRoom();
									   } });
				}
			}
			ShowPaged(Text::Get("room.remove_text"), std::move(entries), a_page, ShowRemoval, { Text::Get("menu.back"), ShowRoom });
		}

		std::string RoomText(const RoomLink::View& a_view)
		{
			using State = PartyRoom::Guest::State;
			const auto name = a_view.hostName.empty() ? Text::Get("room.your_friend") : a_view.hostName;
			const bool picked = a_view.choice.pick != PartyRoom::Pick::kNone;
			if (a_view.role == RoomLink::Role::kHost) {
				return Text::Get(picked ? "room.host_ready" : "room.host_text");
			}
			switch (a_view.state) {
			case State::kConnecting:
				return Text::Format("room.connecting", { { "player", name } });
			case State::kWaiting:
				return Text::Get("room.waiting");
			case State::kIn:
				return Text::Format(a_view.list.started ? "room.started" : picked ? "room.guest_ready" : "room.guest_text", { { "player", name } });
			case State::kPlaying:
				return Text::Format("room.playing", { { "player", name } });
			case State::kOver:
				return Text::Format(a_view.noAnswer ? "room.no_answer" : "room.over", { { "player", name } });
			case State::kRefused:
				break;
			}
			switch (a_view.refusal) {
			case PartyRoom::Refusal::kVersion:
				return a_view.detail.empty() ? Text::Get("room.refused_version") : Text::Reject(VersionCheck::Refusal(VersionCheck::Compare(a_view.detail, VersionCheck::OWN) == VersionCheck::Verdict::kHostOlder, a_view.detail, VersionCheck::OWN));
			case PartyRoom::Refusal::kGame:
				return Text::Reject(GameCheck::Refusal(a_view.detail, StartupCheck::Name(Startup::GetGameVersion())));
			case PartyRoom::Refusal::kFull:
				return Text::Get("reject.full");
			case PartyRoom::Refusal::kBanned:
				return Text::Get("reject.banned");
			case PartyRoom::Refusal::kRemoved:
				return Text::Get("room.refused_removed");
			default:
				return Text::Get("reject.join_refused");
			}
		}

		// "your friend" can begin the line.
		std::string RoomBody(const RoomLink::View& a_view)
		{
			auto text = RoomText(a_view);
			if (!text.empty() && text.front() >= 'a' && text.front() <= 'z' && a_view.hostName.empty()) {
				text.front() -= 'a' - 'A';
			}
			return text;
		}

		void StartParty()
		{
			if (const auto why = RoomLink::Start(); !why.empty()) {
				nextPage.keepRow = true;
				ShowRoom();
				Popup(why);
			}
		}

		void OpenParty()
		{
			if (const auto why = RoomLink::Open(); !why.empty()) {
				Popup(why);
				return;
			}
			ShowRoom();
		}

		void ShowRoom()
		{
			using State = PartyRoom::Guest::State;
			const auto view = RoomLink::Look();
			if (view.role == RoomLink::Role::kNone) {
				ShowMain();
				return;
			}
			const auto drawn = std::pair{ RoomLink::Serial(), Steam::LobbyOpen() };
			const bool host = view.role == RoomLink::Role::kHost;
			const bool over = !host && (view.state == State::kRefused || view.state == State::kOver);
			const auto leave = [] {
				RoomLink::Leave();
				ShowMain();
			};
			std::vector<Button> entries;
			for (const auto& joiner : view.waiting) {
				entries.push_back({ Text::Format("room.let_in", { { "player", joiner.name } }), [id = joiner.id] {
									   RoomLink::Answer(id, true);
									   ShowRoom();
								   } });
				entries.push_back({ Text::Format("room.turn_away", { { "player", joiner.name } }), [id = joiner.id] {
									   RoomLink::Answer(id, false);
									   ShowRoom();
								   } });
			}
			if (host || view.state == State::kIn || view.state == State::kPlaying) {
				Button who{ Text::Get("room.who"), [] { ShowCharacters(0); } };
				who.value = view.choice.pick == PartyRoom::Pick::kSave && !view.choice.save.name.empty() ? view.choice.save.name : PickName(view.choice.pick, view.choice.save.name, view.choice.save.level);
				if (!inPanel) {
					who.label += ": " + who.value;
				}
				entries.push_back(std::move(who));
			}
			if (host) {
				const bool vault = view.list.opening == PartyRoom::Opening::kVault;
				Button     where{ Text::Get("room.opening"), ShowOpening };
				where.value = Text::Get(vault ? "room.opening_vault" : "room.opening_full");
				if (!inPanel) {
					where.label += ": " + where.value;
				}
				entries.push_back(std::move(where));
				if (drawn.second) {
					entries.push_back({ Text::Get("menu.invite"), [] {
										   Steam::OpenInviteDialog();
										   nextPage.keepRow = true;
										   ShowRoom();
									   } });
				}
			}
			if (host || view.state == State::kPlaying || view.list.started) {
				Button go{ Text::Get(host ? "room.start" : "room.join_now"), StartParty };
				go.dimmed = !view.mayStart;
				if (go.dimmed) {
					go.action = [] {
						nextPage.keepRow = true;
						ShowRoom();
					};
				}
				entries.push_back(std::move(go));
			}
			if (host && view.list.members.size() > 1) {
				entries.push_back({ Text::Get("room.remove"), [] { ShowRemoval(0); } });
			}
			if (!over) {
				entries.push_back({ Text::Get(host ? "room.close" : "room.leave"), leave });
			}
			// The list takes the pane the rows' hints would be in, so the rows have none.
			if (inPanel) {
				for (const auto& member : view.list.members) {
					nextPage.players.push_back(Clean(Text::Format("room.member", { { "player", member.name }, { "what", PickName(member.me.pick, member.me.character, member.me.level) } })));
				}
			}
			auto body = RoomBody(view);
			if (!inPanel) {
				for (const auto& member : view.list.members) {
					body += "\n" + Text::Format("room.member", { { "player", member.name }, { "what", PickName(member.me.pick, member.me.character, member.me.level) } });
				}
			}
			// The way back closes the menu and keeps the party; from one that is over, it leaves it.
			ShowPaged(body, std::move(entries), 0, [](std::size_t) { ShowRoom(); }, over ? Button{ Text::Get("menu.back"), leave } : Button{ Text::Get("menu.close"), {} });
			roomShowing = true;
			roomDrawn = drawn;
		}

		// The main page in the panel stays true: redrawn when what it says changes (the second it's seen, not at once).
		std::size_t       mainPage = 0;
		std::string       mainStatus;
		Clock::time_point nextMainCheck{};

		void ShowMainPage(std::size_t a_page)
		{
			if (const auto party = RoomLink::Look(); party.role != RoomLink::Role::kNone && !party.left) {
				ShowRoom();
				return;
			}
			const auto          status = Session::GetStatus();
			const auto          said = StatusBody();
			const auto          body = notice.empty() ? said : std::exchange(notice, {}) + "\n" + said;
			std::vector<Button> entries;
			if (const auto question = FriendReports::Waiting()) {
				entries.push_back({ Text::Format("menu.report_asks", { { "player", question->name } }), ShowReportAsk });
			}
			if (FriendReports::Sending() != 0) {
				entries.push_back({ Text::Format("menu.report_stop", { { "player", FriendReports::SendingTo() } }), [] {
									   FriendReports::Stop();
									   ShowMain();
								   } });
			}
			if (const auto mods = Session::HostMods(); mods && !mods->Empty() && !status.hosting) {
				entries.push_back({ Text::Format("menu.mods", { { "n", mods->Count() } }), [] { ShowMods(0); } });
			}
			if (status.hosting) {
				if (status.steam && Steam::LobbyOpen()) {
					entries.push_back({ Text::Get("menu.invite"), [] { Steam::OpenInviteDialog(); } });
				}
				entries.push_back({ Text::Get("menu.host_controls"), [] {
									   justRemoved.clear();
									   ShowHostControls(0);
								   } });
				entries.push_back({ Text::Get("menu.stop_hosting"), StopHosting });
			} else if (status.hostWaiting) {
				entries.push_back({ Text::Get("menu.stop_hosting"), StopHosting });  // bHost off: it won't start
			} else if (status.link != Session::Status::Link::kNone) {
				if (status.link == Session::Status::Link::kConnecting && status.rejectReason == "Wrong password") {
					entries.push_back({ Text::Get("menu.type_password"), [] {
										   typedPassword.clear();
										   ShowPasswordInput();
									   } });
				}
				entries.push_back({ Text::Get("menu.leave"), [] { Session::Leave(); ShowMain(); } });
				entries.push_back({ Text::Get("menu.join_other"), [] { RequestJoin(0); } });
			} else {
				// At the main menu nobody can host yet: friends gather in a party first.
				if (AtMainMenu()) {
					entries.push_back({ Text::Get("room.open"), OpenParty, Text::Get("room.open_hint") });
				} else {
					entries.push_back({ Text::Get("menu.host"), Host });
				}
				entries.push_back({ Text::Get("menu.join"), [] { RequestJoin(0); } });
			}
			if (status.link == Session::Status::Link::kJoined) {
				for (const auto& [id, n] : Trades::Waits()) {
					entries.push_back({ TakeBackRow(id, n), [id] {
										   Trades::TakeBack(id);
										   ShowMain();
									   } });
				}
			}
			if (const auto file = BugReport::ReadyFile(); !file.empty()) {
				entries.push_back({ Text::Get("menu.report_ready"), [file] { ShowReport(file, false, ShowMain); } });
			}
			entries.push_back({ Text::Get("menu.bug_report"), [] { WriteBugReport(ShowMain); }, Text::Get("menu.bug_report_hint") });
			entries.push_back({ Text::Get("menu.settings"), [] { ShowSettings(0); } });
			if (AtMainMenu()) {
				entries.push_back({ Updater::Offers() ? Text::Format("menu.update_to", { { "version", Updater::Now().version } }) : Text::Get("menu.update"), [] {
									   if (!Updater::Offers()) {
										   Updater::Ask();
									   }
									   ShowUpdate();
								   },
					Text::Get("menu.update_hint") });
			}
			if (inPanel) {
				entries.push_back({ Text::Get("menu.keybinds"), [] { ShowKeybinds(-1, {}); } });
				entries.push_back({ Text::Get("menu.about"), ShowAbout });
			}
			Button close{ Text::Get("menu.close"), {} };  // first: Tab closes the menu (see ShowPaged)
			if (inPanel) {
				nextPage.players = PanelPlayersList();
				// After the rows, in the list's order: the movie presses one by its place past the last row.
				if (status.link == Session::Status::Link::kJoined) {
					for (const auto& player : RemotePlayers::List()) {
						Button row{ player.name, [id = player.id] { ShowPlayer(id); } };
						row.listed = true;
						entries.push_back(std::move(row));
					}
				}
			}
			if (entries.size() + 1 > MAX_BUTTONS) {
				ShowPaged(body, std::move(entries), a_page, ShowMainPage, std::move(close));
			} else {
				entries.insert(entries.begin(), std::move(close));
				Show(body, std::move(entries));
			}
			mainShowing = true;
			mainPage = a_page;
			mainStatus = MainPageNow();
		}

		// Joins an address (a typed one, or a recent one). The HUD and the menu say it masked.
		void JoinByAddress(const std::string& a_address)
		{
			if (AtMainMenu()) {
				RoomLink::Join(a_address);
				ShowRoom();
				return;
			}
			switch (Session::JoinAddress(a_address)) {
			case Session::JoinError::kHosting:
				Popup(Text::Format("session.hosting_cant_join", { { "key", UiKeyNames::Display(Config::Get().keyMenu) } }));
				return;
			case Session::JoinError::kHostWaits:
				Popup(Text::Format("session.host_waits_for_world", { { "key", UiKeyNames::Display(Config::Get().keyMenu) } }));
				return;
			case Session::JoinError::kNone:
				break;
			}
			Hud::Notify(Text::Format("menu.connecting_hud", { { "address", UiAddressEntry::Masked(a_address, Config::Get().port) } }));
			ShowMain();
		}

		// --- Join by address. The address is never logged and shows masked everywhere but the box it is typed in (and the
		// recent list while its button is held).

		// What the clipboard holds as text, at most a few hundred characters; "" for anything else. Nothing of it is logged.
		void ShowJoinByAddress(bool a_reveal);

		// The dialog to type an address in: the whole address shows, as it comes.
		void ShowAddressInput(std::string a_hint)
		{
			std::vector<Button> rows{ { Text::Get("menu.back"), [] {
										   typedAddress.clear();
										   ShowJoinByAddress(false);
									   } } };
			rows.push_back({ Text::Get("menu.addr_join"), [] {
								if (!UiAddressEntry::Valid(typedAddress)) {
									nextPage.keepRow = true;
									ShowAddressInput(Text::Get("menu.addr_bad"));
									return;
								}
								JoinByAddress(std::exchange(typedAddress, {}));
							} });
			nextPage.input = true;
			nextPage.inputText = UiAddressEntry::ShownTail(typedAddress);
			ShowDialog(Text::Get("menu.join_by_address"), a_hint.empty() ? Text::Get("menu.addr_hint") : a_hint, std::move(rows));
			typing = Typing::kAddress;
			UiPanel::CaptureText(true);
		}

		void ShowJoinByAddress(bool a_reveal)
		{
			const auto&         recent = Config::RecentAddresses();
			const auto          port = Config::Get().port;
			std::vector<Button> entries;
			entries.push_back({ Text::Get("menu.addr_type"), [] {
								   typedAddress.clear();
								   ShowAddressInput({});
							   } });
			for (const auto& address : recent) {
				entries.push_back({ a_reveal ? address : UiAddressEntry::Masked(address, port), [address] { JoinByAddress(address); } });
			}
			if (!recent.empty()) {
				entries.push_back({ Text::Get("menu.addr_show"), [] {
									   addressesShownAt = std::chrono::steady_clock::now();
									   nextPage.keepRow = true;
									   ShowJoinByAddress(true);
								   } });
				entries.push_back({ Text::Get("menu.addr_forget"), [] {
									   Config::ForgetAddresses();
									   ShowJoinByAddress(false);
								   } });
			}
			ShowPaged(Text::Get("menu.addr_page"), std::move(entries), 0, [](std::size_t) { ShowJoinByAddress(false); }, { Text::Get("menu.back"), [] { ShowJoin(0); } });
			onAddressPage = true;  // after Show, which clears them
			addressesShown = a_reveal;
		}

		void ShowJoin(std::size_t a_page)
		{
			const auto& settings = Config::Get();
			const auto  scan = Steam::ScanFriends();
			std::string body;
			std::vector<Button> entries;
			if (!scan.hosting.empty()) {
				body = Text::Get("menu.friends_hosting");
				for (const auto& host : scan.hosting) {
					if (!inPanel) {
						body += "\n" + host.name;  // the panel has room for them on its rows alone
					}
					entries.push_back({ host.name, [host] {
										   Steam::Join(host.lobby);
										   if (AtMainMenu()) {
											   // Steam's answer brings the party's page (Session::HandleSteamJoin).
											   Show(Text::Format("menu.joining_host", { { "player", host.name } }), { { Text::Get("menu.back"), ShowMain } });
											   return;
										   }
										   Hud::Notify(Text::Format("menu.joining_host", { { "player", host.name } }));
									   } });
				}
			} else if (!Steam::Available()) {
				body = Text::Get("menu.steam_missing");
			} else {
				// The counts tell a player (and us) where the list stops: no friends online, none
				// in the game, or in the game but not hosting (or hosting with private game details).
				body = Text::Format("menu.none_hosting", { { "online", scan.online }, { "friends", scan.friends }, { "ingame", scan.inGame } });
			}
			// The panel: the first line, with the rest a page of its own, and looking again always there (it has the room).
			std::string help;
			if (inPanel) {
				if (const auto line = body.find('\n'); line != std::string::npos) {
					help = body.substr(line + 1);
					body.resize(line);
				}
			}
			if (!settings.serverAddress.empty()) {
				const auto shown = DescribeAddress(settings.serverAddress);
				if (!inPanel) {
					body += "\n" + Text::Format("menu.ini_address", { { "address", shown } });
				}
				entries.push_back({ Text::Format("menu.join_address", { { "address", shown } }), [address = settings.serverAddress, shown] {
									   if (AtMainMenu()) {
										   RoomLink::Join(address);
										   ShowRoom();
										   return;
									   }
									   Session::ConnectTo(address);
									   Hud::Notify(Text::Format("menu.connecting_hud", { { "address", shown } }));
								   } });
			}
			if (inPanel) {
				entries.push_back({ Text::Get("menu.join_by_address"), [] { ShowJoinByAddress(false); } });
			} else {
				// The message box can't type: it takes the two most recent addresses.
				const auto& recent = Config::RecentAddresses();
				for (std::size_t i = 0; i < recent.size() && i < 2; ++i) {
					entries.push_back({ Text::Format("menu.join_address", { { "address", UiAddressEntry::Masked(recent[i], settings.port) } }), [address = recent[i]] { JoinByAddress(address); } });
				}
			}
			if (inPanel) {
				entries.push_back({ Text::Get("menu.look_again"), [] { RequestJoin(0); } });
				if (!help.empty()) {
					entries.push_back({ Text::Get("menu.join_help"), [help, a_page] { Show(help, { { Text::Get("menu.back"), [a_page] { ShowJoin(a_page); } } }); } });
				}
			}
			if (entries.empty()) {
				Show(body, { { Text::Get("menu.back"), ShowMain }, { Text::Get("menu.look_again"), [] { RequestJoin(0); } } });
				return;
			}
			ShowPaged(body, std::move(entries), a_page, ShowJoin, { Text::Get("menu.back"), ShowMain });
		}

		// --- Keybinds (the panel only: it can hear a key). Hotkeys and Voice read the settings as they go, so a change is
		// live at once, and it goes to the ini as the rest of the settings do. The table is UiSettingsRows's.
		using UiSettingsRows::Keybind;
		using UiSettingsRows::KEYBINDS;
		std::string KeyText(std::uint32_t a_vk)
		{
			return a_vk == 0 ? Text::Get("menu.key_off") : UiKeyNames::Display(a_vk) + ")";  // W), as the game's Controls page has it
		}

		// a_listening: the row waiting for a key, or -1. a_said: what happened to the last key, in the status line.
		void ShowKeybinds(int a_listening, std::string a_said)
		{
			const auto&         settings = Config::Get();
			std::vector<Button> rows{ { Text::Get("menu.back"), a_listening < 0 ? std::function<void()>{ ShowMain } : std::function<void()>{ [] {
																   nextPage.keepRow = true;
																   ShowKeybinds(-1, {});
															   } } } };
			for (int i = 0; i < static_cast<int>(KEYBINDS.size()); ++i) {
				const auto& bind = KEYBINDS[i];
				rows.push_back({ Text::Get(bind.name), [i] {
									nextPage.keepRow = true;
									ShowKeybinds(i, {});
								},
					bind.what ? Text::Get(bind.what) : std::string{}, i == a_listening ? Text::Get("menu.key_waiting") : KeyText(settings.*bind.value) });
			}
			Show(a_listening >= 0 ? Text::Get("menu.key_how") : !a_said.empty() ? std::move(a_said) : Text::Get("menu.settings_saved"), std::move(rows));
			listeningFor = a_listening;
			if (a_listening >= 0) {
				UiPanel::CaptureKey(true);
			}
		}

		// The chat's box, the newest lines above it. The row chosen is Send, so Enter sends.
		void ShowChat()
		{
			std::vector<Button> rows{ { Text::Get("menu.close"), {} } };
			rows.push_back({ Text::Get("chat.send"), [] {
								if (Chat::Send(typedChat)) {
									typedChat.clear();  // sent, and the box closes: the game goes on
								} else {
									nextPage.keepRow = true;
									ShowChat();
								}
							} });
			nextPage.input = true;
			nextPage.inputText = UiChatEntry::Tail(typedChat);
			ShowDialog(Text::Get("chat.title"), Chat::Page(), std::move(rows));
			lastBody = {};  // not for the dev channel's report (Describe)
			typing = Typing::kChat;
			UiPanel::CaptureText(true);
		}

		void ShowTogether(const Together::Choices& a_choices);

		// The gestures, and the poses held until our player moves. Each closes the menu, so it is seen.
		void ShowEmotes()
		{
			std::vector<Button> rows{ { Text::Get("menu.back"), [] { ShowTogether(Together::Look()); } } };
			for (const auto emote : EmoteRules::ALL) {
				rows.push_back({ Text::Get(EmoteRules::FilesOf(emote).text), [emote] { Emotes::Play(emote); } });
			}
			Show(Text::Format("emote.what", { { "key", UiKeyNames::Display(Config::Get().keyTogether) } }), std::move(rows));
		}

		// What two friends can do, and the emotes. Each closes the menu, so it is seen.
		void ShowTogether(const Together::Choices& a_choices)
		{
			using Protocol::TogetherKind;
			std::vector<Button> rows{ { Text::Get("menu.close"), {} } };
			std::string         body;
			if (a_choices.in) {
				body = Text::Format("together.with", { { "player", a_choices.friendName } });
				rows.push_back({ Text::Get("together.let_go"), Together::LetGo });
			} else if (a_choices.askedFor) {
				const auto what = *a_choices.askedFor == TogetherKind::kHug ? "together.wants_hug" : *a_choices.askedFor == TogetherKind::kHighFive ? "together.wants_five" : "together.wants_hands";
				body = Text::Format(what, { { "player", a_choices.friendName } });
				rows.push_back({ Text::Get("together.yes"), [] { Together::Answer(true); } });
				rows.push_back({ Text::Get("together.no"), [] { Together::Answer(false); } });
			} else if (!a_choices.friendName.empty()) {
				body = Text::Format("together.with", { { "player", a_choices.friendName } });
				rows.push_back({ Text::Get("together.hug"), [] { Together::Ask(TogetherKind::kHug); } });
				rows.push_back({ Text::Get("together.five"), [] { Together::Ask(TogetherKind::kHighFive); } });
				rows.push_back({ Text::Get("together.hands"), [] { Together::Ask(TogetherKind::kHands); } });
			} else {
				body = Text::Get("together.look_at");
			}
			rows.push_back({ Text::Get("menu.kb_point"), [] { Party::Emote(Protocol::ShotAction::kPoint); } });
			rows.push_back({ Text::Get("menu.kb_cheer"), [] { Party::Emote(Protocol::ShotAction::kCheer); } });
			rows.push_back({ Text::Get("menu.kb_clap"), [] { Party::Emote(Protocol::ShotAction::kClap); } });
			if (Emotes::Ours()) {
				rows.push_back({ Text::Get("emote.stop"), Emotes::Leave });
			}
			rows.push_back({ Text::Get("emote.more"), ShowEmotes });
			Show(body, std::move(rows));
		}

		void ShowSessionOptions(std::size_t a_page);
		void ShowGroupPage(std::size_t a_page);
		void ShowChoicePage(std::size_t a_page);

		UiSettingsRows::Page       shownGroup = UiSettingsRows::Page::kSeeing;  // the page of settings showing (ShowGroupPage)
		const UiSettingsRows::Row* choosing = nullptr;                          // the setting whose values are showing (ShowChoicePage)

		// What the pages of the host's rules say of them: whose they are, and in a friend's session, that the friend's are in play.
		std::string RulesBody()
		{
			auto       body = Text::Get("menu.session_options_what");
			const auto status = Session::GetStatus();
			if (!status.hosting && status.link == Session::Status::Link::kJoined) {
				body += "\n" + Text::Get("menu.session_options_joined");
			}
			return body;
		}

		// A setting set to one of its values: in the running game at once (read as the ini's line is read, its limits
		// included), in the ini for next time, and in the hooks that keep a copy of their own (they ask from any thread).
		void ChooseValue(const UiSettingsRows::Row& a_row, std::string_view a_value)
		{
			auto& settings = Config::Mutable();
			bool  warned = false;
			UiSettingsRows::ApplyValue(a_row, a_value, settings, &warned);
			if (warned) {
				REX::WARN("Menu: {} = {} did not read as a value of its own", a_row.key, a_value);
			}
			Config::Write(a_row.key, a_value);
			const std::string_view key = a_row.key;
			if (key == "bVatsSkipsFriends") {
				VatsTargets::SetSkipFriends(settings.vatsSkipsFriends);
			} else if (key == "bVatsSkipsFriendsCompanions") {
				VatsTargets::SetSkipFriendsCompanions(settings.vatsSkipsFriendsCompanions);
			} else if (key == "bGrenadeInHand") {
				WeaponFire::SetHandThrowables(settings.grenadeInHand);
			} else if (key == "bFriendShotTrails") {
				WeaponFire::SetShotTrails(settings.friendShotTrails);
			} else if (key == "bEngineMovement") {
				// [beta] At once, as the dev command puppetdrive move switches it (any thread; each live puppet changes mode
				// on its next update). Refused, and logged, when the movement step could not be hooked: then the setting and
				// the ini go back to off, so the row shows what is real.
				if (!Puppets::SetEngineDriven(settings.engineMovement)) {
					settings.engineMovement = false;
					Config::Write(a_row.key, "false");
				}
			} else if (key == "sQuests") {
				settings.moreQuestsAsked = true;  // chosen here: nothing left to ask as hosting starts
				Config::Write("bMoreQuestsAsked", "true");
			} else if (key == "sWhoBuilds") {
				(void)Session::SendBuilders({});  // while hosting, at once; otherwise the next session hosted starts with it
			}
			if (UiSettingsRows::IsHost(a_row.page) && a_row.applies == UiSettingsRows::Applies::kNow) {
				(void)Session::SendRules();  // the same way
			}
			// bQuestClassifierShadow needs nothing here: QuestClassifierGame::OnGameLoaded reads it at the next game loaded, and
			// it judges once per game start (a run already made in this one is not made again).
		}

		void Choose(const UiSettingsRows::Row& a_row, std::size_t a_option)
		{
			ChooseValue(a_row, a_row.options[a_option].value);
		}

		// A value of a row's own that the ini held (a name typed by hand), kept as one more stop of its flip until the menu
		// is left for good: pressing past it reaches it again, so one press does not lose it.
		std::map<std::string, std::string> customValues;

		// What the Voice page says above its rows: the mic's level during the mic test, otherwise whose the microphone is.
		std::string VoiceBody()
		{
			std::string status = Text::Get("menu.voice_mic_note");
			if (Voice::MicTesting()) {
				const auto level = Voice::MicLevel();
				status = Text::Format("menu.mic_level", { { "bar", VoiceSteps::Bar(level) }, { "db", std::format("{:.0f}", level) } });
			}
			return status + "\n" + Text::Get("menu.settings_saved");
		}

		// A page of settings (UiSettingsRows): each shows its value; a press flips one of two values, or opens the choice of more.
		void ShowGroup(UiSettingsRows::Page a_group, std::size_t a_page)
		{
			shownGroup = a_group;
			const bool          host = UiSettingsRows::IsHost(a_group);
			const auto&         settings = Config::Get();
			// The Voice page: with voice off, its other rows (but the friends' radios and the NPCs' spoken lines) are greyed out and do nothing, and there is nothing to test.
			const bool voice = a_group == UiSettingsRows::Page::kVoice;
			const bool voiceOff = voice && !settings.voiceChat;
			if (voiceOff) {
				Voice::SetMicTest(false);
			}
			const auto again = [a_page] {
				nextPage.keepRow = true;
				ShowGroupPage(a_page);
			};
			std::string         body = host && inPanel ? RulesBody() : std::string{};
			std::vector<Button> entries;
			for (const auto& row : UiSettingsRows::ROWS) {
				if (row.page != a_group) {
					continue;
				}
				const auto name = Text::Get(row.name);
				const auto state = UiSettingsRows::Shown(row, settings);
				if (!inPanel) {
					body += (body.empty() ? "" : "\n") + Text::Format("menu.setting_line", { { "name", name }, { "state", state }, { "what", Text::Get(row.what) } });
				}
				entries.push_back({ Text::Format("menu.setting_button", { { "name", name }, { "state", state } }), [&row, a_page] {
									   if (row.options.size() == 2) {
										   auto& custom = customValues[row.key];
										   if (const auto own = UiSettingsRows::CustomValue(row, Config::Get()); !own.empty()) {
											   custom = own;
										   }
										   const auto stop = UiSettingsRows::Next(row, Config::Get(), custom);
										   ChooseValue(row, UiSettingsRows::ValueOf(row, stop, custom));
										   nextPage.keepRow = true;
										   ShowGroupPage(a_page);
									   } else {
										   choosing = &row;
										   ShowChoicePage(0);
									   }
								   },
					inPanel ? Text::Get(row.what) : std::string{} });
				if (const std::string_view key = row.key; voiceOff && key != "bVoiceChat" && key != "iFriendRadioVolume" && key != "bSpokenLines") {  // neither is voice chat
					entries.back().action = again;
					entries.back().dimmed = true;
				}
			}
			body += (body.empty() ? "" : "\n") + Text::Get("menu.settings_saved");
			if (voice) {
				// The device friends play on: the system's default, then each there is by name, a press moving to the next.
				const auto output = settings.voiceOutput.empty() ? Text::Get("menu.voice_output_default") : settings.voiceOutput;
				entries.push_back({ Text::Format("menu.setting_button", { { "name", Text::Get("menu.voice_output") }, { "state", output } }), [again] {
									   auto& s = Config::Mutable();
									   s.voiceOutput = VoiceSteps::NextOutput(Voice::Outputs(), s.voiceOutput);
									   Config::Write("sVoiceOutput", s.voiceOutput);
									   again();
								   },
					inPanel ? Text::Get("menu.voice_output_what") : std::string{} });
				// The mic test plays the player back and shows their level above the rows, so it needs the panel.
				if (inPanel) {
					entries.push_back({ Text::Format("menu.setting_button", { { "name", Text::Get("menu.mic_test") }, { "state", OnOff(Voice::MicTesting()) } }), [again] {
										   Voice::SetMicTest(!Voice::MicTesting());
										   again();
									   },
						Text::Get("menu.mic_test_what") });
					body = VoiceBody();
				}
				if (voiceOff) {
					for (auto it = entries.end() - (inPanel ? 2 : 1); it != entries.end(); ++it) {
						it->action = again;
						it->dimmed = true;
					}
				}
			}
			Button back{ Text::Get("menu.back"), host ? std::function<void()>{ [] { ShowSessionOptions(0); } } : std::function<void()>{ [] { ShowSettings(0); } } };
			ShowPaged(body, std::move(entries), a_page, ShowGroupPage, std::move(back));
			voiceShowing = voice && inPanel;
		}

		void ShowGroupPage(std::size_t a_page)
		{
			ShowGroup(shownGroup, a_page);
		}

		// The values of a setting with more than two: the one it has marked; a press sets it and the page stays, showing so.
		void ShowChoicePage(std::size_t a_page)
		{
			if (!choosing) {
				ShowGroupPage(0);
				return;
			}
			const auto&         row = *choosing;
			const auto&         settings = Config::Get();
			const auto          current = UiSettingsRows::Current(row, settings);
			const auto          body = Text::Format("menu.setting_line", { { "name", Text::Get(row.name) }, { "state", UiSettingsRows::Shown(row, settings) }, { "what", Text::Get(row.what) } }) + "\n" +
			                  Text::Get("menu.settings_saved");
			std::vector<Button> entries;
			for (std::size_t i = 0; i < row.options.size(); ++i) {
				auto label = UiSettingsRows::Label(row, row.options[i]);
				if (current == i) {
					label = Text::Format("menu.option_now", { { "option", label } });
				}
				entries.push_back({ std::move(label), [&row, i, a_page] {
									   Choose(row, i);
									   nextPage.keepRow = true;
									   ShowChoicePage(a_page);
								   } });
			}
			ShowPaged(body, std::move(entries), a_page, ShowChoicePage, { Text::Get("menu.back"), [] { ShowGroupPage(0); } });
		}

		const UiSettingsRows::Row& WhoBuildsRow()
		{
			static const auto& row = *std::ranges::find(UiSettingsRows::ROWS, std::string_view{ "sWhoBuilds" }, [](const auto& a_row) { return std::string_view{ a_row.key }; });
			return row;
		}

		const UiSettingsRows::Row& FriendlyFireRow()
		{
			static const auto& row = *std::ranges::find(UiSettingsRows::ROWS, std::string_view{ "bFriendlyFire" }, [](const auto& a_row) { return std::string_view{ a_row.key }; });
			return row;
		}

		// Host controls: who may build at our settlements. The three choices, the one in force marked, and with "friends I choose"
		// each player here, whom a press lets build or stops. All of it counts at once; the ticks are our server's word (it keeps
		// them with the session), so the page waits a moment for it after a press.
		void ShowBuilders(std::size_t a_page)
		{
			if (!Session::GetStatus().hosting) {
				ShowMain();
				return;
			}
			static constexpr auto ANSWER_WAIT = 250ms;
			const auto&         row = WhoBuildsRow();
			const auto          current = UiSettingsRows::Current(row, Config::Get());
			auto                body = Text::Get("menu.who_builds_what");
			std::vector<Button> entries;
			for (std::size_t i = 0; i < row.options.size(); ++i) {
				auto label = UiSettingsRows::Label(row, row.options[i]);
				if (current == i) {
					label = Text::Format("menu.option_now", { { "option", label } });
				}
				entries.push_back({ std::move(label), [i, a_page] {
									   Choose(WhoBuildsRow(), i);
									   nextPage.keepRow = true;
									   ShowBuilders(a_page);
								   } });
			}
			if (static_cast<Protocol::BuildRule>(Config::Get().whoBuilds) == Protocol::BuildRule::kChosen) {
				bool any = false;
				for (const auto& player : RemotePlayers::List()) {
					if (std::ranges::contains(justRemoved, player.id)) {
						continue;
					}
					any = true;
					const bool chosen = Session::IsChosenBuilder(player.id);
					entries.push_back({ Text::Format(chosen ? "menu.hc_builder_on" : "menu.hc_builder_off", { { "player", player.name } }), [id = player.id, chosen, a_page] {
										   if (!Session::SendBuilders({ { id, !chosen } })) {
											   ShowMain();
											   return;
										   }
										   pendingHost = PendingHost{ [a_page] {
																		 nextPage.keepRow = true;
																		 ShowBuilders(a_page);
																	 },
											   {}, Clock::now() + ANSWER_WAIT, Session::HostControlsSerial() };
									   } });
				}
				if (!any) {
					body += "\n" + Text::Get("menu.hc_nobody");
				}
			}
			ShowPaged(body, std::move(entries), a_page, ShowBuilders, { Text::Get("menu.back"), [] { ShowHostControls(0); } });
			buildersShowing = inPanel;
			buildersDrawn = Session::BuildersSerial();
		}

		// Settings: the pages of the player's own settings, the password, and the way to Session options.
		void ShowSettings(std::size_t a_page)
		{
			std::vector<Button> entries;
			for (const auto group : UiSettingsRows::OWN_PAGES) {
				entries.push_back({ Text::Get(UiSettingsRows::PageName(group)), [group] { ShowGroup(group, 0); } });
			}
			if (inPanel) {
				entries.push_back({ Text::Get("menu.hc_password_button"), ShowPasswordPage, Text::Get("menu.pw_setting_hint") });
			}
			entries.push_back({ Text::Get("menu.session_options"), [] { ShowSessionOptions(0); }, inPanel ? Text::Get("menu.session_options_what") : std::string{} });
			ShowPaged(Text::Get("menu.settings_saved"), std::move(entries), a_page, ShowSettings, { Text::Get("menu.back"), ShowMain });
		}

		// Session options: the pages of the rules of a session the player hosts, which everyone in it plays by.
		void ShowSessionOptions(std::size_t a_page)
		{
			std::vector<Button> entries;
			for (const auto group : UiSettingsRows::HOST_PAGES) {
				entries.push_back({ Text::Get(UiSettingsRows::PageName(group)), [group] { ShowGroup(group, 0); } });
			}
			ShowPaged(RulesBody() + "\n" + Text::Get("menu.settings_saved"), std::move(entries), a_page, ShowSessionOptions, { Text::Get("menu.back"), [] { ShowSettings(0); } });
		}
	}

	void Open()
	{
		togetherAsked.reset();
		chatAsked = false;
		if (std::exchange(inPanel, false)) {
			UiPanel::Close();  // the panel could not be shown, or a box was asked for over it
		}
		if (!Hud::IsSettled()) {
			openWaiting = true;  // shown from Frame once the UI has settled
			return;
		}
		pendingHost.reset();  // the menu key again: the main page, not the page a command was waiting to show
		ShowMain();
	}

	void OpenFromKey()
	{
		if (UiPanel::Showing()) {
			return;
		}
		togetherAsked.reset();
		if (!Hud::IsSettled()) {
			keyWaiting = true;  // opened from Frame once the UI has settled
			return;
		}
		UiPanel::OpenCentered();
	}

	void OpenChat()
	{
		if (UiPanel::Showing() || !Hud::IsSettled() || !Config::Get().textChat) {
			return;
		}
		if (const auto why = Chat::Refusal(); !why.empty()) {
			Hud::Notify(why);
			return;
		}
		togetherAsked.reset();
		chatAsked = true;
		chatOpened = std::chrono::steady_clock::now();
		UiPanel::OpenCentered();
	}

	void ForgetChat()
	{
		typedChat.clear();
	}

	bool TakesText()
	{
		return inPanel && typing != Typing::kNone;
	}

	bool DrawChat()
	{
		if (!inPanel || typing != Typing::kChat) {
			return false;
		}
		nextPage.keepRow = true;
		ShowChat();
		return true;
	}

	void OpenTogether()
	{
		if (UiPanel::Showing() || !Hud::IsSettled()) {
			return;  // no list a while after the key: whom they looked at is gone by then
		}
		togetherAsked = Together::Look();
		UiPanel::OpenCentered();
	}

	void OpenAtParty()
	{
		if (inPanel && UiPanel::Showing()) {
			ShowRoom();
		} else {
			UiMainMenuEntry::OpenPanel();
		}
	}

	void OpenAtUpdate()
	{
		if (inPanel && UiPanel::Showing()) {
			ShowUpdate();
		} else {
			updateAsked = true;
			UiMainMenuEntry::OpenPanel();
		}
	}

	void OpenAtReport()
	{
		if (inPanel && UiPanel::Showing()) {
			ShowReportStart(ShowMain);
		} else {
			reportAsked = true;
			UiMainMenuEntry::OpenPanel();
		}
	}

	void OpenInPanel()
	{
		inPanel = true;
		if (!Hud::IsSettled()) {
			openWaiting = true;
			return;
		}
		pendingHost.reset();
		if (std::exchange(updateAsked, false)) {
			ShowUpdate();
			return;
		}
		if (std::exchange(reportAsked, false)) {
			Show(Text::Get("menu.bug_report_hint"), { { Text::Get("menu.close"), {} } });  // a page first, as for the chat
			ShowReportStart([] { UiPanel::Close(); });  // back to the menu it was opened from
			return;
		}
		if (std::exchange(chatAsked, false)) {
			// A page first: the movie sizes the dialog by the one under it.
			Show(Text::Get("chat.hint"), { { Text::Get("menu.close"), {} } });
			ShowChat();
			return;
		}
		if (const auto choices = std::exchange(togetherAsked, std::nullopt)) {
			ShowTogether(*choices);
			return;
		}
		ShowMain();
	}

	void PanelPress(std::uint32_t a_serial, std::uint32_t a_row)
	{
		std::scoped_lock l{ Callback::pressedLock };
		Callback::pressed = ButtonPress{ a_serial, a_row + 1 };
	}

	void PanelKey(bool a_keyboard, std::uint32_t a_code)
	{
		if (!inPanel || listeningFor < 0 || listeningFor >= static_cast<int>(KEYBINDS.size())) {
			return;
		}
		const auto vk = a_keyboard ? a_code : UiKeyNames::FromMouse(a_code);
		const auto& bind = KEYBINDS[listeningFor];
		REX::INFO("Menu: {} heard {} code {:X}", bind.key, a_keyboard ? "key" : "mouse button", a_code);
		std::string said;
		if (vk == 0 || vk == UiKeyNames::ESCAPE) {
			// nothing to do: a button of no use, or the way out
		} else if (UiKeyNames::Reserved(vk)) {
			said = Text::Format("menu.key_reserved", { { "key", UiKeyNames::Display(vk) } });
		} else {
			auto&      settings = Config::Mutable();
			const auto next = vk == UiKeyNames::DELETE_KEY ? 0u : vk;
			const auto taken = next == 0 ? KEYBINDS.end() : std::ranges::find_if(KEYBINDS, [&](const Keybind& a_other) { return &a_other != &bind && settings.*a_other.value == next; });
			if (taken != KEYBINDS.end()) {
				said = Text::Format("menu.key_taken", { { "key", UiKeyNames::Display(next) }, { "name", Text::Get(taken->name) } });
			} else {
				settings.*bind.value = next;
				Config::Write(bind.key, std::format("{:02X}", next));
				// The key is the player's to choose, but one the game acts on too does both: say so.
				if (const auto control = GameKeys::Named(next, UiSettingsRows::ReadInMenus(bind)); !control.empty()) {
					REX::INFO("Menu: {} is now the game's key too: {}", bind.key, control);
					said = Text::Format("menu.key_game_too", { { "key", UiKeyNames::Display(next) } });
				}
			}
		}
		nextPage.keepRow = true;
		ShowKeybinds(-1, std::move(said));
	}

	void PanelTyped(std::uint32_t a_key, std::uint32_t a_character)
	{
		if (!inPanel || typing == Typing::kNone) {
			return;
		}
		if (typing == Typing::kChat) {
			// The press that opened it is no letter of the line.
			constexpr auto OPENING = std::chrono::milliseconds{ 250 };
			if (a_key == Config::Get().keyChat && std::chrono::steady_clock::now() - chatOpened < OPENING) {
				return;
			}
			if (a_key == UiKeyNames::BACKSPACE ? UiChatEntry::Back(typedChat) : UiChatEntry::Add(typedChat, a_character)) {
				static_cast<void>(DrawChat());
			}
			return;
		}
		if (typing == Typing::kReport) {
			if (a_key == UiKeyNames::BACKSPACE ? UiChatEntry::Back(typedReport) : UiChatEntry::Add(typedReport, a_character)) {
				nextPage.keepRow = true;
				ShowReportStart(reportBack);
			}
			return;
		}
		if (typing == Typing::kAllow) {
			if (a_key == UiKeyNames::BACKSPACE) {
				if (typedAllow.empty()) {
					return;
				}
				typedAllow.pop_back();
			} else if (!AddAllowTyped(typedAllow, a_character)) {
				return;
			}
			nextPage.keepRow = true;
			ShowAllowInput({});
			return;
		}
		const bool address = typing == Typing::kAddress;
		auto&      typed = address ? typedAddress : typedPassword;
		if (a_key == UiKeyNames::BACKSPACE) {
			if (typed.empty()) {
				return;
			}
			typed.pop_back();
		} else if (address ? !UiAddressEntry::Add(typed, a_character) : !UiPasswordEntry::Add(typed, a_character, Protocol::MAX_PASSWORD_LENGTH)) {
			return;
		}
		nextPage.keepRow = true;
		if (address) {
			ShowAddressInput({});
		} else {
			ShowPasswordInput();
		}
	}

	void PanelPasted()
	{
		if (!inPanel || typing == Typing::kNone) {
			return;
		}
		const auto text = Clipboard::Read();  // nothing of it is logged
		if (typing == Typing::kChat) {
			typedChat = ChatRules::Cleaned(typedChat + text);
			static_cast<void>(DrawChat());
			return;
		}
		if (typing == Typing::kReport) {
			typedReport = ChatRules::Cleaned(typedReport + text);
			nextPage.keepRow = true;
			ShowReportStart(reportBack);
			return;
		}
		if (typing == Typing::kAddress) {
			const auto address = UiAddressEntry::FromClipboard(text);
			nextPage.keepRow = true;
			if (address.empty()) {
				ShowAddressInput(Text::Get("menu.addr_pasted_bad"));
			} else {
				typedAddress = address;  // a paste replaces what was typed
				ShowAddressInput({});
			}
			return;
		}
		if (typing == Typing::kAllow) {
			// The first line without the spaces around it, whole or not at all (nothing half-pasted).
			auto line = std::string_view{ text }.substr(0, text.find_first_of("\r\n"));
			const auto first = line.find_first_not_of(" \t");
			line = first == std::string_view::npos ? std::string_view{} : line.substr(first, line.find_last_not_of(" \t") - first + 1);
			std::string pasted;
			bool        whole = !line.empty();
			for (const unsigned char c : line) {
				whole = whole && AddAllowTyped(pasted, c);
			}
			nextPage.keepRow = true;
			if (!whole) {
				ShowAllowInput(Text::Get("menu.allow_bad"));
			} else {
				typedAllow = std::move(pasted);  // a paste replaces what was typed
				ShowAllowInput({});
			}
			return;
		}
		// A password: the first line, the same characters a typed one may hold, as many as fit.
		const auto line = text.substr(0, text.find_first_of("\r\n"));
		if (line.empty()) {
			return;
		}
		typedPassword.clear();
		for (const unsigned char c : line) {
			UiPasswordEntry::Add(typedPassword, c, Protocol::MAX_PASSWORD_LENGTH);
		}
		nextPage.keepRow = true;
		ShowPasswordInput();
	}

	void PanelBack()
	{
		if (!inPanel) {
			return;
		}
		if (buttons.empty() && !pendingJoin && !pendingHost) {
			inPanel = false;
			UiPanel::Close();
			return;
		}
		std::scoped_lock l{ Callback::pressedLock };
		Callback::pressed = ButtonPress{ serial, 0 };
	}

	void Frame()
	{
		// The mic test lasts as long as the Voice page does, whichever way that goes.
		if (Voice::MicTesting() && (!inPanel || !voiceShowing)) {
			Voice::SetMicTest(false);
		}
		// The panel went (the game closed it for a load, say): the pages with it.
		if (inPanel && !UiPanel::Showing()) {
			REX::INFO("Menu: the panel has gone");
			inPanel = false;
			openWaiting = false;
			buttons.clear();
			pendingJoin.reset();
			pendingHost.reset();
			++serial;
		}
		// No page while the UI is held (the engine is tearing its menus down or building them again): a press
		// made before waits here, as does a pending join and the menu key.
		if (!Hud::IsSettled()) {
			return;
		}
		// In the world the game takes Esc before any menu hears it, so with the panel in the middle of the screen it's read here.
		// It counts the frame after the key comes back up: closed any sooner, the game's own Esc finds no menu in its way and
		// opens the pause menu.
		static bool escWasDown = false;
		static bool escArmed = false;  // went down with the panel open
		static bool escUp = false;     // and has come up
		const bool  escDown = Hotkeys::Held(UiKeyNames::ESCAPE);
		// Not with a message box over the panel: Esc is that box's.
		const bool  panelOpen = inPanel && UiPanel::Centered() && UiPanel::Showing() && !OpenMenus::Open(OpenMenus::Menu::kMessageBox);
		if (std::exchange(escUp, false) && panelOpen) {
			UiPanel::EscPressed();
		}
		if (escDown && !escWasDown) {
			escArmed = panelOpen;
		} else if (!escDown && escWasDown) {
			escUp = std::exchange(escArmed, false);
		}
		escWasDown = escDown;
		// Going down closes the panel in the middle of the screen, so the downed screen and the way back up are seen. Only as
		// it happens: opened while down, it stays. The pages go next frame, as for any panel the game closes.
		static bool wasDown = false;
		const bool  down = Downed::IsDown();
		if (down && !wasDown && inPanel && UiPanel::Centered() && UiPanel::Showing()) {
			REX::INFO("Menu: closed as the player went down");
			UiPanel::Close();
		}
		wasDown = down;
		if (std::exchange(keyWaiting, false)) {
			UiPanel::OpenCentered();
		}
		if (std::exchange(openWaiting, false)) {
			pendingHost.reset();
			ShowMain();
			return;  // a press from the page that was up before is stale by now
		}
		if (pendingJoin && (Clock::now() >= pendingJoin->deadline || Steam::PresenceUpdates() - pendingJoin->updatesBefore >= pendingJoin->asked)) {
			const auto page = pendingJoin->page;
			pendingJoin.reset();
			ShowJoin(page);
		}
		// The recent addresses show whole while the show button is held (Enter, or the left mouse button: its row was pressed
		// with one of them), and for three seconds at least so a tap shows them too; then they are masked again. The allowed
		// addresses the same.
		if (addressesShown && (onAddressPage || onAllowPage) && inPanel && std::chrono::steady_clock::now() - addressesShownAt >= 3s && !Hotkeys::Held(UiKeyNames::ENTER) &&
			!Hotkeys::Held(0x01)) {
			nextPage.keepRow = true;
			if (onAllowPage) {
				ShowAllowList(0);
			} else {
				ShowJoinByAddress(false);
			}
		}
		if (pendingHost) {
			const auto info = Session::HostControls();
			const bool answered = info.has_value() && Session::HostControlsSerial() != pendingHost->serial;
			if (answered || Clock::now() >= pendingHost->deadline) {
				auto pending = std::move(*pendingHost);
				pendingHost.reset();
				if (answered && pending.done) {
					pending.done(*info);
				}
				pending.show();
			}
		}
		if (inPanel && voiceShowing && Voice::MicTesting() && Clock::now() >= nextVoiceDraw) {
			nextVoiceDraw = Clock::now() + 100ms;
			lastBody = Clean(VoiceBody());
			UiPanel::SetStatus(lastBody);
		}
		std::optional<ButtonPress> press;
		{
			std::scoped_lock l{ Callback::pressedLock };
			press = std::exchange(Callback::pressed, std::nullopt);
		}
		if (!press || press->serial != serial) {
			// Only with no press to take: a redraw makes a new page, and the press would be for the old one.
			if (inPanel && modsShowing && Clock::now() >= nextModsCheck) {
				nextModsCheck = Clock::now() + 1s;
				const auto diff = Session::HostMods();
				constexpr std::size_t ALL_NAMES = 1'000'000;
				if (!diff || ModDiff::Pages(*diff, ALL_NAMES).front() != modsBody) {
					nextPage.keepRow = true;
					ShowMods(0);
				}
			}
			if (inPanel && (reportShowing || reportAskShowing != 0) && Clock::now() >= nextReportCheck) {
				nextReportCheck = Clock::now() + 500ms;
				if (reportShowing && (FriendReportBody() != reportBody || ReportSend::Now() != reportStage || FriendReports::Ours().Now() != reportCollecting)) {
					nextPage.keepRow = true;
					ShowFriendReport();
				} else if (reportAskShowing != 0) {
					if (const auto question = FriendReports::Waiting(); !question || question->serial != reportAskShowing) {
						ShowReportAsk();  // over, or another's: never under the same buttons
					}
				}
			}
			if (inPanel && sendPage && ReportSend::Now() != sendShowing) {
				nextPage.keepRow = true;
				std::exchange(sendPage, {})();
			}
			if (inPanel && !updateBody.empty() && Clock::now() >= nextUpdateCheck) {
				nextUpdateCheck = Clock::now() + 200ms;
				if (UpdateBody() != updateBody) {
					nextPage.keepRow = true;
					ShowUpdate();
				}
			}
			if (inPanel && buildersShowing && !pendingHost && Session::BuildersSerial() != buildersDrawn) {
				nextPage.keepRow = true;
				ShowBuilders(0);  // someone joined or left, or our server's word came late
			}
			if (inPanel && roomShowing && roomDrawn != std::pair{ RoomLink::Serial(), Steam::LobbyOpen() }) {
				nextPage.keepRow = true;
				ShowRoom();
			}
			if (inPanel && mainShowing && !pendingJoin && !pendingHost && Clock::now() >= nextMainCheck) {
				nextMainCheck = Clock::now() + 1s;
				if (MainPageNow() != mainStatus) {
					nextPage.keepRow = true;
					ShowMainPage(mainPage);
				}
			}
			return;
		}
		++pressesHandled;
		// The action may show the next page, which replaces the buttons: take ours out first.
		auto pressed = std::exchange(buttons, {});
		const auto shown = serial;
		if (press->button < pressed.size() && pressed[press->button].action) {
			pressed[press->button].action();
		}
		// A box has closed by now and the panel hasn't: closed too if nothing follows (Close, an invite, a join).
		if (inPanel && serial == shown && !pendingJoin && !pendingHost) {
			inPanel = false;
			UiPanel::Close();
		}
	}

	void Press(std::uint32_t a_index)
	{
		std::scoped_lock l{ Callback::pressedLock };
		Callback::pressed = ButtonPress{ serial, a_index };
	}

	std::string Describe()
	{
		std::string labels;
		for (const auto& button : buttons) {
			labels += (labels.empty() ? "" : "|") + button.label;
		}
		// The body on one line (the dev channel's reply is one line).
		std::string body = lastBody;
		std::ranges::replace(body, '\n', '/');
		return std::format("menu: pages={} presses={} serial={} panel={} centered={} showing={} pendingJoin={} pendingHost={} openWaiting={} buttons='{}' body='{}'", pagesShown, pressesHandled, serial, inPanel, UiPanel::Centered(), UiPanel::Showing(), pendingJoin.has_value(), pendingHost.has_value(), openWaiting, labels, body);
	}
}
