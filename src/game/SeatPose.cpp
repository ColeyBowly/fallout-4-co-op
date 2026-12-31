#include "game/SeatPose.h"

#include "game/IdleFile.h"
#include "game/Puppets.h"
#include "game/Seats.h"

namespace SeatPose
{
	namespace
	{
		SeatMotion::Files FilesFor(const RE::TESFurniture* a_base, RE::Actor* a_actor)
		{
			const auto npc = a_actor->GetNPC();
			const auto race = a_actor->race;
			if (!npc || !race || a_actor->IsChild()) {
				return {};
			}
			const bool female = npc->IsFemale();
			const auto project = race->behaviorGraphProjectName[female ? 1 : 0].c_str();
			if (!project || !NpcWork::Human(project)) {
				return {};
			}
			for (std::uint32_t i = 0; i < a_base->GetNumKeywords(); ++i) {
				const auto keyword = a_base->GetKeywordAt(i).value_or(nullptr);
				if (keyword && keyword->formEditorID.c_str()) {
					if (const auto files = SeatMotion::For(keyword->formEditorID.c_str(), female); files.folder) {
						return files;
					}
				}
			}
			return {};
		}
	}

	void Pose::Cancel(RE::Actor* a_actor, WorkPose::Pose& a_work, bool a_keepHeld)
	{
		if (Playing() && a_actor) {
			IdleFile::Stop(a_actor);
			a_work.Rest(a_actor, false);
			if (!a_keepHeld) {
				Puppets::Hold(a_actor, false);
			}
		}
		*this = {};
	}

