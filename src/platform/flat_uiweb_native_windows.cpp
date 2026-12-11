/* Optional Windows UIWeb backend. Each WebView instance owns an STA/UI thread;
 * all WebView operations are marshalled with webview::dispatch(). */
#if !defined(_WIN32) || !defined(FLAT_UIWEB_WINDOWS_BACKEND)
#error "flat_uiweb_native_windows.cpp is only for the enabled Windows backend"
#endif

#include "flat_uiweb_native.h"
#include <webview/webview.h>

#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {
enum UiState { UI_CREATED = 0, UI_RUNNING = 1, UI_STOPPED = 2 };
enum WindowState { WINDOW_PENDING = 0, WINDOW_STARTING = 1,
                   WINDOW_OPEN = 2, WINDOW_CLOSED = 3, WINDOW_FAILED = 4 };

struct WindowRecord {
  uint64_t id = 0;
  std::string title;
  std::string html;
  std::string error;
  webview::webview *view = nullptr; // guarded by view_mutex and g_mutex
  std::mutex view_mutex; // keeps the WebView alive during cross-thread calls
  std::thread thread;
  std::mutex join_mutex;
  std::condition_variable changed;
  WindowState state = WINDOW_PENDING;
  bool stop_requested = false;
};

std::mutex g_mutex;
std::map<uint64_t, std::unique_ptr<WindowRecord>> g_windows;
FlatUiWebNativeConfig g_config{};
uint64_t g_next_window_id = 1;
UiState g_state = UI_CREATED;
std::string g_error;

void set_error_locked(const std::string &message) { g_error = message; }

std::string json_array_value(const std::string &json, size_t wanted, bool decode_string) {
  size_t i = 0;
  size_t index = 0;
  if (json.empty() || json[i++] != '[') return {};
  while (i < json.size()) {
    while (i < json.size() && (json[i] == ' ' || json[i] == '\t' ||
           json[i] == '\r' || json[i] == '\n' || json[i] == ',')) ++i;
    if (i >= json.size() || json[i] == ']') return {};
    const size_t start = i;
    bool in_string = false;
    bool escaped = false;
    int depth = 0;
    for (; i < json.size(); ++i) {
      const char c = json[i];
      if (in_string) {
        if (escaped) escaped = false;
        else if (c == '\\') escaped = true;
        else if (c == '"') in_string = false;
      } else if (c == '"') in_string = true;
      else if (c == '{' || c == '[') ++depth;
      else if (c == '}' || c == ']') {
        if (depth == 0) break;
        --depth;
      } else if (c == ',' && depth == 0) break;
    }
    std::string value = json.substr(start, i - start);
    if (index++ == wanted) {
      if (!decode_string || value.size() < 2 || value.front() != '"') return value;
      std::string decoded;
      for (size_t j = 1; j + 1 < value.size(); ++j) {
        char c = value[j];
        if (c == '\\' && j + 2 < value.size()) {
          c = value[++j];
          switch (c) {
            case 'n': decoded += '\n'; break;
            case 'r': decoded += '\r'; break;
            case 't': decoded += '\t'; break;
            case 'b': decoded += '\b'; break;
            case 'f': decoded += '\f'; break;
            default: decoded += c; break;
          }
        } else decoded += c;
      }
      return decoded;
    }
    if (i < json.size() && json[i] == ',') ++i;
  }
  return {};
}

/* webview passes bind `params` only: ["eventName", payload]. Mocks may include the
 * method name: ["flat_emit","eventName", payload]. */
static void parse_flat_emit_args(const std::string &args_json, std::string *event_name,
                                 std::string *payload_json) {
  std::string index0;
  if (!event_name || !payload_json) return;
  event_name->clear();
  payload_json->clear();
  index0 = json_array_value(args_json, 0, true);
  if (index0 == "flat_emit") {
    *event_name = json_array_value(args_json, 1, true);
    *payload_json = json_array_value(args_json, 2, false);
  } else {
    *event_name = index0;
    *payload_json = json_array_value(args_json, 1, false);
  }
}

