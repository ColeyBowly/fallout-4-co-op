#pragma once

#include "game/VoiceRamp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

// How a friend's voice sounds from where they stand (VoicePlace.h says where that is): put to a side, duller behind us or
// through a wall, or as a Pip-Boy radio call when they are too far to be heard. One Talker for each friend: it holds what came
// of their voice, plays it 10 ms at a time and adds it to the mix (VoiceOutput.cpp). Everything that changes glides there, so
// a turn of the head or a corner walked round never clicks. No game types: tests/VoiceSoundTests.cpp.
namespace VoiceSound
{
	inline constexpr std::uint32_t SAMPLE_RATE = 24000;  // Steam resamples to whatever we ask for
	inline constexpr std::size_t   BLOCK = SAMPLE_RATE / 100;  // 10 ms, the piece the mix is made in
	inline constexpr float         RATE = static_cast<float>(SAMPLE_RATE);

	constexpr std::size_t Samples(int a_ms) { return static_cast<std::size_t>(SAMPLE_RATE) * static_cast<std::size_t>(a_ms) / 1000; }

	// Where a voice comes from and how, as VoicePlace works it out. As made: plain, in the middle, at full level.
	struct Place
	{
		float nearby = 1.0f;  // how loud the voice itself is here, 0 to 1 (by distance)
		float side = 0.0f;    // -1 all to our left, 1 all to our right
		float behind = 0.0f;  // 1 straight behind us
		float wall = 0.0f;    // 1 with a wall between us
		float radio = 0.0f;   // 1 heard over the radio instead
		float volume = 1.0f;  // the player's setting, for both
		bool  operator==(const Place&) const = default;
	};

	inline constexpr float SIDE_MOST = 0.7f;        // of the way to one ear: the far ear is then 12 dB down, never silent
	inline constexpr float BEHIND_GAIN = 0.8f;      // 2 dB quieter straight behind
	inline constexpr float WALL_GAIN = 0.7f;        // 3 dB quieter through a wall
	inline constexpr float OPEN_HZ = 11000.0f;      // all there is of a voice at this rate
	inline constexpr float BEHIND_HZ = 5000.0f;
	inline constexpr float WALL_HZ = 1100.0f;
	inline constexpr float RADIO_LOW_HZ = 450.0f;
	inline constexpr float RADIO_HIGH_HZ = 2800.0f;
	inline constexpr float RADIO_DRIVE = 4.0f;      // how hard the call is pressed into its limit
	inline constexpr float RADIO_LEVEL = 0.2f;      // and that limit: -14 dB, under a voice beside us
	inline constexpr float SIDE_SECONDS = 0.03f;    // the glides, each the time to cover 63 % of the way
	inline constexpr float WALL_SECONDS = 0.15f;
	inline constexpr float RADIO_SECONDS = 0.12f;

	// How loud each ear hears a voice at a side: constant power, 1 in both straight ahead.
	struct Ears
	{
		float left = 1.0f;
		float right = 1.0f;
	};
	inline Ears EarsAt(float a_side)
	{
		const float turn = (std::clamp(a_side, -1.0f, 1.0f) * SIDE_MOST + 1.0f) * std::numbers::pi_v<float> / 4.0f;
		return { std::numbers::sqrt2_v<float> * std::cos(turn), std::numbers::sqrt2_v<float> * std::sin(turn) };
	}

	// The highest tone left of a voice behind us or a wall: the two take their share together, in octaves.
	inline float CutoffAt(float a_behind, float a_wall)
	{
		return OPEN_HZ * std::pow(BEHIND_HZ / OPEN_HZ, std::clamp(a_behind, 0.0f, 1.0f)) * std::pow(WALL_HZ / OPEN_HZ, std::clamp(a_wall, 0.0f, 1.0f));
	}

	// A second-order filter that stays steady while its tone moves (Zavalishin's topology-preserving state variable filter,
	// written from its equations).
	class Filter
	{
	public:
		explicit Filter(float a_hz = OPEN_HZ) { Set(a_hz); }

		void Set(float a_hz)
		{
			const float g = std::tan(std::numbers::pi_v<float> * std::clamp(a_hz, 20.0f, RATE * 0.47f) / RATE);
			first = 1.0f / (1.0f + g * (g + DAMPING));
			second = g * first;
			third = g * second;
		}

		float Low(float a_in)
		{
			Step(a_in);
			return low;
		}

