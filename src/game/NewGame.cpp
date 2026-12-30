#include "game/NewGame.h"

#include "game/ConsoleQueue.h"
#include "game/Hud.h"
#include "game/OpenMenus.h"

namespace NewGame
{
	namespace
	{
		constexpr std::uint32_t PREWAR_VAULT = 0x000CA260;  // PrewarVault111

		Skip              skip;
		Clock::time_point nextLook{};

		// The menus the skip goes by that OpenMenus keeps no account of. The events come on the UI's thread.
		class Watcher :
			public RE::BSTEventSink<RE::MenuOpenCloseEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
			{
				const std::string_view name{ a_event.menuName.c_str() };
				for (auto& [menu, open] : menus) {
					if (OpenMenus::SameName(name, menu)) {
						open = a_event.opening;
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}

			struct Entry
			{
				std::string_view  name;
				std::atomic<bool> open{ false };
			};
			std::array<Entry, 3> menus{ Entry{ "PlayBinkMenu" }, Entry{ "SPECIALMenu" }, Entry{ "LoadingMenu" } };
		};
		Watcher watcher;

		enum Watched : std::size_t
		{
			kIntro,
			kSheet,
			kLoading,
		};

		bool Up(Watched a_menu) { return watcher.menus[a_menu].open.load(); }
	}

	void Install()
	{
		if (const auto ui = RE::UI::GetSingleton()) {
			ui->RegisterSink<RE::MenuOpenCloseEvent>(&watcher);
		}
	}

	std::string Start(bool a_toTheVault)
	{
		// The menu's queueStartNewGame, which its next frame takes (1.11.240: its frame, +106FA20, reads this+295 at +106FE88).
		// CommonLibF4's place for it is another version's.
		constexpr std::size_t QUEUE_START_NEW_GAME = 0x295;
		if (REX::FModule::GetExecutingModule().GetFileVersion() != REL::Version{ 1, 11, 240, 0 }) {
			return "only known on 1.11.240";
		}
		const auto ui = RE::UI::GetSingleton();
		const auto menu = ui ? ui->GetMenu("MainMenu"sv) : nullptr;
		if (!menu) {
			return "not at the main menu";
		}
		reinterpret_cast<std::uint8_t*>(menu.get())[QUEUE_START_NEW_GAME] = 1;
		if (a_toTheVault) {
			skip.Start();
		} else {
			skip.Stop();
		}
		REX::INFO("New game: started{}", a_toTheVault ? ", straight to the vault after the mirror" : "");
		return {};
	}

	void Cancel()
	{
		if (skip.Going()) {
			REX::INFO("New game: the way to the vault is called off");
		}
		skip.Stop();
	}

	void Frame()
	{
		if (!skip.Going()) {
			return;
		}
		const auto now = Clock::now();
		if (now < nextLook) {
			return;
		}
		nextLook = now + 100ms;
		const auto  player = RE::PlayerCharacter::GetSingleton();
		const auto  cell = player ? player->GetParentCell() : nullptr;
		using OpenMenus::Menu;
		Skip::Facts facts;
		const bool  loading = Up(kLoading) || OpenMenus::MainMenuOpen();
		facts.inGame = cell && !loading;
		facts.intro = Up(kIntro) && Hud::IsSettled();  // taken down once the UI may be written to
		facts.mirror = OpenMenus::Open(Menu::kLooks);
		facts.sheet = Up(kSheet);
		facts.inTheVault = cell && cell->GetFormID() == PREWAR_VAULT;
		facts.settled = !loading && !OpenMenus::AnyOpen({ Menu::kMessageBox, Menu::kPause, Menu::kFader });
		switch (skip.Next(facts, now)) {
		case Skip::Do::kHideIntro:
			REX::INFO("New game: the intro film is skipped");
			if (const auto queue = RE::UIMessageQueue::GetSingleton()) {
				queue->AddMessage("PlayBinkMenu", RE::UI_MESSAGE_TYPE::kHide);
			}
			break;
		case Skip::Do::kNameSheet:
			REX::INFO("New game: the looks are made; the sheet for the name and SPECIAL");
			ConsoleQueue::Run("showspecialmenu");
			break;
		case Skip::Do::kToTheVault:
			REX::INFO("New game: to the vault");
			ConsoleQueue::Run("coc PrewarVault111");
			break;
		case Skip::Do::kArrive:
			ConsoleQueue::Run("setstage 1ED86 620");
			break;
		case Skip::Do::kToThePod:
			REX::INFO("New game: to the pod");
			ConsoleQueue::Run("setstage 1ED86 720");
			break;
		case Skip::Do::kNothing:
			break;
		}
	}

	std::string Describe()
	{
		return skip.Going() ? "newGame=toTheVault" : "newGame=none";
	}
}
