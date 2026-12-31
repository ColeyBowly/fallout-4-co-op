#include "game/SceneSync.h"

#include "game/NpcSync.h"
#include "game/QuestSync.h"
#include "game/SceneFollow.h"

namespace SceneSync
{
	namespace
	{
		using Clock = SceneFollow::Clock;

		constexpr std::uint32_t NONE = static_cast<std::uint32_t>(-1);

		SceneFollow::Book book;
		Clock::time_point lookedAt{};

		// kActive, which SetSceneActive sets and clears, is in niFlags; `flags` at +B8 is the record's (their bits are numbers).
		bool Active(const RE::BGSScene& a_scene)
		{
			return (a_scene.niFlags.flags & static_cast<std::uint32_t>(RE::BGSScene::BOOL_BITS::kActive)) != 0 && a_scene.currentActivePhase != NONE;
		}

		bool Is(const RE::BGSScene& a_scene, RE::BGSScene::FLAG a_flag)
		{
			return (a_scene.flags >> static_cast<std::uint32_t>(a_flag) & 1) != 0;
		}

		std::uint16_t PhaseOf(const RE::BGSScene& a_scene)
		{
			const auto phase = a_scene.startPhase != NONE ? a_scene.startPhase : a_scene.currentActivePhase;
			return static_cast<std::uint16_t>(std::min<std::uint32_t>(phase, Protocol::MAX_SCENE_PHASE));
		}

		// The aliases of its quest that a scene has a part for. Its own list of actors is empty in many (the walk to Sanctuary's
		// second scene and the stops on its way): its actions name them.
		std::vector<std::uint32_t> CastOf(const RE::BGSScene& a_scene)
		{
			std::vector<std::uint32_t> cast{ a_scene.actors.begin(), a_scene.actors.end() };
			for (const auto action : a_scene.actions) {
				if (action && !std::ranges::contains(cast, action->actorID)) {
					cast.push_back(action->actorID);
				}
			}
			return cast;
		}

		// A scene that goes from its first phase to its last, of NPCs alone. One with our player in it is each game's own, one
		// that repeats or is spoken into the air has no "how far".
		bool Follows(const RE::BGSScene& a_scene)
		{
			using FLAG = RE::BGSScene::FLAG;
			if (!Protocol::IsShareableRef(a_scene.GetFormID()) || a_scene.phases.empty() || !QuestSync::SharesScenesOf(a_scene.parentQuest) ||
				(a_scene.niFlags.flags & static_cast<std::uint32_t>(RE::BGSScene::BOOL_BITS::kRandom)) != 0) {
				return false;
			}
			for (const auto flag : { FLAG::kRepeats, FLAG::kPlayerDialogue, FLAG::kPlayerRadioStation, FLAG::kBroadCastScene }) {
				if (Is(a_scene, flag)) {
					return false;
				}
			}
			return std::ranges::none_of(CastOf(a_scene), [&](std::uint32_t a_alias) {
				const auto ref = a_scene.parentQuest->GetAliasedRef(a_alias).get();
				return ref && ref->IsPlayerRef();
			});
		}

		bool Played(const RE::BGSScene& a_scene)
		{
			return std::ranges::any_of(CastOf(a_scene), [&](std::uint32_t a_alias) {
				const auto ref = a_scene.parentQuest->GetAliasedRef(a_alias).get();
				const auto id = ref ? NpcSync::SessionId(ref->GetFormID()) : 0;
				return id && NpcSync::RunsLocally(id) && ref->Get3D();
			});
		}

		SceneFollow::Ours OursOf(std::uint32_t a_scene)
		{
			const auto scene = RE::TESForm::GetFormByID<RE::BGSScene>(a_scene);
			if (!scene || !Follows(*scene)) {
				return {};
			}
			constexpr std::uint16_t RUNNING = 1;
			const auto              quest = scene->parentQuest;
			return {
				.running = (quest->data.flags & RUNNING) != 0,
				.active = Active(*scene),
				.phase = PhaseOf(*scene),
				.played = Played(*scene),
			};
		}