	StandInSeat::Act Pose::Frame(RE::Actor* a_actor, RE::TESObjectREFR* a_target, RE::TESObjectREFR* a_in, std::uint8_t a_marker,
		const StandInSeat::Facts& a_facts, bool a_allowed, const RE::NiPoint3& a_spot, Clock::time_point a_now, WorkPose::Pose& a_work)
	{
		using enum SeatMotion::Phase;
		const auto root = a_actor->Get3D();
		const auto process = a_actor->currentProcess;
		SeatMotion::Facts facts;
		facts.act = StandInSeat::Choose(a_facts);
		facts.allowed = a_allowed && a_facts.ready && !a_facts.inArmor && process && process->high && root && root == figure;
		facts.wanted = a_facts.wanted;
		facts.standing = !a_in && !a_work.On() && facts.allowed && a_actor->DoGetSitSleepState() == RE::SIT_SLEEP_STATE::kNormal;
		facts.occupied = a_facts.inTarget;
		figure = root;

		const bool entering = facts.act == StandInSeat::Act::kEnter && !a_facts.tries && (track.stood || track.waitingFor || track.phase == kIn);
		const bool leaving = !facts.wanted && (track.seated || track.phase == kOut);
		const auto old = leaving ? seat.get() : RE::NiPointer<RE::TESObjectREFR>{};
		const auto ref = leaving ? old.get() : a_target;
		if (leaving) {
			a_marker = track.place.marker;
		}
		if (facts.allowed && ref && (entering || leaving || track.seated || track.confirmBy != Clock::time_point{}) && Seats::Usable(ref, a_actor)) {
			const auto base = static_cast<const RE::TESFurniture*>(ref->GetObjectReference());
			if (a_marker == Protocol::Seat::NO_MARKER && base->markersArray.size() == 1) {
				a_marker = 0;
			}
			if (entering && !Playing()) {
				facts.files = FilesFor(base, a_actor);
			}
			if (a_marker == Protocol::Seat::NO_MARKER && base->markersArray.size() > 1) {
				const auto& at = ref->data.location;
				facts.place = { ref->GetFormID(), a_marker };
				facts.near = SeatMotion::Near(previous.GetDistance(at), a_spot.GetDistance(at), previous.GetDistance(a_spot));
			} else if (a_marker < base->markersArray.size()) {
				// SnapIntoInteraction (+BB33A0, ID 2227202) -> Actor slot CD -> InitializeChairBedQuickPosition
				// (+C62D70): marker by index (+44C7F0), transformed by the furniture, including its scale.
				const auto& marker = base->markersArray[a_marker];
				const auto& world = ref->Get3D()->world;
				const auto  at = world * marker.position;
				facts.place = { ref->GetFormID(), a_marker };
				facts.near = SeatMotion::Near(previous.GetDistance(at), a_spot.GetDistance(at), previous.GetDistance(a_spot));
				if (entering) {
					anchor = at;
					const auto forward = world.rotate * RE::NiPoint3{ std::sin(marker.heading), std::cos(marker.heading), 0 };
					heading = std::atan2(forward.x, forward.y);
					facts.near = facts.near && a_actor->data.location.GetDistance(at) <= SeatMotion::NEAR;
				}
				// No early claim. Fall back if someone sat there while the file was playing.
				if (a_in) {
					facts.available = ref == a_in && ((track.seated && !leaving) || Seats::MarkerOf(ref, a_actor) == a_marker);
				} else {
					facts.available = Seats::MarkerFree(ref, a_marker);
				}
			}
		}
		previous = a_spot;
		const auto step = track.Frame(facts, a_now);
		if (step.wait) {
			return StandInSeat::Act::kHold;
		}
		if (step.stop) {
			IdleFile::Stop(a_actor);
			a_work.Rest(a_actor, false);
			REX::INFO("SeatPose: {:08X} over after {:.2f}s, {}: smooth={} allowed={} near={} available={} place={:08X}/{} wanted={} act={}", a_actor->GetFormID(),
				std::chrono::duration<float>(track.last - track.began).count(), step.snap ? "seated" : "cut short or up", track.smooth, facts.allowed, facts.near, facts.available, facts.place.ref, facts.place.marker,
				facts.wanted, std::to_underlying(facts.act));
			if (step.snap) {
				a_actor->SetPosition(anchor, true);
				a_actor->SetHeading(heading);
			}
		}
		if (!Playing()) {
			return facts.act;
		}
		const bool in = track.phase == kIn;
		if (step.start) {
			seat = ref->GetHandle();
			a_work.End(a_actor);
			if (!in) {
				anchor = a_actor->data.location;
				heading = a_actor->data.angle.z;
				// StandUp (StopInteractingQuick, +CDBFA0, ID 2231227) owns the release. If it takes another frame, let the ordinary rule check again then.
				facts.act = StandInSeat::Act::kFollow;
				if (!Puppets::StandUp(a_actor) || Puppets::FurnitureOf(a_actor)) {
					track = {};
					return facts.act;
				}
			}
			const auto path = std::format(R"(Actors\Character\Animations\Furniture\{}\{}.hkx)", track.files.folder, in ? "EnterFromStand" : "ExitToStand");
			const auto result = IdleFile::Play(a_actor, path, false);
			REX::INFO("SeatPose: {:08X} {} at {:08X} marker {} ({:.1f},{:.1f},{:.1f} yaw {:.3f}), {} {:.3f}s: {}", a_actor->GetFormID(),
				in ? "in" : "out", track.place.ref, track.place.marker, anchor.x, anchor.y, anchor.z, heading, track.files.folder, in ? track.files.in : track.files.out, result);
			if (!result.starts_with("asked")) {
				track = {};
				return facts.act;
			}
			Puppets::Hold(a_actor, true);
		}
		a_work.Rest(a_actor, true);
		// From the frame it was asked for: the engine keeps the file's name in loadingDynamicIdleFilename for as long as it plays, so
		// that says nothing of when it arrived (two games, 2026-12-31).
		const auto at = SeatMotion::At({ anchor.x, anchor.y, heading }, track.files, in, step.seconds);
		// Same controller warp as Puppets (+C60B50, ID 2229706). No velocity carried into the snap.
		a_actor->SetPosition({ at.x, at.y, anchor.z }, true);
		a_actor->SetHeading(at.heading);
		return StandInSeat::Act::kHold;
	}

	std::string Pose::Describe() const
	{
		return std::format("motion={} ref={:08X} marker={} file={} elapsed={:.2f}",
			track.phase == SeatMotion::Phase::kIn ? "in" : Playing() ? "out" : track.seated ? "seated" : track.waitingFor ? "marker" : track.stood ? "ready" : "snap",
			track.place.ref, track.place.marker, track.files.folder ? track.files.folder : "-",
			Playing() ? std::chrono::duration<float>(track.last - track.began).count() : 0.f);
	}
}
