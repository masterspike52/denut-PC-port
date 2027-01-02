#pragma once
// Work that may take long (the disk, the network, unpacking pictures), done off
// the thread that draws the Guide: a picture never waits for it.

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>

namespace rexglue_guide {

// Does one piece of work after another, in the order given. What a piece
// returns (if anything) runs in Pump(), on the caller's thread.
class Worker {
 public:
  using Then = std::function<void()>;
  using Work = std::function<Then()>;
  using Runner = std::function<void(std::function<void()>)>;
  // With a runner, the work goes to that instead of a thread of its own.
  explicit Worker(Runner runner = {});
  // Work of its own thread that hasn't begun is dropped.
  ~Worker();
  Worker(const Worker&) = delete;
  Worker& operator=(const Worker&) = delete;
  void Do(Work work);
  void Pump();

 private:
  struct State;
  std::shared_ptr<State> state_;
  Runner runner_;
  std::thread thread_;
};

// A file's bytes, or none when it can't be read.
std::string ReadFile(const std::filesystem::path& path);
// Written beside the file and then moved over it, so a write that's cut short
// never leaves half a file. Makes the folder when it isn't there.
bool WriteFile(const std::filesystem::path& path, const std::string& data);

}  // namespace rexglue_guide