		void Do(const SceneFollow::Act& a_act)
		{
			using Kind = SceneFollow::Act::Kind;
			const auto scene = RE::TESForm::GetFormByID<RE::BGSScene>(a_act.scene);
			if (!scene || (a_act.kind != Kind::kStop && a_act.phase >= scene->phases.size())) {
				return;
			}
			const auto name = scene->GetFormEditorID();
			const auto was = PhaseOf(*scene);
			switch (a_act.kind) {
			case Kind::kStop:
				scene->SetSceneActive(false);  // as its own end: the end's script runs, and its actors are let go
				REX::INFO("SceneSync: {:08X} '{}' was over in the game that ran its NPCs: ours, in phase {}, is ended", a_act.scene, name ? name : "", was);
				break;
			case Kind::kStart:
				// As the engine's own "start scene" action does (+4183D0): the scene's next update goes to startPhase (+636B20).
				scene->ResetAllSceneActions();
				scene->SetSceneActive(true);
				if (!Active(*scene)) {
					REX::WARN("SceneSync: {:08X} '{}' would not start here", a_act.scene, name ? name : "");
					break;
				}
				[[fallthrough]];
			case Kind::kMove:
				scene->startPhase = a_act.phase;
				REX::INFO("SceneSync: {:08X} '{}' goes on here in phase {}, where the game that ran its NPCs had it ({})", a_act.scene, name ? name : "", a_act.phase,
					a_act.kind == Kind::kStart ? "it was not going on here" : std::format("ours was in {}", was));
				break;
			}
		}
	}

	std::vector<Protocol::ScenePhase> Frame()
	{
		const auto now = Clock::now();
		if (now - lookedAt < SceneFollow::EVERY) {
			return {};
		}
		lookedAt = now;
		for (const auto& act : book.Apply(OursOf)) {
			Do(act);
		}
		std::vector<SceneFollow::Seen> playing;
		for (const auto& [id, actor] : NpcSync::RunHere()) {
			const auto scene = actor->GetCurrentScene();
			if (scene && std::ranges::none_of(playing, [&](const auto& a_seen) { return a_seen.scene == scene->GetFormID(); }) && Active(*scene) && Follows(*scene)) {
				playing.push_back({ scene->GetFormID(), PhaseOf(*scene) });
			}
		}
		auto words = book.Tell(playing, OursOf, now);
		for (const auto& word : words) {
			REX::DEBUG("SceneSync: told: {:08X} {} {}", word.scene, word.over ? "is over after phase" : "is in phase", word.phase);
		}
		return words;
	}

	void Hear(const Protocol::ScenePhase& a_word)
	{
		REX::DEBUG("SceneSync: player {}: {:08X} {} {}", a_word.playerId, a_word.scene, a_word.over ? "is over after phase" : "is in phase", a_word.phase);
		book.Hear(a_word, Clock::now());
	}

	std::string Describe(std::uint32_t a_scene)
	{
		const auto scene = RE::TESForm::GetFormByID<RE::BGSScene>(a_scene);
		const auto quest = scene ? scene->parentQuest : nullptr;
		if (!quest) {
			return "error: no such scene";
		}
		const auto ours = OursOf(a_scene);
		auto       out = std::format("{:08X} niFlags={:X} flags={:X} phase={} start={} of {} quest={:08X} questFlags={:04X} stage={} follows={} shared={} running={} active={} played={} cast:", a_scene,
				  scene->niFlags.flags, scene->flags, static_cast<std::int32_t>(scene->currentActivePhase), static_cast<std::int32_t>(scene->startPhase), scene->phases.size(), quest->GetFormID(),
				  quest->data.flags, quest->currentStage, Follows(*scene), QuestSync::SharesScenesOf(quest), ours.running, ours.active, ours.played);
		for (const auto alias : CastOf(*scene)) {
			const auto ref = quest->GetAliasedRef(alias).get();
			out += std::format(" {}={:08X}", alias, ref ? ref->GetFormID() : 0);
		}
		return out;
	}

	void Reset()
	{
		book.Clear();
	}
}
