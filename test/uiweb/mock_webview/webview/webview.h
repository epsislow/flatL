#ifndef FLAT_TEST_MOCK_WEBVIEW_H
#define FLAT_TEST_MOCK_WEBVIEW_H
#include <condition_variable>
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
  void terminate() {
    std::lock_guard<std::mutex> lock(mutex_);
    terminated_ = true;
    changed_.notify_all();
  }
 private:
  std::mutex mutex_;
  std::condition_variable changed_;
  bool terminated_ = false;
};
}
#endif
