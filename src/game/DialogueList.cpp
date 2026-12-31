#include "game/DialogueList.h"

#include "game/Hud.h"
#include "game/TalkVotes.h"

#include <atomic>
#include <format>
#include <mutex>
#include <vector>

namespace DialogueList
{
	namespace
	{
		using GValue = Scaleform::GFx::Value;
		using Scaleform::GFx::Movie;

		constexpr const char* LIST = "root.List_mc";
		constexpr const char* ASKED = "root.Menu_mc.BGSCodeObj";  // what the movie asks of the game and of the mod's plugin
		constexpr const char* PICK = "SelectDialogueOption";       // the mod's plugin takes these picks
		constexpr const char* THEIRS = "F4MPSelectDialogueOption";  // where we keep it while ours is in its place
		constexpr int         NONE = -1;

		std::mutex                 lock;
		std::vector<std::uint32_t> ids;  // under lock: the numbers of the answers last read, in the list's order
		std::atomic<bool>          up{ false };
		std::atomic<bool>          again{ false };
		std::atomic<int>           give{ NONE };
		std::atomic<std::uint32_t> given{ 0 }, wrapped{ 0 }, tooMany{ 0 };
		bool (*take)(std::size_t) = nullptr;

		[[nodiscard]] std::optional<std::uint32_t> Whole(const GValue& a_value)
		{
			if (a_value.IsUInt()) {
				return a_value.GetUInt();
			}
			if (a_value.IsInt() && a_value.GetInt() >= 0) {
				return static_cast<std::uint32_t>(a_value.GetInt());
			}
			if (a_value.IsNumber() && a_value.GetNumber() >= 0.0 && a_value.GetNumber() < 65536.0) {
				return static_cast<std::uint32_t>(a_value.GetNumber());
			}
			return std::nullopt;
		}

		class PickHandler final : public Scaleform::GFx::FunctionHandler
		{
		public:
			void Call(const Params& a_params) override
			{
				if (const auto choice = take ? ChoiceOf(a_params) : std::nullopt; choice && take(*choice)) {
					return;
				}
				GValue asked;
				if (!a_params.movie || !a_params.movie->GetVariable(&asked, ASKED) || !asked.IsObject() || !asked.Invoke(THEIRS, a_params.retVal, a_params.args, a_params.argCount)) {
					REX::ERROR("DialogueList: the dialogue mod's own pick could not be called");
				}
			}
		};

		// The movie's object is made anew with each menu, so each new one is seen to.
		void Wrap(Movie* a_movie)
		{
			GValue asked;
			GValue pick;
			if (!take || !Hud::IsSettled() || !a_movie->GetVariable(&asked, ASKED) || !asked.IsObject() || asked.HasMember(THEIRS) || !asked.GetMember(PICK, &pick) || pick.IsUndefined()) {
				return;
			}
			static const auto handler = new PickHandler();  // the movies count their own references to it; ours keeps it
			GValue            ours;
			a_movie->CreateFunction(&ours, handler);
			if (asked.SetMember(THEIRS, pick) && asked.SetMember(PICK, ours)) {
				++wrapped;
			}
		}
	}

	bool Is(Movie* a_movie)
	{
		GValue list;
		return a_movie->GetVariable(&list, LIST) && list.IsObject();
	}

	Texts Read(Movie* a_movie, bool a_voting)
	{
		up = true;
		std::vector<TalkVotes::ListAnswer> answers;
		std::vector<std::uint32_t>         numbers;
		GValue                             list;
		GValue                             off;
		GValue                             entries;
		if (a_movie->GetVariable(&list, LIST) && list.IsObject() && list.GetMember("disableInput", &off) && off.IsBoolean() && !off.GetBoolean() && list.GetMember("entryList", &entries) && entries.IsArray()) {
			for (std::uint32_t i = 0; i < entries.GetArraySize(); ++i) {
				GValue entry;
				GValue text;
				GValue id;
				GValue type;
				if (!entries.GetElement(i, &entry) || !entry.IsObject() || !entry.GetMember("text", &text) || !text.IsString() || !entry.GetMember("optionID", &id)) {
					continue;
				}
				entry.GetMember("type", &type);
				answers.push_back({ text.GetString(), Whole(type).value_or(0) != 0 });
				numbers.push_back(Whole(id).value_or(0xFFFFFFFF));
			}
		}
		auto texts = TalkVotes::FromList(answers);
		if (!texts) {
			++tooMany;
			numbers.clear();
		} else if (a_voting && !answers.empty()) {
			Wrap(a_movie);
		}
		std::scoped_lock l{ lock };
		ids = std::move(numbers);
		return std::move(texts).value_or(Texts{});
	}

	std::optional<std::size_t> ChoiceOf(const Scaleform::GFx::FunctionHandler::Params& a_pick)
	{
		const auto       id = a_pick.argCount == 1 && a_pick.args ? Whole(a_pick.args[0]) : std::nullopt;
		std::scoped_lock l{ lock };
		for (std::size_t i = 0; id && i < ids.size(); ++i) {
			if (ids[i] == *id) {
				return TalkVotes::ListPlace(i);
			}
		}
		return std::nullopt;
	}

	void OnPick(bool (*a_take)(std::size_t))
	{
		take = a_take;
	}

	void ShowAgain()
	{
		again = true;
	}

	void Give(std::size_t a_choice)
	{
		give = static_cast<int>(TalkVotes::ListPlace(a_choice));
	}

	void Update(Movie* a_movie)
	{
		if (!Hud::IsSettled()) {
			return;  // asked for again in the next update
		}
		if (again.exchange(false)) {
			const GValue on{ true };
			a_movie->Invoke("root.listToggle", nullptr, &on, 1);
		}
		if (const int place = give.exchange(NONE); place != NONE) {
			const GValue which{ static_cast<std::int32_t>(place) };
			if (a_movie->Invoke("root.itemPressed", nullptr, &which, 1)) {
				++given;
			} else {
				REX::WARN("DialogueList: the dialogue mod's list took no answer");
			}
		}
	}

	void Clear()
	{
		up = false;
		again = false;
		give = NONE;
		std::scoped_lock l{ lock };
		ids.clear();
	}

	bool Up()
	{
		return up;
	}

	std::string Describe()
	{
		return std::format("list={} wrapped={} listGiven={} listTooMany={}", up.load(), wrapped.load(), given.load(), tooMany.load());
	}
}
