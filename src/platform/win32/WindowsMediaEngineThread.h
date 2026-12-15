#ifndef CORAL_PLAYBACK_WIN32_WINDOWS_MEDIA_ENGINE_THREAD_H
#define CORAL_PLAYBACK_WIN32_WINDOWS_MEDIA_ENGINE_THREAD_H

#if defined(_WIN32)

#include <windows.h>

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace coral {

/**
 * Owns the apartment, message loop and Media Foundation lifetime for a Media Engine.
 *
 * <p>This mirrors ExoPlayer's internal playback looper: the application thread posts work,
 * while the engine, its source, its D3D device and all of its callbacks stay on one thread.
 */
class WindowsMediaEngineThread final {
public:
  WindowsMediaEngineThread();
  ~WindowsMediaEngineThread();

  WindowsMediaEngineThread(const WindowsMediaEngineThread&) = delete;
  WindowsMediaEngineThread& operator=(const WindowsMediaEngineThread&) = delete;

  void Post(std::function<void()> work);
  void Invoke(std::function<void()> work);
  void SetTimerCallback(std::function<void()> callback);
  void Shutdown();

private:
  void Run();

  std::thread thread_;
  std::mutex mutex_;
  std::condition_variable ready_;
  std::deque<std::function<void()>> work_;
  std::function<void()> timerCallback_;
  HWND window_ = nullptr;
  bool started_ = false;
  bool running_ = true;
};

} // namespace coral

#endif // _WIN32
#endif //CORAL_PLAYBACK_WIN32_WINDOWS_MEDIA_ENGINE_THREAD_H