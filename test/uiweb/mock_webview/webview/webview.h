#ifndef FLAT_TEST_MOCK_WEBVIEW_H
#define FLAT_TEST_MOCK_WEBVIEW_H
#include <condition_variable>
#include <map>
#include <functional>
#include <mutex>
#include <string>
#define WEBVIEW_HINT_NONE 0
namespace webview {
class webview {
 public:
  webview(bool, void *) {}
  void set_title(const std::string &) {}
  void set_size(int, int, int) {}
  void set_html(const std::string &) {}
  void run() {
    std::unique_lock<std::mutex> lock(mutex_);
    changed_.wait(lock, [this] { return terminated_; });
  }
  void dispatch(std::function<void()> callback) { callback(); }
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
  std::mutex mutex_;
  std::condition_variable changed_;
  bool terminated_ = false;
  std::map<std::string, binding_record> bindings_;
  static std::mutex &global_mutex() { static std::mutex value; return value; }
  static binding_record &global_binding() { static binding_record value{}; return value; }
};
}
#endif