void notify_window_closed(WindowRecord *record) {
  FlatUiWebNativeConfig config;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    bool all_closed = true;
    for (const auto &entry : g_windows) {
      const WindowState state = entry.second->state;
      if (state != WINDOW_CLOSED && state != WINDOW_FAILED) {
        all_closed = false;
        break;
      }
    }
    if (all_closed && g_state == UI_RUNNING) g_state = UI_STOPPED;
    config = g_config;
  }
  if (config.on_event) (void)config.on_event(config.event_user, record->id, "close", "{}");
}

void window_main(WindowRecord *record) {
  try {
    webview::webview view(false, nullptr);
    {
      std::string initial_title;
      std::string initial_html;
      {
        std::lock_guard<std::mutex> lock(g_mutex);
        initial_title = record->title.empty() ? "FlatL UIWeb" : record->title;
        initial_html = record->html;
      }
      /* WebView methods stay on this window's UI thread and outside g_mutex. */
      view.set_title(initial_title);
      view.set_size(960, 680, WEBVIEW_HINT_NONE);
      if (!initial_html.empty()) view.set_html(initial_html);
      view.bind("flat_emit", [record](const std::string &sequence,
                                      const std::string &request, void *) {
        std::string event_name;
        std::string payload_json;
        parse_flat_emit_args(request, &event_name, &payload_json);
        FlatUiWebNativeConfig config;
        {
          std::lock_guard<std::mutex> callback_lock(g_mutex);
          config = g_config;
        }
        int callback_rc = -1;
        if (!event_name.empty() && event_name.size() < 48 &&
            !payload_json.empty() && config.on_event) {
          callback_rc = config.on_event(config.event_user, record->id,
                                        event_name.c_str(), payload_json.c_str());
        }
        /* Resolve the JS promise on the WebView thread. The callback only
         * copies data into the runtime queue; it never runs FlatL code here. */
        if (callback_rc == 0) {
          record->view->resolve(sequence, 0, "null");
        } else {
          record->view->resolve(sequence, 1, "\"flat_emit rejected\"");
        }
      }, nullptr).ensure_ok();
      view.dispatch([record, &view] {
        bool terminate = false;
        {
          /* This callback is executing on the live WebView message loop.
           * Publish the pointer only now, never during construction. */
          std::lock_guard<std::mutex> view_lock(record->view_mutex);
          std::lock_guard<std::mutex> lock(g_mutex);
          if (record->stop_requested || g_state == UI_STOPPED) {
            record->state = WINDOW_CLOSED;
            terminate = true;
          } else {
            record->view = &view;
            record->state = WINDOW_OPEN;
          }
          record->changed.notify_all();
        }
        /* This callback runs on the WebView UI thread after run() has entered
         * its message loop, so termination cannot be lost before run starts. */
        if (terminate) view.terminate();
      });
    }
    view.run();
    {
      std::lock_guard<std::mutex> view_lock(record->view_mutex);
      std::lock_guard<std::mutex> lock(g_mutex);
      record->view = nullptr;
      record->state = WINDOW_CLOSED;
      record->changed.notify_all();
    }
    notify_window_closed(record);
  } catch (const std::exception &exception) {
    std::lock_guard<std::mutex> lock(g_mutex);
    record->view = nullptr;
    record->error = exception.what();
    record->state = WINDOW_FAILED;
    set_error_locked(record->error);
    record->changed.notify_all();
  } catch (...) {
    std::lock_guard<std::mutex> lock(g_mutex);
    record->view = nullptr;
    record->error = "unknown WebView initialization failure";
    record->state = WINDOW_FAILED;
    set_error_locked(record->error);
    record->changed.notify_all();
  }
}

int launch_window_locked(WindowRecord *record) {
  if (!record || record->state != WINDOW_PENDING) return -1;
  record->state = WINDOW_STARTING;
  try {
    record->thread = std::thread(window_main, record);
  } catch (const std::exception &exception) {
    record->state = WINDOW_FAILED;
    record->error = exception.what();
    set_error_locked(record->error);
    record->changed.notify_all();
    return -1;
  }
  return 0;
}

