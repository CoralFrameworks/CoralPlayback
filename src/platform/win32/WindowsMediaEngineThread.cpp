#include "WindowsMediaEngineThread.h"

#include <mfapi.h>

#include <future>
#include <utility>

namespace coral {

namespace {
constexpr UINT kRunWork = WM_APP + 1;
}

WindowsMediaEngineThread::WindowsMediaEngineThread() {
  thread_ = std::thread([this] { Run(); });
  std::unique_lock<std::mutex> lock(mutex_);
  ready_.wait(lock, [this] { return started_; });
}

WindowsMediaEngineThread::~WindowsMediaEngineThread() {
  Shutdown();
}

void WindowsMediaEngineThread::Post(std::function<void()> work) {
  if (!work) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!running_) {
      return;
    }
    work_.push_back(std::move(work));
  }
  PostMessageW(window_, kRunWork, 0, 0);
}

void WindowsMediaEngineThread::Invoke(std::function<void()> work) {
  if (!work) return;
  if (std::this_thread::get_id() == thread_.get_id()) {
    work();
    return;
  }
  std::promise<void> done;
  auto future = done.get_future();
  Post([&] { work(); done.set_value(); });
  future.wait();
}

void WindowsMediaEngineThread::SetTimerCallback(std::function<void()> callback) {
  std::lock_guard<std::mutex> lock(mutex_);
  timerCallback_ = std::move(callback);
}

void WindowsMediaEngineThread::Shutdown() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!running_) {
      return;
    }
    running_ = false;
    timerCallback_ = nullptr;
  }
  PostMessageW(window_, WM_QUIT, 0, 0);
  if (thread_.joinable() && std::this_thread::get_id() != thread_.get_id()) {
    thread_.join();
  }
}

void WindowsMediaEngineThread::Run() {
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  MFStartup(MF_VERSION);
  window_ = CreateWindowExW(0, L"STATIC", L"CoralMediaEngine", 0, 0, 0, 0, 0,
      HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    started_ = true;
  }
  ready_.notify_all();

  // The same tick drives the position update and the Media Engine frame transfer; 16 ms keeps
  // video near its presentation rate.
  SetTimer(window_, 1, 16, nullptr);
  MSG message{};
  while (GetMessageW(&message, nullptr, 0, 0) > 0) {
    if (message.message == WM_TIMER) {
      std::function<void()> callback;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        callback = timerCallback_;
      }
      if (callback) callback();
      continue;
    }
    if (message.message == kRunWork) {
      std::deque<std::function<void()>> pending;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        pending.swap(work_);
      }
      for (auto& work : pending) {
        work();
      }
    }
  }

  if (window_ != nullptr) {
    DestroyWindow(window_);
    window_ = nullptr;
  }
  MFShutdown();
  CoUninitialize();
}

} // namespace coral