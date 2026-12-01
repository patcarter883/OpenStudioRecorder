#include "naming.h"

#include <cctype>
#include <cerrno>
#include <cstdio>

#include <fcntl.h>
#include <unistd.h>

namespace osr
{

namespace
{
// High enough that a session cannot run out, low enough that a directory full of someone else's
// files does not turn into a thousand failed opens.
constexpr int kMaxTakeNumber = 9999;
}  // namespace

std::string sanitise_label(const std::string& text)
{
  std::string label;
  bool pending_separator = false;
  for (const char raw : text)
  {
    const auto c = static_cast<unsigned char>(raw);
    if (std::isalnum(c) != 0)
    {
      if (pending_separator && !label.empty())
        label.push_back('-');
      pending_separator = false;
      label.push_back(static_cast<char>(std::tolower(c)));
    }
    else if (!label.empty())
    {
      pending_separator = true;
    }
  }
  return label.empty() ? std::string{"cam"} : label;
}

std::string numbered_path(const std::string& stem, int number, const std::string& extension)
{
  char index[16];
  std::snprintf(index, sizeof index, "-%03d", number < 1 ? 1 : number);
  return stem + index + extension;
}

std::string reserve_path(const std::string& stem, const std::string& extension)
{
  for (int number = 1; number <= kMaxTakeNumber; ++number)
  {
    const std::string path = numbered_path(stem, number, extension);
    const int fd = open(path.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0644);
    if (fd >= 0)
    {
      close(fd);
      return path;
    }
    if (errno != EEXIST)
      return {};
  }
  return {};
}

}  // namespace osr
