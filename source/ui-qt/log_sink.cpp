// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include "ui-qt/log_sink.h"

#include <QString>
#include <memory>
#include <mutex>
#include <utility>

namespace osr::ui
{
namespace
{
struct sink
{
  std::mutex mutex;
  // Shared so a line being delivered holds the target alive even if the UI clears it meanwhile.
  std::shared_ptr<std::function<void(const QString&)>> target;
};

sink& the_sink()
{
  static sink instance;
  return instance;
}
}  // namespace

void set_log_target(log_target target)
{
  sink& s = the_sink();
  std::lock_guard<std::mutex> lock(s.mutex);
  if (!target)
  {
    s.target.reset();
    return;
  }
  s.target = std::make_shared<std::function<void(const QString&)>>(std::move(target));
}

void log_append(const std::string& message)
{
  // Copy the target under the lock, call it outside: a target that queues must never run while this
  // mutex is held, or a UI thread installing one could deadlock with a worker delivering a line.
  std::shared_ptr<std::function<void(const QString&)>> target;
  {
    sink& s = the_sink();
    std::lock_guard<std::mutex> lock(s.mutex);
    target = s.target;
  }
  if (target && *target)
  {
    (*target)(QString::fromStdString(message));
  }
}

}  // namespace osr::ui

// logAppend() itself is main.cpp's, in both binaries: the recorder writes the process log file and
// hands the line to whichever window is up. Nothing here duplicates it.
