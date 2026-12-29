#include "process_internal.hpp"
#include "detail.hpp"
#include <dugite/dugite.hpp>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <future>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace dugite {
namespace {
// Propagate context identity to both drain and process callbacks.
struct Scope {
  static const void*& current() noexcept {
    static thread_local const void* context = nullptr;
    return context;
  }
  const void* previous;
  explicit Scope(const void* owner) : previous(std::exchange(current(), owner)) {}
  Scope(const Scope&) = delete;
  Scope& operator=(const Scope&) = delete;
  Scope(Scope&&) = delete;
  Scope& operator=(Scope&&) = delete;
  ~Scope() { current() = previous; }
};
enum class Reason { pending, cancelled, overflow, termination_failed, callback };

void check_result(Reason reason, std::int64_t termination_error, bool killed,
                  const Options& options, Result& result, const std::exception_ptr& failure) {
  try {
    if (reason == Reason::termination_failed) detail::termination_failure(termination_error);
    if (reason == Reason::cancelled)
      throw ExecError("ABORT_ERR", "Git execution aborted", ErrorCause::aborted);
    if (reason == Reason::overflow)
      throw ExecError("ERR_CHILD_PROCESS_STDIO_MAXBUFFER", "Git output exceeded max_buffer",
                      ErrorCause::range);
    if (failure) std::rethrow_exception(failure);
  } catch (ExecError& error) {
    if (killed) {
      error.killed = true;
      error.signal = detail::signal_name(options.kill_signal);
      if (failure) {
        try {
          std::rethrow_exception(failure);
        } catch (const ExecError& cause) {
          if (!cause.signal.empty()) error.signal = cause.signal;
        } catch (...) {
          // A non-Git exception has no signal metadata.
        }
      }
    }
    error.out = std::move(result.out);
    error.err = std::move(result.err);
    throw;
  }
}
struct Completion {
  std::mutex mutex;
  Reason reason = Reason::pending;
  std::exception_ptr callback_error;
  bool killed = false;
  std::int64_t termination_error = 0;
  bool interrupt(Process& process, Signal signal, Reason cause) {
    // A late cancellation may find the child already reaped. Don't lose a
    // simultaneous callback failure while deciding whether the stop took effect.
    std::lock_guard lock(mutex);
    if (reason != Reason::pending) return false;
    reason = cause;
    killed = process.terminate(signal);
    if (!killed && cause == Reason::cancelled) {
      // An already reaped process has completed normally; a failed OS request
      // against a live process is a separate execution error.
      if (auto number = process.termination_error()) {
        termination_error = number;
        reason = Reason::termination_failed;
        process.terminate(Signal::kill);
      } else
        reason = Reason::pending;
    }
    return true;
  }
};
struct Capture {
  std::string data;
  std::size_t pending_utf16 = 0;
  bool cut = false;
  bool sink_failed = false;
  template <class Interrupt>
  void append(const Options& options, std::string_view chunk, Interrupt& interrupt) {
    if (cut) return;
    const auto room = options.max_buffer.value_or(data.max_size()) - data.size();
    if (chunk.size() <= room) {
      if (options.max_buffer && options.encoding == Encoding::utf16le)
        pending_utf16 = detail::utf16_pending(pending_utf16, chunk);
      data.append(chunk);
      return;
    }
    cut = true;
    interrupt(Reason::overflow);
    // Keep the entire overflowing chunk for decoded UTF-16 slicing.
    auto previous = data.size();
    data.append(chunk);
    data = detail::limited_output(data, options.encoding, *options.max_buffer, previous, pending_utf16);
  }
  std::string finish(Encoding encoding) && {
    if (cut) return std::move(data);
    return detail::transcode(std::move(data), encoding, false);
  }
};
Result execute(Arguments args, const Path& cwd, const GitEnvironment& config, Options options,
               const std::stop_token& shutdown, const void* owner) {
  auto check_cancelled = [&] {
    if (options.signal.stop_requested() || shutdown.stop_requested())
      throw ExecError("ABORT_ERR", "Git execution aborted", ErrorCause::aborted);
  };
  check_cancelled();
  if (options.input && options.stdin_encoding != Encoding::buffer) {
    options.input = detail::transcode(std::move(*options.input), options.stdin_encoding, true);
    check_cancelled();
  }
  auto process = Launcher::launch(std::move(args), cwd, config, options.input_capacity,
                                  options.terminal);
  Result result;
  Completion completion;
  std::exception_ptr failure;
  auto interrupt = [&](Reason cause) {
    return completion.interrupt(process, options.kill_signal, cause);
  };
  auto cancel = [&] { interrupt(Reason::cancelled); };
  Capture out;
  Capture err;
  {
    std::stop_callback on_stop(options.signal, cancel);
    std::stop_callback on_shutdown(shutdown, cancel);
    if (options.on_spawn) options.on_spawn();
    auto capture = [&](Capture& stream, const Sink& sink, std::string_view chunk) {
      if (stream.cut) return;
      stream.append(options, chunk, interrupt);
      if (sink && !stream.sink_failed) {
        try {
          Scope scope(owner);
          sink(chunk);
        } catch (...) {
          stream.sink_failed = true;
          if (interrupt(Reason::callback)) completion.callback_error = std::current_exception();
        }
      }
    };
    if (options.input) {
      Launcher::feed(process, std::move(*options.input));
      options.input.reset();
    }
    std::jthread callback;
    if (options.process_callback) {
      callback = std::jthread([&] {
        try {
          Scope scope(owner);
          ProcessView view(process);
          options.process_callback(view);
        } catch (...) {
          if (interrupt(Reason::callback)) completion.callback_error = std::current_exception();
        }
      });
    }
    try {
      result.exit_code = process.wait([&](auto chunk) { capture(out, options.on_stdout, chunk); },
                                      [&](auto chunk) { capture(err, options.on_stderr, chunk); });
    } catch (...) {
      failure = std::current_exception();
    }
  }
  // A callback can rethrow an exception shared with other threads. Never
  // attach Git output or termination metadata to an application exception.
  if (completion.callback_error) std::rethrow_exception(completion.callback_error);
  result.out = std::move(out).finish(options.encoding);
  result.err = std::move(err).finish(options.encoding);
  check_result(completion.reason, completion.termination_error, completion.killed, options, result,
               failure);
  return result;
}

using Task = std::packaged_task<Result(std::stop_token)>;
struct Job {
  explicit Job(Task task) : run(std::move(task)) {}
  Task run;
  std::atomic<bool> claimed = false;
  std::optional<std::stop_callback<std::function<void()>>> cancellation;
  void invoke(std::stop_token token) {
    if (claimed.exchange(true)) return;
    // Cancelled entries can remain in the queue until its next operation.
    // Release the producer's reference to the shared state on return.
    auto task = std::move(run);
    task(std::move(token));
  }
};
}  // namespace

