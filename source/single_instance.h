#pragma once

// One recorder per session. Two instances opened the same capture nodes, the same session.conf and
// the same take filenames, and the only visible symptom was "Device '/dev/video0' is busy" on one
// camera of the second copy. There is a desktop launcher AND a user service, and neither knew the
// other existed, so the guard has to be in the process.
//
// The lock is an advisory flock on a file in the per-user runtime directory: it is released by the
// kernel when the holder exits for ANY reason, including SIGKILL, so a crash never leaves a stale
// lock that blocks the next start.

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdio>
#include <string>
#else
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace osr {

// Status returned by acquire_single_instance_lock().
inline constexpr int kSingleInstanceAcquired = 0;
inline constexpr int kSingleInstanceBusy = -1;    // another instance holds it; do not start
inline constexpr int kSingleInstanceNoLock = -2;  // could not lock at all; start anyway, warn

// Where the lock lives. XDG_RUNTIME_DIR is wiped at logout and is per-user, which is exactly the
// lifetime wanted; /tmp is the fallback when the app is run outside a session.
inline std::string default_lock_path()
{
#ifdef _WIN32
  return "OpenStudioRecorder.single-instance";
#else
  const char* runtime_dir = std::getenv("XDG_RUNTIME_DIR");
  if (runtime_dir != nullptr && runtime_dir[0] != '\0')
    return std::string(runtime_dir) + "/openstudiorecorder.lock";
  return "/tmp/openstudiorecorder-" + std::to_string(::getuid()) + ".lock";
#endif
}

// Take the lock. On success returns the handle to hold for the process lifetime (never closed);
// on kSingleInstanceBusy, *holder_pid receives the pid recorded by the holder when it is readable.
// kSingleInstanceNoLock means the filesystem refused the lock - the caller starts anyway, because a
// missing lock file must not cost a take.
inline int acquire_single_instance_lock(const char* path, long* holder_pid)
{
  if (holder_pid != nullptr)
    *holder_pid = 0;

#ifdef _WIN32
  // A named mutex created with bInitialOwner=FALSE; ERROR_ALREADY_EXISTS is the duplicate signal.
  std::string name = "Local\\OpenStudioRecorder-";
  name += path != nullptr ? path : "";
  HANDLE mutex = CreateMutexA(nullptr, FALSE, name.c_str());
  if (mutex == nullptr)
    return kSingleInstanceNoLock;
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    CloseHandle(mutex);
    return kSingleInstanceBusy;
  }
  return static_cast<int>(reinterpret_cast<intptr_t>(mutex));
#else
  if (path == nullptr || path[0] == '\0')
    return kSingleInstanceNoLock;

  const int fd = ::open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
  if (fd < 0)
    return kSingleInstanceNoLock;

  if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
    const int err = errno;
    if (err == EWOULDBLOCK) {
      if (holder_pid != nullptr) {
        char buf[32] = {0};
        const ssize_t n = ::pread(fd, buf, sizeof(buf) - 1, 0);
        if (n > 0)
          *holder_pid = std::strtol(buf, nullptr, 10);
      }
      ::close(fd);
      return kSingleInstanceBusy;
    }
    ::close(fd);
    return kSingleInstanceNoLock;
  }

  // Held: record the pid so a refused start can name the process that owns the session.
  char pid_text[32];
  const int len = std::snprintf(pid_text, sizeof(pid_text), "%ld\n", static_cast<long>(::getpid()));
  if (len > 0) {
    if (::ftruncate(fd, 0) == 0)
      (void)!::write(fd, pid_text, static_cast<size_t>(len));
  }
  return fd;
#endif
}

// Release only exists for tests: a real instance holds the lock until it exits.
inline void release_single_instance_lock(int handle)
{
  if (handle < 0)
    return;
#ifdef _WIN32
  if (handle != 0)
    CloseHandle(reinterpret_cast<HANDLE>(static_cast<intptr_t>(handle)));
#else
  ::flock(handle, LOCK_UN);
  ::close(handle);
#endif
}

}  // namespace osr
