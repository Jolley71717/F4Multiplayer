#pragma once

#include <chrono>
#include <coroutine>
#include <exception>
#include <utility>

// Work on the main thread too long for one frame, cut into slices: a coroutine that yields wherever it may be left for the
// next frame (co_yield Slices::Next{}), and is resumed until its time for the frame is used. Free of the game.
namespace Slices
{
	struct Next
	{
		bool rest = false;  // what it waits for takes the game time: leave it for the next frame, whatever is left of this one
	};

	class Work
	{
	public:
		struct promise_type
		{
			std::exception_ptr error;
			bool               rest = false;

			Work                get_return_object() { return Work{ std::coroutine_handle<promise_type>::from_promise(*this) }; }
			std::suspend_always initial_suspend() noexcept { return {}; }
			std::suspend_always final_suspend() noexcept { return {}; }
			std::suspend_always yield_value(Next a_next) noexcept
			{
				rest = a_next.rest;
				return {};
			}
			void                return_void() {}
			void                unhandled_exception() { error = std::current_exception(); }
		};

		Work() = default;
		Work(Work&& a_other) noexcept :
			handle(std::exchange(a_other.handle, {}))
		{}
		Work& operator=(Work&& a_other) noexcept
		{
			std::swap(handle, a_other.handle);
			return *this;
		}
		~Work()
		{
			if (handle) {
				handle.destroy();
			}
		}

		bool Done() const { return !handle || handle.done(); }
		// whether its last yield asked for the next frame (a work that steps through another one passes this on)
		bool Resting() const { return !Done() && handle.promise().rest; }

		// To its next yield, or its end: false once it has ended. What it throws comes out here.
		bool Step()
		{
			if (Done()) {
				return false;
			}
			handle.resume();
			if (handle.promise().error) {
				std::rethrow_exception(std::exchange(handle.promise().error, nullptr));
			}
			return !handle.done();
		}

		// One frame's share: true once the work is done.
		template <class Clock = std::chrono::steady_clock>
		bool Run(typename Clock::duration a_share)
		{
			const auto until = Clock::now() + a_share;
			while (Step()) {
				if (Resting() || Clock::now() >= until) {
					return false;
				}
			}
			return true;
		}

	private:
		explicit Work(std::coroutine_handle<promise_type> a_handle) :
			handle(a_handle)
		{}

		std::coroutine_handle<promise_type> handle;
	};
}