		float High(float a_in)
		{
			Step(a_in);
			return a_in - DAMPING * band - low;
		}

		// What rings on below hearing is let go: numbers that small are slow to work with.
		void Settle()
		{
			if (std::abs(one) < 1e-12f) {
				one = 0.0f;
			}
			if (std::abs(two) < 1e-12f) {
				two = 0.0f;
			}
		}

		void Clear() { one = two = low = band = 0.0f; }

	private:
		static constexpr float DAMPING = std::numbers::sqrt2_v<float>;  // Butterworth: flat up to its tone

		void Step(float a_in)
		{
			const float in = a_in - two;
			band = first * one + second * in;
			low = two + second * one + third * in;
			one = 2.0f * band - one;
			two = 2.0f * low - two;
		}

		float first = 0.0f;
		float second = 0.0f;
		float third = 0.0f;
		float one = 0.0f;
		float two = 0.0f;
		float low = 0.0f;
		float band = 0.0f;
	};

	// A value on its way to another, a sample (or a_every of them) at a time.
	class Glide
	{
	public:
		explicit Glide(float a_seconds, float a_every = 1.0f) :
			share(1.0f - std::exp(-a_every / (a_seconds * RATE))) {}

		float To(float a_target)
		{
			const float left = a_target - now;
			now = std::abs(left) < 1e-6f ? a_target : now + left * share;  // there in the end, not ever nearer
			return now;
		}

		void  Jump(float a_target) { now = a_target; }
		float Now() const { return now; }

	private:
		float share;
		float now = 0.0f;
	};

	// The radio opening and closing: a breath of band-limited noise made here, no sound of the game's.
	class Squelch
	{
	public:
		static constexpr std::size_t OPEN = Samples(60);
		static constexpr std::size_t CLOSE = Samples(110);
		static constexpr float       LEVEL = 0.05f;

		void Open() { Start(OPEN); }
		void Close() { Start(CLOSE); }
		bool Playing() const { return at < length; }
		void Clear() { at = length = 0; }

		float Next()
		{
			if (!Playing()) {
				return 0.0f;
			}
			// Up in 3 ms, on for half its time, and gone by its end.
			const float t = static_cast<float>(at) / static_cast<float>(length);
			const float rise = (std::min)(static_cast<float>(at) / static_cast<float>(Samples(3)), 1.0f);
			const float fall = t < 0.5f ? 1.0f : 0.5f + 0.5f * std::cos((t - 0.5f) * 2.0f * std::numbers::pi_v<float>);
			++at;
			noise ^= noise << 13;
			noise ^= noise >> 17;
			noise ^= noise << 5;
			const float white = static_cast<float>(noise) / 2147483648.0f - 1.0f;
			return low.Low(high.High(white)) * rise * fall * LEVEL;
		}

	private:
		void Start(std::size_t a_length)
		{
			at = 0;
			length = a_length;
			low.Clear();
			high.Clear();
		}

		std::size_t   at = 0;
		std::size_t   length = 0;
		std::uint32_t noise = 0x2F6E2B1u;
		Filter        low{ RADIO_HIGH_HZ };
		Filter        high{ RADIO_LOW_HZ * 1.6f };
	};

	// One voice through its place, added to a stereo mix.
	class Chain
	{
	public:
		// The next sound starts from silence: it is at its place from its first sample.
		void Jump(const Place& a_place)
		{
			const auto ears = EarsAt(a_place.side);
			const float level = LevelAt(a_place);
			left.Jump(ears.left * level);
			right.Jump(ears.right * level);
			behind.Jump(a_place.behind);
			wall.Jump(a_place.wall);
			radio.Jump(a_place.radio);
			volume.Jump(a_place.volume);
			for (auto* filter : { &voice, &callLow, &callHigh, &callOut }) {
				filter->Clear();
			}
		}