void join_window(WindowRecord *record) {
  if (!record) return;
  /* close() and stop() can race. std::thread::join is not safe when two
   * callers attempt it concurrently, so serialize joins per window. */
  std::lock_guard<std::mutex> join_lock(record->join_mutex);
  if (record->thread.joinable() && record->thread.get_id() != std::this_thread::get_id())
    record->thread.join();
}

WindowRecord *find_window_locked(uint64_t id) {
  auto it = g_windows.find(id);
  return it == g_windows.end() ? nullptr : it->second.get();
}

int wait_window_ready(WindowRecord *record) {
  if (!record) return -1;
  std::unique_lock<std::mutex> lock(g_mutex);
  record->changed.wait(lock, [record] {
    return record->state == WINDOW_OPEN || record->state == WINDOW_FAILED ||
           record->state == WINDOW_CLOSED || record->stop_requested;
  });
  return record->state == WINDOW_OPEN ? 0 : -1;
}

int dispatch_window(uint64_t id, const std::string &operation, const std::string &value) {
  WindowRecord *record = nullptr;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    record = find_window_locked(id);
    if (!record) return -1;
  }
  /* Keep the native object alive until dispatch() has safely queued the work. */
  std::lock_guard<std::mutex> view_lock(record->view_mutex);
  webview::webview *view = nullptr;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (record->state != WINDOW_OPEN || !record->view) return -1;
    view = record->view;
  }
  try {
    view->dispatch([view, operation, value] {
      if (operation == "html") view->set_html(value);
      else if (operation == "title") view->set_title(value);
      else if (operation == "evaljs") view->eval(value);
    });
  } catch (const std::exception &exception) {
    std::lock_guard<std::mutex> lock(g_mutex);
    set_error_locked(exception.what());
    return -1;
  }
  return 0;
}
} // namespace

