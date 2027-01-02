#include "worker.h"

#include <condition_variable>
#include <deque>
#include <fstream>
#include <iterator>
#include <mutex>
#include <system_error>
#include <utility>

namespace rexglue_guide {

// Shared with the work under way, which may outlive the Worker in a runner.
struct Worker::State {
  std::mutex mutex;
  std::condition_variable wake;
  std::deque<Work> work;
  std::deque<Then> done;
  bool stop = false;

  void Run(const Work& job) {
    Then then = job();
    if (!then) return;
    std::lock_guard lock(mutex);
    done.push_back(std::move(then));
  }
};

Worker::Worker(Runner runner) : state_(std::make_shared<State>()), runner_(std::move(runner)) {
  if (runner_) return;
  thread_ = std::thread([state = state_] {
    for (;;) {
      Work job;
      {
        std::unique_lock lock(state->mutex);
        state->wake.wait(lock, [&] { return state->stop || !state->work.empty(); });
        if (state->stop) return;
        job = std::move(state->work.front());
        state->work.pop_front();
      }
      state->Run(job);
    }
  });
}

Worker::~Worker() {
  if (!thread_.joinable()) return;
  {
    std::lock_guard lock(state_->mutex);
    state_->stop = true;
  }
  state_->wake.notify_all();
  thread_.join();
}

void Worker::Do(Work work) {
  if (runner_) {
    runner_([state = state_, work = std::move(work)] { state->Run(work); });
    return;
  }
  {
    std::lock_guard lock(state_->mutex);
    state_->work.push_back(std::move(work));
  }
  state_->wake.notify_one();
}

void Worker::Pump() {
  std::deque<Then> done;
  {
    std::lock_guard lock(state_->mutex);
    done.swap(state_->done);
  }
  for (Then& then : done) then();
}

std::string ReadFile(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return {};
  return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

bool WriteFile(const std::filesystem::path& path, const std::string& data) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  std::filesystem::path temp = path;
  temp += ".tmp";
  {
    std::ofstream file(temp, std::ios::binary | std::ios::trunc);
    if (!file) return false;
    file.write(data.data(), std::streamsize(data.size()));
    file.close();
    if (!file) {
      std::filesystem::remove(temp, ec);
      return false;
    }
  }
  std::filesystem::rename(temp, path, ec);
  if (!ec) return true;
  std::filesystem::remove(temp, ec);
  return false;
}

}  // namespace rexglue_guide