		// a_in in full scale 1, a_squelch on top of it over the radio; a_out twice as long, left and right.
		void Add(std::span<const float> a_in, Squelch& a_squelch, const Place& a_place, std::span<float> a_out)
		{
			const auto ears = EarsAt(a_place.side);
			const float level = LevelAt(a_place);
			Ears       sum{ 0.0f, 0.0f };
			for (std::size_t i = 0; i < a_in.size(); ++i) {
				if (i % STEP == 0) {
					const float cutoff = CutoffAt(behind.To(a_place.behind), wall.To(a_place.wall));
					if (cutoff != tone) {
						tone = cutoff;
						voice.Set(cutoff);
					}
				}
				const float share = radio.To(a_place.radio);
				const float loud = volume.To(a_place.volume);
				const float plain = voice.Low(a_in[i]) * (1.0f - share);
				float       call = a_squelch.Next();
				if (share > 0.0f) {
					call += callOut.Low(std::tanh(callLow.Low(callHigh.High(a_in[i])) * RADIO_DRIVE) * RADIO_LEVEL) * share;
				}
				const float inLeft = plain * left.To(ears.left * level) + call;
				const float inRight = plain * right.To(ears.right * level) + call;
				a_out[i * 2] += inLeft * loud;
				a_out[i * 2 + 1] += inRight * loud;
				sum.left += inLeft * inLeft;
				sum.right += inRight * inRight;
			}
			const float count = static_cast<float>((std::max<std::size_t>)(a_in.size(), 1));
			heard = { (std::max)(std::sqrt(sum.left / count), heard.left * 0.9f), (std::max)(std::sqrt(sum.right / count), heard.right * 0.9f) };
			for (auto* filter : { &voice, &callLow, &callHigh, &callOut }) {
				filter->Settle();
			}
		}

		// How loud each ear has been in the last moment, before the volume.
		Ears Heard() const { return heard; }

	private:
		static constexpr std::size_t STEP = 24;  // the filter's tone moves each millisecond

		static float LevelAt(const Place& a_place)
		{
			return a_place.nearby * (1.0f - (1.0f - BEHIND_GAIN) * a_place.behind) * (1.0f - (1.0f - WALL_GAIN) * a_place.wall);
		}

		Glide  left{ SIDE_SECONDS };
		Glide  right{ SIDE_SECONDS };
		Glide  behind{ SIDE_SECONDS, static_cast<float>(STEP) };
		Glide  wall{ WALL_SECONDS, static_cast<float>(STEP) };
		Glide  radio{ RADIO_SECONDS };
		Glide  volume{ SIDE_SECONDS };
		float  tone = OPEN_HZ;  // the voice filter's now
		Filter voice{ OPEN_HZ };
		Filter callHigh{ RADIO_LOW_HZ };
		Filter callLow{ RADIO_HIGH_HZ };
		Filter callOut{ 3400.0f };
		Ears   heard{ 0.0f, 0.0f };
	};

	// What came of one friend's voice, and playing it: pieces come in bursts and late, and go out evenly.
	class Talker
	{
	public:
		static constexpr std::size_t LEAD = Samples(80);       // held back as they begin, so the next pieces are there in time
		static constexpr std::size_t LATE_LEAD = LEAD * 2;     // after a piece came too late, so a poor connection isn't choppy
		static constexpr std::size_t SHORT = Samples(100);     // and this much longer when no more comes: a word under 80 ms. More than the
		                                                       // device takes at once as it starts, or the wait would be over before it began
		static constexpr std::size_t OVER = Samples(250);      // nothing for this long: they have stopped talking
		static constexpr std::size_t CATCH_UP = Samples(180);  // further behind than this, what is silent is passed over
		static constexpr std::size_t MOST = Samples(1000);     // and past this (our game stood still), what is old is
		static constexpr float       SILENT = 0.003f;          // -50 dB

		enum class State : std::uint8_t
		{
			kIdle,
			kFilling,  // holding back the first pieces
			kPlaying,
			kDry,      // ran out: late, or they stopped
		};

		struct Counts
		{
			std::uint32_t starts = 0;     // began from silence
			std::uint32_t underruns = 0;  // ran out in the middle
			std::uint32_t skipped = 0;    // blocks passed over to catch up
		};

		void Push(std::span<const std::int16_t> a_samples)
		{
			if (head > 0 && head == held.size()) {
				held.clear();
				head = 0;
			} else if (head >= MOST) {
				held.erase(held.begin(), held.begin() + static_cast<std::ptrdiff_t>(head));
				head = 0;
			}
			held.insert(held.end(), a_samples.begin(), a_samples.end());
		}

		void SetPlace(const Place& a_place) { place = a_place; }

		// Nothing more of what waits, but the next 10 ms to fade out in.
		void Stop() { held.resize(head + (std::min)(Waiting(), BLOCK)); }

		// Whether there is anything to play: not until the next piece, once this says so.
		bool Active() const { return state != State::kIdle || Waiting() != 0 || squelch.Playing(); }

