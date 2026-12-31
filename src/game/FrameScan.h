#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>

// The main thread's walks of the loaded cells (HavokGuard) and the forms table (FriendMap).
// Only numbers go from one frame to the next. The caller takes the game's lock anew for each batch.
namespace FrameScan
{
	using Clock = std::chrono::steady_clock;

	// Leave a little of half a millisecond for finishing the last item and letting go of the batch.
	// Always do one, even on a frame that waited for a lock. The item cap bounds a very cheap walk too.
	inline constexpr auto        BUDGET = std::chrono::microseconds(450);
	inline constexpr std::size_t PER_FRAME = 2048;
	inline constexpr std::size_t CELL_BATCH = 32;
	inline constexpr std::size_t FORM_BATCH = 512;
	inline constexpr std::size_t CHECK_FORMS = 16;

	// As doorPollUs: time on the main thread, last frame that did work and worst, for the
	// channel to read. Measured around the whole slice, including lock waits and releases.
	struct Times
	{
		std::atomic<long long> last{ 0 }, most{ 0 };

		void Note(Clock::time_point a_start, Clock::time_point a_end)
		{
			const auto us = std::chrono::duration_cast<std::chrono::microseconds>(a_end - a_start).count();
			last = us;
			if (us > most.load()) {
				most = us;
			}
		}
	};

	class Budget
	{
	public:
		explicit Budget(Clock::time_point a_start) : end(a_start + BUDGET) {}

		// One cell reference (or an empty cell), or CHECK_FORMS forms.
		bool Take(Clock::time_point a_now)
		{
			if (taken && (a_now >= end || taken >= PER_FRAME)) {
				return false;
			}
			++taken;
			return true;
		}

	private:
		Clock::time_point end;
		std::size_t       taken = 0;
	};

	// As DoorShare::Walk, but a slot in the grid can have another cell when we come back to it.
	// A batch holds at most CELL_BATCH strong references, all let go even when only a prefix was read.
	struct Cells
	{
		std::size_t   slot = 0;
		std::size_t   from = 0;
		std::uint32_t cell = 0;

		std::size_t Batch(std::uint32_t a_cell, std::size_t a_total)
		{
			if (cell != a_cell) {
				cell = a_cell;
				from = 0;
			}
			return from < a_total ? (std::min)(CELL_BATCH, a_total - from) : 0;
		}

		void Read(std::size_t a_read, std::size_t a_total)
		{
			from += a_read;
			if (from >= a_total) {
				++slot;
				from = 0;
			}
		}
	};

	enum class Step { kMore, kDone, kRestart };

	// The forms map has forward iterators. Find the cut between two keys again under the lock, never
	// advance from begin by the whole prefix. If either key went away or they no longer follow one
	// another (e.g. the table grew and rehashed), throw away the unfinished read. Unrelated runtime
	// forms can come and go continually, so a change in size alone needn't keep the map blank.
	class Forms
	{
	public:
		template <class Map, class Visit, class More>
		Step Read(const Map& a_map, Visit&& a_visit, More&& a_more)
		{
			auto it = a_map.begin();
			const auto end = a_map.end();
			if (after) {
				if (it == end || it->first != first) {
					return Step::kRestart;
				}
				it = a_map.find(*after);
				if (it == end || ++it == end || it->first != next) {
					return Step::kRestart;
				}
			} else if (it != end) {
				first = it->first;
			}
			for (std::size_t n = 0; it != end && n < FORM_BATCH; ++n) {
				if (n && n % CHECK_FORMS == 0 && !a_more()) {
					break;
				}
				after = it->first;
				const bool more = a_visit(it->first, it->second);
				++it;
				if (!more) {
					break;
				}
			}
			if (it == end) {
				return Step::kDone;
			}
			next = it->first;
			return Step::kMore;
		}

	private:
		std::optional<std::uint32_t> after;
		std::uint32_t                first = 0, next = 0;
	};
}
