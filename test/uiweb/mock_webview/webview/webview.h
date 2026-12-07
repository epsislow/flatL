#ifndef FLAT_TEST_MOCK_WEBVIEW_H
#define FLAT_TEST_MOCK_WEBVIEW_H
#include <condition_variable>
#include <chrono>
#include <map>
#include <functional>
#include <mutex>
#include <string>
#include <vector>
#define WEBVIEW_HINT_NONE 0
namespace webview {
class webview {
 public:
  webview(bool, void *) {
    std::unique_lock<std::mutex> lock(constructor_mutex());
    if (block_constructor()) {
      constructor_entered() = true;
      constructor_changed().notify_all();
      constructor_changed().wait(lock, [] { return !block_constructor(); });
    }
  }
  static void test_block_next_constructor() {
    std::lock_guard<std::mutex> lock(constructor_mutex());
    constructor_entered() = false;
    block_constructor() = true;
  }
  static void test_wait_constructor_entered() {
    std::unique_lock<std::mutex> lock(constructor_mutex());
    constructor_changed().wait(lock, [] { return constructor_entered(); });
  }
  static void test_release_constructor() {
    std::lock_guard<std::mutex> lock(constructor_mutex());
    block_constructor() = false;
    constructor_changed().notify_all();
  }
  void set_title(const std::string &) {}
  void set_size(int, int, int) {}
  void set_html(const std::string &) {}
  void run() {
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
      changed_.wait(lock, [this] { return terminated_ || !dispatch_queue_.empty(); });
      if (terminated_) return;
      std::function<void()> callback = std::move(dispatch_queue_.front());
      dispatch_queue_.erase(dispatch_queue_.begin());
      lock.unlock();
      callback();
      lock.lock();
    }
  }
  void dispatch(std::function<void()> callback) {
    std::lock_guard<std::mutex> lock(mutex_);
    dispatch_queue_.push_back(std::move(callback));
    changed_.notify_all();
  }
  void eval(const std::string &) {}
  using binding_fn = std::function<void(const std::string &, const std::string &, void *)>;
  struct binding_record { binding_fn fn; void *arg; };
  struct noresult { void ensure_ok() const {} };
  noresult bind(const std::string &name, binding_fn fn, void *arg) {
    bindings_[name] = binding_record{fn, arg};
    if (name == "flat_emit") {
      std::lock_guard<std::mutex> lock(global_mutex());
      global_binding() = binding_record{fn, arg};
    }
    return {};
  }
  static void test_emit_global(const std::string &sequence, const std::string &request) {
    binding_record binding{};
    {
      std::lock_guard<std::mutex> lock(global_mutex());
      binding = global_binding();
    }
    if (binding.fn) binding.fn(sequence, request, binding.arg);
  }
  noresult resolve(const std::string &, int, const std::string &) { return {}; }
  void test_emit(const std::string &sequence, const std::string &request) {
    auto found = bindings_.find("flat_emit");
    if (found != bindings_.end()) found->second.fn(sequence, request, found->second.arg);
  }
  void terminate() {
    std::lock_guard<std::mutex> lock(mutex_);
    terminated_ = true;
    changed_.notify_all();
  }
 private:
  static std::mutex &constructor_mutex() { static std::mutex value; return value; }
  static std::condition_variable &constructor_changed() { static std::condition_variable value; return value; }
  static bool &block_constructor() { static bool value = false; return value; }
  static bool &constructor_entered() { static bool value = false; return value; }
  std::mutex mutex_;
  std::condition_variable changed_;
  bool terminated_ = false;
  std::vector<std::function<void()>> dispatch_queue_;
  std::map<std::string, binding_record> bindings_;
  static std::mutex &global_mutex() { static std::mutex value; return value; }
  static binding_record &global_binding() { static binding_record value{}; return value; }
};
}
#endif
