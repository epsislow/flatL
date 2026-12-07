#include "flat_uiweb_native.h"
#include <webview/webview.h>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

static std::mutex event_mutex;
static unsigned close_events;
static unsigned emitted_events;
static int on_event(void *, uint64_t window_id, const char *name, const char *payload) {
  assert(window_id != 0);
  assert(name && payload);
  if (std::string(name) == "close") {
    assert(std::string(payload) == "{}");
    std::lock_guard<std::mutex> lock(event_mutex);
    ++close_events;
  } else if (std::string(name) == "clicked") {
    assert(std::string(payload) == "{\"count\":7}");
    std::lock_guard<std::mutex> lock(event_mutex);
    ++emitted_events;
  }
  return 0;
}

int main() {
  FlatUiWebNativeConfig config{};
  uint64_t dashboard = 0, details = 0, dynamic = 0;
  int state = -1;
  config.on_event = on_event;
  assert(flat_uiweb_native_available() == 1);
  assert(flat_uiweb_native_configure(&config) == 0);
  assert(flat_uiweb_native_create(&dashboard) == 0 && dashboard != 0);
  assert(flat_uiweb_native_create(&details) == 0 && details > dashboard);
  assert(flat_uiweb_native_title(dashboard, "Dashboard") == 0);
  assert(flat_uiweb_native_html(dashboard, "<h1>Dashboard</h1>") == 0);
  assert(flat_uiweb_native_title(details, "Details") == 0);
  assert(flat_uiweb_native_html(details, "<h1>Details</h1>") == 0);
  assert(flat_uiweb_native_start() == 0);
  assert(flat_uiweb_native_state(&state) == 0 && state == 1);
  assert(flat_uiweb_native_evaljs(dashboard, "document.title='Updated'") == 0);
  webview::webview::test_emit_global("1", "[\"flat_emit\",\"clicked\",{\"count\":7}]");
  assert(emitted_events == 1);
  assert(flat_uiweb_native_create(&dynamic) == 0 && dynamic > details);
  assert(flat_uiweb_native_html(dynamic, "<p>Dynamic</p>") == 0);
  assert(flat_uiweb_native_close(dashboard) == 0);
  assert(flat_uiweb_native_stop() == 0);
  assert(flat_uiweb_native_wait() == 0);
  assert(flat_uiweb_native_state(&state) == 0 && state == 2);
  {
    std::lock_guard<std::mutex> lock(event_mutex);
    assert(close_events == 3);
  }
  flat_uiweb_native_shutdown();
  assert(flat_uiweb_native_state(&state) == 0 && state == 0);

  /* close() while the WebView constructor is still running must request
   * cancellation instead of joining a UI thread that will enter run(). */
  FlatUiWebNativeConfig race_config{};
  race_config.on_event = on_event;
  uint64_t closing_during_start = 0;
  assert(flat_uiweb_native_configure(&race_config) == 0);
  assert(flat_uiweb_native_create(&closing_during_start) == 0);
  webview::webview::test_block_next_constructor();
  int start_rc = 0;
  std::thread starter([&] { start_rc = flat_uiweb_native_start(); });
  webview::webview::test_wait_constructor_entered();
  int close_rc = -1;
  std::thread closer([&] {
    close_rc = flat_uiweb_native_close(closing_during_start);
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  webview::webview::test_release_constructor();
  closer.join();
  starter.join();
  assert(close_rc == 0);
  assert(start_rc == -1);
  assert(flat_uiweb_native_wait() == 0);
  flat_uiweb_native_shutdown();

  /* stop() racing the same startup window must also cancel startup and
   * join cleanly. */
  uint64_t stopping_during_start = 0;
  assert(flat_uiweb_native_configure(&race_config) == 0);
  assert(flat_uiweb_native_create(&stopping_during_start) == 0);
  webview::webview::test_block_next_constructor();
  start_rc = 0;
  std::thread second_starter([&] { start_rc = flat_uiweb_native_start(); });
  webview::webview::test_wait_constructor_entered();
  int stop_rc = -1;
  std::thread stopper([&] { stop_rc = flat_uiweb_native_stop(); });
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  webview::webview::test_release_constructor();
  stopper.join();
  second_starter.join();
  assert(stop_rc == 0);
  assert(start_rc == -1);
  assert(flat_uiweb_native_wait() == 0);
  flat_uiweb_native_shutdown();
  return 0;
}
