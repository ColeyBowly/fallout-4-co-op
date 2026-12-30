#include "game/Voice.h"

#include "Config.h"
#include "game/ClickWatch.h"
#include "game/Hotkeys.h"
#include "game/Hud.h"
#include "game/Party.h"
#include "game/RemotePlayers.h"
#include "game/SaveGuard.h"
#include "game/UiPages.h"
#include "game/VoiceGate.h"
#include "game/VoiceLevel.h"
#include "game/VoiceMicGate.h"
#include "game/VoiceOutput.h"
#include "game/VoicePlace.h"
#include "game/VoiceSteps.h"
#include "steam/SteamApi.h"

namespace Voice
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		using VoiceGate::Mic;
		using namespace std::chrono_literals;

		constexpr float         UNITS_TO_METERS = 0.0142875f;
		constexpr float         MOUTH_HEIGHT = 105.0f;  // above a stand-in's feet
		constexpr std::uint32_t LOOPBACK_ID = 0xFFFFFFFF;
		constexpr float         INAUDIBLE = 0.02f;
		constexpr auto          HEARD_FOR = 1500ms;  // after the last of a friend's pieces their place is still followed: what plays, and the radio's end
		constexpr auto          SHOWN_FOR = 500ms;   // and their name shown, over the pauses in a sentence
		constexpr float         TALKING_DB = -50.0f;

		// A friend whose voice we have heard.
		struct Friend
		{
			Clock::time_point lastPiece{};
			Clock::time_point lastSpeech{};  // the last of them that was more than their room
			Clock::time_point nextWall{};
			VoicePlace::Radio radio;
			VoiceSound::Place place;
		};

		// The dev channel's made voice (Say), instead of one over the wire.
		struct Made
		{
			std::uint32_t     id = 0;
			Clock::time_point next{};
			Clock::time_point until{};
			std::uint32_t     at = 0;  // samples so far
		};

		Mic                                    mic = Mic::kOff;
		bool                                   mayTalkNow = false;
		bool                                   sending = false;  // what we say goes out now: not while the open mic's gate is closed
		VoiceLevel::Meter                      meter;  // this press's level
		VoiceMicGate::Gate                     gate;   // the open mic's
		Clock::time_point                      stoppedAt{};  // when the tail began
		Clock::time_point                      askedAt{};    // when Steam was last asked for our voice
		bool                                   forceTalk = false;
		bool                                   loopback = false;
		bool                                   micTest = false;
		bool                                   meterAlone = false;
		std::map<std::uint32_t, Friend>        friends;
		std::optional<Made>                    made;
		std::vector<std::vector<std::uint8_t>> outgoing;
		std::vector<std::uint8_t>              captureBuffer(8192);
		std::vector<std::int16_t>              pcmBuffer(VoiceSound::SAMPLE_RATE);  // one second
		VoiceOutput::Counts                    noted;  // what ClickWatch and the log have been told

		std::uint64_t bytesSent = 0;
		std::uint64_t bytesHeard = 0;
		std::uint32_t tooFar = 0;
		std::uint32_t decodeErrors = 0;
		std::uint32_t wallLooks = 0;
		int           lastResult = -1;

		const SteamApi::Api* VoiceApi()
		{
			const auto api = SteamApi::Get();
			return api && api->StartVoiceRecording ? api : nullptr;
		}

		std::pair<std::uint32_t, std::uint32_t> SpaceOf(const RE::Actor* a_actor)
		{
			const auto cell = a_actor ? a_actor->GetParentCell() : nullptr;
			if (!cell) {
				return { 0, 0 };
			}
			if (cell->IsInterior()) {
				return { cell->GetFormID(), 0 };
			}
			return { 0, cell->worldSpace ? cell->worldSpace->GetFormID() : 0 };
		}

		// Whether something that dulls a voice stands between two points, by the engine's own pick through the cell's physics (as
		// Party's SurfaceAlong and SafeSpots' Ray). People, our own body and loose things are passed through. Nothing: the frame's time for
		// picks is used up, and it is not known now.
		std::optional<bool> Walled(RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_from, const RE::NiPoint3& a_to)
		{
			const auto  line = a_to - a_from;
			const float length = line.Length();
			float       start = 0.0f;
			for (int passed = 0; passed < 8 && start < length; ++passed) {
				RE::bhkPickData pick;
				pick.SetStartEnd(a_from + line * (start / length), a_to);
				static_cast<void>(a_cell->Pick(pick));  // what it hit is read from the result below
				if (pick.pickFailed) {
					return std::nullopt;
				}
				if (!pick.HasHit()) {
					return false;
				}
				if (VoicePlace::Dulls(static_cast<std::uint32_t>(pick.result.hitBodyInfo.shapeCollisionFilterInfo.val().GetCollisionLayer()))) {
					return true;
				}
				const float fraction = pick.GetHitFraction();
				if (!std::isfinite(fraction)) {
					return std::nullopt;
				}
				start += std::clamp(fraction, 0.0f, 1.0f) * (length - start) + 2.0f;
			}
			return false;
		}

		// How much of a wall there is between the camera and a friend's mouth: one ray, and two more beside it when that one is stopped.
		std::optional<float> WallTo(RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_ear, const RE::NiPoint3& a_mouth)
		{
			const float flat = std::hypot(a_mouth.x - a_ear.x, a_mouth.y - a_ear.y);
			const auto  middle = Walled(a_cell, a_ear, a_mouth);
			if (!middle || !*middle || flat < 1.0f) {
				return middle ? std::optional{ *middle ? 1.0f : 0.0f } : std::nullopt;
			}
			const RE::NiPoint3 aside{ (a_mouth.y - a_ear.y) / flat * VoicePlace::WALL_SIDES, (a_ear.x - a_mouth.x) / flat * VoicePlace::WALL_SIDES, 0.0f };
			const auto         left = Walled(a_cell, a_ear, a_mouth - aside);
			const auto         right = left ? Walled(a_cell, a_ear, a_mouth + aside) : std::nullopt;
			return right ? std::optional{ VoicePlace::WallOf(true, *left, *right) } : std::nullopt;
		}

		// Where a friend is heard from now. a_look: whether to look for a wall too, when it is time.
		void Follow(std::uint32_t a_id, Friend& a_friend, Clock::time_point a_now, bool a_look)
		{
			const auto& config = Config::Get();
			auto&       place = a_friend.place;
			const float volume = static_cast<float>(config.voiceVolume) / 100.0f;
			if (a_id == LOOPBACK_ID || config.voiceRange <= 0.0f) {
				place = { .volume = volume };
				return;
			}
			place.volume = volume;
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto cell = player ? player->GetParentCell() : nullptr;
			if (!cell || Hud::LoadingScreenUp()) {
				return;  // we are nowhere: as they were heard before
			}
			const auto state = RemotePlayers::LastStateOf(a_id);
			const bool here = state && SpaceOf(player) == std::pair{ state->cell, state->worldspace };
			place.nearby = 0.0f;
			if (here) {
				// Their stand-in is where we see them; their latest state is a moment ahead of it.
				const auto   standIn = RemotePlayers::ActorIdOf(a_id);
				const auto   actor = standIn ? SaveGuard::LookUp<RE::Actor>(standIn) : nullptr;
				RE::NiPoint3 mouth = actor && actor->GetParentCell() ? actor->data.location : RE::NiPoint3{ state->x, state->y, state->z };
				place.nearby = VoicePlace::Nearby(player->data.location.GetDistance(mouth) * UNITS_TO_METERS, config.voiceRange);
				mouth.z += MOUTH_HEIGHT;
				const auto look = Party::LookNow(player);
				const auto bearing = VoicePlace::BearingOf({ look.from.x, look.from.y, look.from.z }, { look.direction.x, look.direction.y, look.direction.z }, { mouth.x, mouth.y, mouth.z });
				place.side = bearing.side;
				place.behind = bearing.behind;
				if (a_look && a_now >= a_friend.nextWall && place.nearby > INAUDIBLE && cell->IsAttached()) {
					a_friend.nextWall = a_now + VoicePlace::WALL_EVERY;
					++wallLooks;
					place.wall = WallTo(cell, { look.from.x, look.from.y, look.from.z }, mouth).value_or(place.wall);
				}
			}
			place.radio = config.voiceRadio && a_friend.radio.Update(here, place.nearby, a_now) ? 1.0f : 0.0f;
		}

		bool Audible(const VoiceSound::Place& a_place)
		{
			return a_place.radio > 0.0f || a_place.nearby >= INAUDIBLE;
		}

		// A friend for the piece that came of them, at their place now. Nothing: they are too far away to be heard.
		Friend* Hears(std::uint32_t a_id, Clock::time_point a_now)
		{
			auto& heard = friends[a_id];
			Follow(a_id, heard, a_now, heard.lastPiece + HEARD_FOR < a_now);  // just begun: the wall is there from the first word
			if (!Audible(heard.place)) {
				++tooFar;
				return nullptr;
			}
			VoiceOutput::SetDevice(Config::Get().voiceOutput);
			VoiceOutput::SetPlace(a_id, heard.place);
			return &heard;
		}

		void Hear(std::uint32_t a_id, Friend& a_friend, std::span<const std::int16_t> a_samples, Clock::time_point a_now)
		{
			a_friend.lastPiece = a_now;
			if (VoiceLevel::Dbfs(a_samples) >= TALKING_DB) {
				a_friend.lastSpeech = a_now;
			}
			VoiceOutput::Push(a_id, a_samples);
		}

		// One of Steam's pieces, decoded into pcmBuffer. Empty: it can't be.
		std::span<const std::int16_t> Decode(const SteamApi::Api& a_api, std::span<const std::uint8_t> a_compressed)
		{
			std::uint32_t written = 0;
			const int     result = a_api.DecompressVoice(a_api.user, a_compressed.data(), static_cast<std::uint32_t>(a_compressed.size()),
					pcmBuffer.data(), static_cast<std::uint32_t>(pcmBuffer.size() * sizeof(std::int16_t)), &written, VoiceSound::SAMPLE_RATE);
			if (result != SteamApi::VOICE_OK || written < sizeof(std::int16_t)) {
				++decodeErrors;
				return {};
			}
			return VoiceSteps::Decoded(pcmBuffer, written);
		}

		// Everyone heard lately, each frame while there is anyone: where they are now.
		void FollowAll(Clock::time_point a_now)
		{
			bool looked = false;  // one friend's wall a frame
			for (auto& [id, heard] : friends) {
				if (a_now - heard.lastPiece < HEARD_FOR) {
					const auto next = heard.nextWall;
					Follow(id, heard, a_now, !looked);
					looked = looked || heard.nextWall != next;
					VoiceOutput::SetPlace(id, heard.place);
				}
			}
		}

		bool AnyoneHeard(Clock::time_point a_now)
		{
			return std::ranges::any_of(friends, [&](const auto& a_entry) { return a_now - a_entry.second.lastPiece < HEARD_FOR; });
		}

		// What the playing thread counted, told to the click watch and the log from here.
		void NoteCounts()
		{
			const auto now = VoiceOutput::Count();
			if (now.starts > noted.starts) {
				ClickWatch::Note(ClickRates::Source::kVoiceStart, now.starts - noted.starts);
			}
			if (now.underruns > noted.underruns) {
				ClickWatch::Note(ClickRates::Source::kVoiceUnderrun, now.underruns - noted.underruns);
			}
			if (now.failed > noted.failed) {
				REX::WARN("Voice: could not open an audio output");
			}
			if (now.stuck > noted.stuck) {
				REX::INFO("Voice: the sound device stopped playing; opened again");
			}
			noted = now;
		}

		// 20 ms of a buzz with a voice's pitch, in syllables, as a friend's piece would come.
		void SayNext(Clock::time_point a_now)
		{
			if (a_now >= made->until) {
				made.reset();
				return;
			}
			if (a_now < made->next) {
				return;
			}
			made->next = (std::max)(made->next + 20ms, a_now - 100ms);
			std::array<std::int16_t, VoiceSound::Samples(20)> samples{};
			for (auto& sample : samples) {
				const float t = static_cast<float>(made->at++) / VoiceSound::RATE;
				float       sum = 0.0f;
				for (int h = 1; h <= 20; ++h) {
					sum += std::sin(2.0f * std::numbers::pi_v<float> * 140.0f * static_cast<float>(h) * t) / static_cast<float>(h);
				}
				sample = static_cast<std::int16_t>(std::fmod(t, 0.24f) < 0.18f ? sum * 5000.0f : 0.0f);
			}
			if (const auto heard = Hears(made->id, a_now)) {
				Hear(made->id, *heard, samples, a_now);
			}
		}

		// Not while a box takes text: the talk key may be a letter of what is typed.
		bool TalkKeyDown() { return Hotkeys::Held(Config::Get().keyVoice) && !UiPages::TakesText(); }

		bool TalkKeyHeld()
		{
			return forceTalk || micTest || Config::Get().voiceOpenMic || TalkKeyDown();
		}

		// The open mic sends only what its gate lets through; the key, held, sends all.
		bool Gated()
		{
			return Config::Get().voiceOpenMic && !forceTalk && !TalkKeyDown();
		}

		void Capture(const SteamApi::Api& a_api, bool a_mayTalk, bool a_inSession)
		{
			const bool alone = meterAlone && !RemotePlayers::Any() && !loopback && !micTest && !forceTalk;
			const bool talk = a_mayTalk && (alone ? TalkKeyDown() : TalkKeyHeld());
			const auto now = Clock::now();
			switch (VoiceGate::Next(mic, talk)) {
			case VoiceGate::Change::kStart:
				a_api.StartVoiceRecording(a_api.user);
				a_api.SetInGameVoiceSpeaking(a_api.friends, a_api.GetSteamID(a_api.user), true);
				mic = Mic::kOn;
				meter.Start(now);
				gate.Restart();
				break;
			case VoiceGate::Change::kStop:
				// Steam still hands out the last bit of speech after this.
				a_api.StopVoiceRecording(a_api.user);
				a_api.SetInGameVoiceSpeaking(a_api.friends, a_api.GetSteamID(a_api.user), false);
				mic = Mic::kTail;
				stoppedAt = now;
				REX::INFO("Voice: this press: {}", meter.Describe());  // to set the HUD's thresholds from real values
				break;
			case VoiceGate::Change::kNone:
				break;
			}
			if (!VoiceGate::Ask(mic, now - askedAt)) {
				return;
			}
			askedAt = now;

			std::uint32_t available = 0;
			lastResult = a_api.GetAvailableVoice(a_api.user, &available, nullptr, 0);
			if (mic == Mic::kTail && VoiceGate::TailOver(lastResult, now - stoppedAt)) {
				mic = Mic::kOff;
			}
			if (lastResult != SteamApi::VOICE_OK || available == 0) {
				return;
			}
			// After a stall (a loading screen) Steam can hold more than the buffer; a short buffer
			// would make GetVoice fail every frame without taking anything.
			if (available > captureBuffer.size()) {
				captureBuffer.resize((std::min)(static_cast<std::size_t>(available), std::size_t{ 1 } << 20));
			}
			std::uint32_t written = 0;
			lastResult = a_api.GetVoice(a_api.user, true, captureBuffer.data(), static_cast<std::uint32_t>(captureBuffer.size()), &written, false, nullptr, 0, nullptr, 0);
			if (lastResult != SteamApi::VOICE_OK || written == 0 || written > Protocol::MAX_VOICE_BYTES) {
				return;
			}
			const std::span<const std::uint8_t> piece{ captureBuffer.data(), written };
			// Decoded to measure it (the talk icon, the open mic's gate), and for hearing ourselves.
			const auto samples = Decode(a_api, piece);
			if (mic == Mic::kOn && !samples.empty()) {
				meter.Piece(VoiceLevel::Dbfs(samples), now);
			}
			const bool out = a_inSession && !micTest && RemotePlayers::Any();
			const auto send = [&](std::span<const std::uint8_t> a_piece) {
				if (out) {
					outgoing.push_back(Protocol::Encode(Protocol::VoiceData{ 0, { a_piece.begin(), a_piece.end() } }, Protocol::MessageType::kVoice));
					bytesSent += a_piece.size();
				}
			};
			bool goes = true;
			if (Gated()) {
				const auto pieces = gate.Add(piece, samples, now);
				for (const auto& one : pieces) {
					send(one);
				}
				goes = sending = gate.OpenAt(now);
			} else {
				gate.Restart();
				send(piece);
				sending = mic == Mic::kOn;
			}
			if ((loopback || micTest) && goes && !samples.empty()) {
				if (const auto heard = Hears(LOOPBACK_ID, now)) {
					Hear(LOOPBACK_ID, *heard, samples, now);
				}
			}
		}
	}

	void Frame(bool a_inSession)
	{
		const bool mayTalk = VoiceGate::MayTalk(Config::Get().voiceChat, a_inSession, RemotePlayers::Any(), loopback || micTest || meterAlone);
		mayTalkNow = mayTalk;
		const auto now = Clock::now();
		const bool heard = AnyoneHeard(now);
		if (made) {
			SayNext(now);
		}
		if (VoiceGate::Idle(mayTalk, mic, heard)) {
			sending = false;
			return;
		}
		if (heard) {
			FollowAll(now);
			NoteCounts();
		}
		if (mayTalk || mic != Mic::kOff) {
			if (const auto api = VoiceApi()) {
				Capture(*api, mayTalk, a_inSession);
			}
		}
		if (mic != Mic::kOn) {
			sending = false;
		} else if (Gated() && !gate.OpenAt(now)) {
			sending = false;  // Steam gives nothing while nothing is said
		}
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void Apply(const Protocol::VoiceData& a_voice)
	{
		if (!Config::Get().voiceChat) {
			return;
		}
		bytesHeard += a_voice.data.size();
		const auto api = VoiceApi();
		const auto now = Clock::now();
		const auto heard = api ? Hears(a_voice.playerId, now) : nullptr;
		if (!heard) {
			return;
		}
		if (const auto samples = Decode(*api, a_voice.data); !samples.empty()) {
			Hear(a_voice.playerId, *heard, samples, now);
		}
	}

	void OnPlayerLeft(std::uint32_t a_id)
	{
		friends.erase(a_id);
		VoiceOutput::Drop(a_id);
	}

	void Reset()
	{
		if (const auto api = VoiceApi(); api && mic == Mic::kOn) {
			api->StopVoiceRecording(api->user);
			api->SetInGameVoiceSpeaking(api->friends, api->GetSteamID(api->user), false);
			// Frame still takes the tail Steam records on, out of session so it goes nowhere, rather than
			// leave it to come out at the start of the next thing we say.
			mic = Mic::kTail;
			stoppedAt = Clock::now();
		}
		sending = false;
		made.reset();
		friends.clear();
		VoiceOutput::Close();
		outgoing.clear();
	}

	std::vector<Speaker> Speakers()
	{
		std::vector<Speaker> speakers;
		const auto           now = Clock::now();
		for (const auto& [id, heard] : friends) {
			if (id != LOOPBACK_ID && now - heard.lastSpeech < SHOWN_FOR && Audible(heard.place)) {
				speakers.push_back({ id, heard.place.radio > 0.0f });
			}
		}
		return speakers;
	}

	Talk TalkState()
	{
		return { mayTalkNow, sending, meter.At(Clock::now()) };
	}

	void SetMeterAlone(bool a_on)
	{
		meterAlone = a_on;
	}

	void SetMicTest(bool a_on)
	{
		micTest = a_on;
	}

	bool MicTesting()
	{
		return micTest;
	}

	float MicLevel()
	{
		return meter.LevelAt(Clock::now());
	}

	std::vector<std::string> Outputs()
	{
		return VoiceOutput::Names();
	}

	void SetForceTalk(bool a_on)
	{
		forceTalk = a_on;
	}

	void SetLoopback(bool a_on)
	{
		loopback = a_on;
	}

	bool Say(std::uint32_t a_id, std::chrono::milliseconds a_for)
	{
		if (a_id != 0 && !RemotePlayers::Has(a_id)) {
			return false;
		}
		const auto now = Clock::now();
		made = Made{ a_id != 0 ? a_id : LOOPBACK_ID, now, now + a_for, 0 };
		return true;
	}

	std::string Describe()
	{
		const auto  out = VoiceOutput::Count();
		const auto  now = Clock::now();
		std::string who;
		for (const auto& level : VoiceOutput::Levels()) {
			const auto it = friends.find(level.id);
			if (it == friends.end() || now - it->second.lastPiece > 30s) {
				continue;
			}
			const auto& place = it->second.place;
			who += std::format(" {}: near={:.2f} side={:.2f} behind={:.2f} wall={:.1f} radio={:.0f} left={:.3f} right={:.3f};", level.id == LOOPBACK_ID ? "us" : std::format("player {}", level.id),
				place.nearby, place.side, place.behind, place.wall, place.radio, level.left, level.right);
		}
		return std::format("voice: available={} recording={} tail={} loopback={} sent={} heard={} played={} tooFar={} decodeErrors={} underruns={} devices={} last={} press: {} gate: sending={} room={:.0f} opens={:.0f} openings={} out: "
						   "starts={} skipped={} waiting={}ms starved={}/{}ms opened={} failed={} stuck={} walls={} who:{}",
			VoiceApi() != nullptr, mic == Mic::kOn, mic == Mic::kTail, loopback, bytesSent, bytesHeard, out.blocks, tooFar, decodeErrors, out.underruns, out.open ? 1 : 0, lastResult, meter.Describe(), sending, gate.Room(),
			gate.Opens(), gate.Openings(), out.starts, out.skipped, out.waitingMs, out.starved, out.starvedMs, out.opened, out.failed, out.stuck, wallLooks, who.empty() ? " nobody" : who);
	}
}
