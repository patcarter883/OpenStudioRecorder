#pragma once

#include <cstdlib>
#include <string>
#include <vector>

#include "audio_routing.h"

// session.conf, as text: the take's root and each source's label, plus whatever a source line means
// to the code that can act on it (a capture node, a network camera's address). Kept in one place so
// the version rules are testable without a GstDevice or a monitor.
//
// v3: `root` on its own line, and a source's last field is a LABEL, not a path.
// v2 and v1: a source's last field is a whole file name. They load by splitting that into
// directory + label (the directory of the first source becomes the root) and are written back as v3.
namespace osr
{

// A source line exactly as the file carries it: "device" (capture node, audio field, label) or
// "jxs" (address, stream fields, label). The label is the last field in every version.
struct SessionSource
{
  std::vector<std::string> fields;

  bool is_device() const { return !fields.empty() && fields[0] == "device"; }
  bool is_jxs() const { return !fields.empty() && fields[0] == "jxs"; }
  const std::string& label() const
  {
    static const std::string empty;
    return fields.empty() ? empty : fields.back();
  }
};

struct SessionConf
{
  int version = kSessionVersion;
  std::string root;
  std::string codec = "dnxhr";
  std::string quality = "high";
  std::vector<SessionSource> sources;
};

inline std::vector<std::string> split_fields(const std::string& line)
{
  std::vector<std::string> fields;
  size_t start = 0;
  while (true)
  {
    const size_t tab = line.find('\t', start);
    fields.push_back(line.substr(start, tab == std::string::npos ? std::string::npos : tab - start));
    if (tab == std::string::npos)
      return fields;
    start = tab + 1;
  }
}

inline std::string join_fields(const std::vector<std::string>& fields)
{
  std::string line;
  for (const std::string& field : fields)
  {
    if (!line.empty())
      line.push_back('\t');
    line += field;
  }
  return line;
}

// The take's root name for a v2 file, from the first source's file name: the directory the take is
// written into, named after itself - "/shows/EDA_2026/nikon" gives "/shows/EDA_2026/EDA_2026", so
// the files become "/shows/EDA_2026/EDA_2026-nikon-001.mxf" and the camera keeps its label.
inline std::string root_from_file_path(const std::string& file)
{
  const size_t slash = file.find_last_of("/\\");
  if (slash == std::string::npos)
    return file;
  const std::string dir = file.substr(0, slash);
  const size_t parent_slash = dir.find_last_of("/\\");
  const std::string name = dir.substr(parent_slash == std::string::npos ? 0 : parent_slash + 1);
  return name.empty() ? dir : dir + "/" + name;
}

inline std::string file_name_of(const std::string& file)
{
  const size_t slash = file.find_last_of("/\\");
  return slash == std::string::npos ? file : file.substr(slash + 1);
}

inline SessionConf parse_session_conf(const std::string& text)
{
  SessionConf conf;
  // A file with no "v" line is v1, which carries no root line and no version: it migrates too.
  conf.version = 1;

  std::string first_file;
  size_t pos = 0;
  while (pos <= text.size())
  {
    const size_t eol = text.find('\n', pos);
    std::string line = text.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    pos = eol == std::string::npos ? text.size() + 1 : eol + 1;
    if (line.empty() || line[0] == '#')
      continue;

    std::vector<std::string> fields = split_fields(line);
    if (fields[0] == "v" && fields.size() > 1)
      conf.version = std::atoi(fields[1].c_str());
    else if (fields[0] == "root" && fields.size() > 1)
      conf.root = fields[1];
    else if (fields[0] == "codec" && fields.size() > 1)
      conf.codec = fields[1];
    else if (fields[0] == "quality" && fields.size() > 1)
      conf.quality = fields[1];
    else if (fields[0] == "device" || fields[0] == "jxs")
      conf.sources.push_back(SessionSource{fields});
  }

  if (conf.version >= kSessionVersion)
    return conf;

  // v2 and v1: the last field is a path. Same directory for the whole take, as it always was.
  for (SessionSource& source : conf.sources)
  {
    if (source.fields.size() < 2)
      continue;
    const std::string file = source.fields.back();
    if (file.empty())
      continue;
    if (first_file.empty())
      first_file = file;
    source.fields.back() = file_name_of(file);
  }
  if (conf.root.empty() && !first_file.empty())
    conf.root = root_from_file_path(first_file);
  conf.version = kSessionVersion;
  return conf;
}

inline std::string format_session_conf(const SessionConf& conf)
{
  std::string text = "v\t" + std::to_string(kSessionVersion) + "\n";
  text += "root\t" + conf.root + "\n";
  text += "codec\t" + conf.codec + "\n";
  text += "quality\t" + conf.quality + "\n";
  for (const SessionSource& source : conf.sources)
    text += join_fields(source.fields) + "\n";
  return text;
}

}  // namespace osr