extern "C" int flat_uiweb_native_available(void) { return 1; }
extern "C" const char *flat_uiweb_native_error(void) {
  static thread_local std::string snapshot;
  std::lock_guard<std::mutex> lock(g_mutex);
  snapshot = g_error;
  return snapshot.c_str();
}
extern "C" int flat_uiweb_native_configure(const FlatUiWebNativeConfig *config) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_state != UI_CREATED) return -1;
  g_config = config ? *config : FlatUiWebNativeConfig{};
  return 0;
}
extern "C" int flat_uiweb_native_create(uint64_t *out_window_id) {
  if (!out_window_id) return -1;
  std::unique_lock<std::mutex> lock(g_mutex);
  if (g_state == UI_STOPPED || g_next_window_id == 0) return -1;
  std::unique_ptr<WindowRecord> owned(new WindowRecord());
  WindowRecord *record = owned.get();
  record->id = g_next_window_id++;
  record->title = "FlatL UIWeb";
  uint64_t id = record->id;
  g_windows.emplace(id, std::move(owned));
  if (g_state == UI_RUNNING) {
    if (launch_window_locked(record) != 0) return -1;
    lock.unlock();
    if (wait_window_ready(record) != 0) return -1;
  }
  *out_window_id = id;
  return 0;
}
extern "C" int flat_uiweb_native_start(void) {
  std::vector<WindowRecord *> records;
  bool launch_failed = false;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_state != UI_CREATED) return -1;
    g_state = UI_RUNNING;
    for (auto &entry : g_windows) {
      WindowRecord *record = entry.second.get();
      if (launch_window_locked(record) != 0) {
        launch_failed = true;
        break;
      }
      records.push_back(record);
    }
  }
  if (launch_failed) {
    (void)flat_uiweb_native_stop();
    return -1;
  }
  for (WindowRecord *record : records) {
    if (wait_window_ready(record) != 0) {
      (void)flat_uiweb_native_stop();
      return -1;
    }
  }
  return 0;
}
extern "C" int flat_uiweb_native_html(uint64_t id, const char *html) {
  if (!html) return -1;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    WindowRecord *record = find_window_locked(id);
    if (!record || record->state == WINDOW_CLOSED || record->state == WINDOW_FAILED) return -1;
    if (record->state == WINDOW_PENDING || record->state == WINDOW_STARTING) {
      record->html = html;
      return 0;
    }
  }
  return dispatch_window(id, "html", html);
}
extern "C" int flat_uiweb_native_title(uint64_t id, const char *title) {
  if (!title) return -1;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    WindowRecord *record = find_window_locked(id);
    if (!record || record->state == WINDOW_CLOSED || record->state == WINDOW_FAILED) return -1;
    if (record->state == WINDOW_PENDING || record->state == WINDOW_STARTING) {
      record->title = title;
      return 0;
    }
  }
  return dispatch_window(id, "title", title);
}
extern "C" int flat_uiweb_native_evaljs(uint64_t id, const char *javascript) {
  if (!javascript) return -1;
  return dispatch_window(id, "evaljs", javascript);
}
extern "C" int flat_uiweb_native_close(uint64_t id) {
  WindowRecord *record;
  bool notify_closed = false;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    record = find_window_locked(id);
    if (!record) return -1;
  }
  {
    /* The UI thread takes this same lock before clearing the pointer and
     * destroying its stack-owned WebView. */
    std::lock_guard<std::mutex> view_lock(record->view_mutex);
    webview::webview *view = nullptr;
    {
      std::lock_guard<std::mutex> lock(g_mutex);
      if (record->state == WINDOW_OPEN) view = record->view;
      if (record->state == WINDOW_PENDING) {
        record->state = WINDOW_CLOSED;
        notify_closed = true;
        record->changed.notify_all();
      } else if (record->state == WINDOW_STARTING) {
        /* Do not terminate before the message loop is alive. The dispatched
         * UI-thread startup callback consumes this request and exits it. */
        record->stop_requested = true;
        record->changed.notify_all();
      }
    }
    if (view) view->terminate();
  }
  if (notify_closed) notify_window_closed(record);
  join_window(record);
  return 0;
}
extern "C" int flat_uiweb_native_stop(void) {
  std::vector<WindowRecord *> records;
  std::vector<WindowRecord *> open_records;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state = UI_STOPPED;
    for (auto &entry : g_windows) {
      WindowRecord *record = entry.second.get();
      if (record->state == WINDOW_OPEN) open_records.push_back(record);
      else if (record->state == WINDOW_PENDING) {
        record->state = WINDOW_CLOSED;
        record->changed.notify_all();
      } else if (record->state == WINDOW_STARTING) {
        record->stop_requested = true;
        record->changed.notify_all();
      }
      records.push_back(record);
    }
  }
  for (WindowRecord *record : open_records) {
    std::lock_guard<std::mutex> view_lock(record->view_mutex);
    webview::webview *view = nullptr;
    {
      std::lock_guard<std::mutex> lock(g_mutex);
      if (record->state == WINDOW_OPEN) view = record->view;
    }
    if (view) view->terminate();
  }
  for (WindowRecord *record : records) join_window(record);
  return 0;
}
extern "C" int flat_uiweb_native_wait(void) {
  std::vector<WindowRecord *> records;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_state == UI_CREATED) return -1;
    for (auto &entry : g_windows) records.push_back(entry.second.get());
  }
  for (WindowRecord *record : records) join_window(record);
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_state != UI_STOPPED) return -1;
  return 0;
}
extern "C" int flat_uiweb_native_state(int *out_state) {
  if (!out_state) return -1;
  std::lock_guard<std::mutex> lock(g_mutex);
  *out_state = static_cast<int>(g_state);
  return 0;
}
extern "C" void flat_uiweb_native_shutdown(void) {
  (void)flat_uiweb_native_stop();
  std::lock_guard<std::mutex> lock(g_mutex);
  g_windows.clear();
  g_config = FlatUiWebNativeConfig{};
  g_next_window_id = 1;
  g_state = UI_CREATED;
  g_error.clear();
}
