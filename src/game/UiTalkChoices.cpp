#include "game/UiTalkChoices.h"

#include "Text.h"
#include "game/Equipment.h"
#include "game/Hud.h"
#include "game/TalkTogether.h"
#include "game/UiPanel.h"
#include "net/Session.h"

#include <atomic>
#include <chrono>
#include <format>
#include <mutex>
#include <optional>
#include <utility>

namespace UiTalkChoices
{
	namespace
	{
		using GValue = Scaleform::GFx::Value;
		using Clock = std::chrono::steady_clock;

		constexpr const char* NAME = "F4MPTalkChoices";
		constexpr const char* MOVIE = "Interface/F4Multiplayer/TalkChoices.swf";
		constexpr auto        SHOW_EVERY = std::chrono::seconds(2);  // the engine rebuilds menus after a load: asked again, not at once

		struct State
		{
			TalkTogether::View view;  // no title: nothing is shown
			std::string        hint;
			std::uint32_t      color = 0;

			bool operator==(const State&) const = default;
		};

		std::mutex                 stateLock;
		std::optional<State>       nextState;  // under stateLock
		std::atomic<std::uint32_t> applied{ 0 };
		std::atomic<int>           alive{ 0 };
		std::atomic<bool>          noMovie{ false };  // it could not be loaded: not asked for again this run
		std::atomic<bool>          fresh{ false };    // a new movie: it knows nothing yet

		State             lastState;  // main thread
		bool              asked = false;
		Clock::time_point nextShow{};

		class Panel final : public RE::GameMenuBase
		{
		public:
			Panel()
			{
				++alive;
				// Beside the game's HUD: no pause, cursor, input or menu context.
				menuFlags.set(RE::UI_MENU_FLAGS::kAllowSaving, RE::UI_MENU_FLAGS::kRequiresUpdate);
				depthPriority = RE::UI_DEPTH_PRIORITY::kHUD;
				const auto scaleform = RE::BSScaleformManager::GetSingleton();
				if (!scaleform || !scaleform->LoadMovieEx(*this, MOVIE, "root")) {
					REX::ERROR("UiTalkChoices: {} could not be loaded; is it in Data/Interface? Friends' choices aren't shown", MOVIE);
					noMovie = true;
				}
				fresh = true;
			}

			~Panel() override
			{
				--alive;
			}

			// Flash objects are written only here. Nothing is written while the UI is held (UiHold.h).
			void AdvanceMovie(float a_timeDelta, std::uint64_t a_time) override
			{
				if (uiMovie && Hud::IsSettled()) {
					std::optional<State> state;
					{
						std::scoped_lock l{ stateLock };
						state.swap(nextState);
					}
					if (state) {
						Draw(*state);
					}
				}
				GameMenuBase::AdvanceMovie(a_timeDelta, a_time);
			}

		private:
			void Draw(const State& a_state)
			{
				// TalkChoices.as's SetState: the title, the hint, the color, then each choice's text, names and whether it is ours.
				GValue values;
				uiMovie->CreateArray(&values);
				values.PushBack(GValue(a_state.view.title.c_str()));
				values.PushBack(GValue(a_state.hint.c_str()));
				values.PushBack(GValue(static_cast<double>(a_state.color)));
				for (const auto& row : a_state.view.rows) {
					values.PushBack(GValue(row.text.c_str()));
					values.PushBack(GValue(row.names.c_str()));
					values.PushBack(GValue(row.mine));
				}
				if (menuObj.Invoke("SetState", nullptr, &values, 1)) {
					++applied;
				} else {
					REX::WARN("UiTalkChoices: the movie has no SetState");
				}
			}
		};

		RE::IMenu* Create(const RE::UIMessage&)
		{
			return new Panel();
		}

		void Message(RE::UI_MESSAGE_TYPE a_type)
		{
			if (const auto queue = RE::UIMessageQueue::GetSingleton()) {
				queue->AddMessage(NAME, a_type);
			}
		}
	}

	void Register()
	{
		if (const auto ui = RE::UI::GetSingleton()) {
			ui->RegisterMenu(NAME, &Create);
		}
	}

	void Frame()
	{
		if (noMovie || !Hud::IsSettled()) {
			return;
		}
		if (!Session::GetStatus().inWorld) {
			if (std::exchange(asked, false)) {
				Message(RE::UI_MESSAGE_TYPE::kHide);
			}
			return;
		}
		auto view = TalkTogether::Now();
		if (alive.load() == 0) {
			// Made for the first conversation and kept for the session, so the next ones don't wait for the movie.
			if (const auto now = Clock::now(); view && now >= nextShow) {
				nextShow = now + SHOW_EVERY;
				asked = true;
				Message(RE::UI_MESSAGE_TYPE::kShow);
			}
			return;
		}
		State state;
		if (view) {
			state.view = std::move(*view);
			state.hint = TalkTogether::Watching() ? Text::Get(TalkTogether::Voting() ? "talk.vote_hint" : "talk.suggest_hint") : std::string{};
			state.color = Equipment::InPowerArmor(RE::PlayerCharacter::GetSingleton()) ? UiPanel::POWER_ARMOR_COLOR : UiPanel::HudColor();
		}
		if (state != lastState || fresh.exchange(false)) {
			lastState = state;
			std::scoped_lock l{ stateLock };
			nextState = std::move(state);
		}
	}

	std::string Describe()
	{
		return std::format("choicespanel: open={} applied={} title='{}' noMovie={}", alive.load() > 0, applied.load(), lastState.view.title, noMovie.load());
	}
}