struct ExecutionContext::Impl {
  std::mutex mutex;
  std::mutex joining;
  std::condition_variable ready;
  std::list<std::shared_ptr<Job>> queued;
  std::stop_source stop;
  const std::size_t limit;
  std::vector<std::jthread> workers;

  Impl(std::size_t count, std::size_t queue_limit) : limit(queue_limit) {
    if (!count || !limit) throw std::invalid_argument("Zero execution limit");
    workers.reserve(count);
    try {
      for (std::size_t i = 0; i < count; ++i) workers.emplace_back([this] { work(); });
    } catch (...) {
      request_stop();
      throw;
    }
  }
  void work() {
    Scope scope(this);
    for (;;) {
      std::unique_lock lock(mutex);
      ready.wait(lock, [&] { return stop.stop_requested() || !queued.empty(); });
      if (stop.stop_requested()) return;
      auto job = std::move(queued.front());
      queued.pop_front();
      lock.unlock();
      job->invoke(stop.get_token());
    }
  }
  std::future<Result> submit(Task task, const std::stop_token& signal) {
    auto job = std::make_shared<Job>(std::move(task));
    auto future = job->run.get_future();
    job->cancellation.emplace(signal, [weak = std::weak_ptr<Job>(job), signal] {
      if (auto j = weak.lock()) j->invoke(signal);
    });
    std::list<std::shared_ptr<Job>> retired;
    {
      std::lock_guard lock(mutex);
      if (stop.stop_requested()) throw std::logic_error("Execution context stopped");
      for (auto it = queued.begin(); it != queued.end();) {
        auto item = it++;
        if ((*item)->claimed) retired.splice(retired.end(), queued, item);
      }
      if (queued.size() >= limit) throw std::length_error("Execution queue full");
      if (!job->claimed) queued.push_back(job);
    }
    ready.notify_one();
    return future;
  }
  void request_stop() noexcept {
    stop.request_stop();
    std::list<std::shared_ptr<Job>> pending;
    {
      std::lock_guard lock(mutex);
      pending.splice(pending.end(), queued);
    }
    ready.notify_all();
    for (auto& job : pending) job->invoke(stop.get_token());
  }
};

ExecutionContext::ExecutionContext(std::size_t workers, std::size_t limit)
    : impl_(std::make_unique<Impl>(workers, limit)) {}
ExecutionContext::~ExecutionContext() { shutdown(); }
void ExecutionContext::request_stop() noexcept { impl_->request_stop(); }
void ExecutionContext::shutdown() noexcept {
  request_stop();
  if (Scope::current() == impl_.get()) return;
  std::lock_guard lock(impl_->joining);
  for (auto& worker : impl_->workers)
    if (worker.joinable()) worker.join();
}
std::future<Result> ExecutionContext::exec(Arguments args, Path cwd, Options options) {
  if (Scope::current() == impl_.get())
    throw std::logic_error("Nested execution on the same context");
  Launcher::validate(cwd, options.input_capacity);
  auto signal = options.signal;
  if (detail::signal_name(options.kill_signal).empty())
    throw std::invalid_argument("Invalid kill signal");
  auto config = setup_environment(options.env);
  cwd = std::filesystem::absolute(cwd);

  return impl_->submit(
      Task([args = std::move(args), cwd = std::move(cwd), config = std::move(config),
            opts = std::move(options), owner = impl_.get()](std::stop_token shutdown) mutable {
        return execute(std::move(args), cwd, config, std::exchange(opts, {}), shutdown, owner);
      }),
      signal);
}
std::future<Result> exec(Arguments args, Path cwd, Options options) {
  static ExecutionContext context;
  return context.exec(std::move(args), std::move(cwd), std::move(options));
}
}  // namespace dugite