		std::size_t   Waiting() const { return held.size() - head; }
		State         Now() const { return state; }
		const Counts& Count() const { return counts; }
		Ears          Level() const { return state == State::kIdle ? Ears{ 0.0f, 0.0f } : chain.Heard(); }

		// The next 10 ms, added to a_out (BLOCK samples each for left and right).
		void Render(std::span<float, BLOCK * 2> a_out)
		{
			std::array<float, BLOCK> block{};
			switch (state) {
			case State::kIdle:
				if (Waiting() == 0) {
					break;
				}
				chain.Jump(place);
				if (place.radio > 0.5f) {
					squelch.Open();
				}
				++counts.starts;
				Fill(LEAD);
				break;
			case State::kFilling:
				waited += BLOCK;
				break;
			case State::kPlaying:
				break;
			case State::kDry:
				waited += BLOCK;
				if (Waiting() != 0) {
					++counts.underruns;
					Fill(LATE_LEAD);
				} else if (waited >= OVER) {
					state = State::kIdle;
					if (place.radio > 0.5f) {
						squelch.Close();
					}
				}
				break;
			}
			bool begins = false;
			if (state == State::kFilling && (Waiting() >= lead || waited >= lead + SHORT)) {
				state = State::kPlaying;
				begins = true;
			}
			if (state == State::kPlaying) {
				Take(block, begins);
			}
			if (Active()) {
				chain.Add(block, squelch, place, a_out);
			}
		}

	private:
		void Fill(std::size_t a_lead)
		{
			state = State::kFilling;
			lead = a_lead;
			waited = 0;
		}

		void Take(std::array<float, BLOCK>& a_block, bool a_begins)
		{
			std::array<std::int16_t, BLOCK> taken{};
			if (Waiting() > MOST) {
				// From the old to the new, one fading over the other.
				const std::size_t from = held.size() - LEAD;
				counts.skipped += static_cast<std::uint32_t>((from - head) / BLOCK);
				for (std::size_t i = 0; i < BLOCK; ++i) {
					const float share = static_cast<float>(i) / static_cast<float>(BLOCK);
					taken[i] = static_cast<std::int16_t>(static_cast<float>(held[head + i]) * (1.0f - share) + static_cast<float>(held[from + i]) * share);
				}
				head = from + BLOCK;
			} else {
				while (Waiting() > CATCH_UP && Rms(std::span{ held }.subspan(head, BLOCK)) < SILENT) {
					head += BLOCK;
					++counts.skipped;
				}
				const std::size_t count = (std::min)(Waiting(), BLOCK);
				std::copy_n(held.begin() + static_cast<std::ptrdiff_t>(head), count, taken.begin());
				head += count;
				if (Waiting() == 0) {
					VoiceRamp::FadeOut(std::span{ taken }.first(count));
					state = State::kDry;
					waited = 0;
				}
			}
			if (a_begins) {
				VoiceRamp::FadeIn(taken);
			}
			std::ranges::transform(taken, a_block.begin(), [](std::int16_t a_sample) { return static_cast<float>(a_sample) / 32768.0f; });
		}

		static float Rms(std::span<const std::int16_t> a_samples)
		{
			double sum = 0.0;
			for (const auto sample : a_samples) {
				sum += static_cast<double>(sample) * sample;
			}
			return static_cast<float>(std::sqrt(sum / static_cast<double>(a_samples.size())) / 32768.0);
		}

		std::vector<std::int16_t> held;  // what came, from head on still to be played
		std::size_t               head = 0;
		State                     state = State::kIdle;
		std::size_t               lead = LEAD;
		std::size_t               waited = 0;
		Place                     place;
		Chain                     chain;
		Squelch                   squelch;
		Counts                    counts;
	};

	// The mix to the device's samples: past -4 dB it bends, ever more, instead of being cut off flat, so two friends at once, or
	// a voice turned up past 100 %, don't crackle.
	inline std::int16_t ToSample(float a_mixed)
	{
		constexpr float KNEE = 0.6f;
		const float     over = (std::max)(std::abs(a_mixed) - KNEE, 0.0f) / (1.0f - KNEE);
		const float     bent = (std::min)(std::abs(a_mixed), KNEE) + (1.0f - KNEE) * over / (1.0f + over);
		return static_cast<std::int16_t>(std::copysign(bent, a_mixed) * 32767.0f);
	}
}
