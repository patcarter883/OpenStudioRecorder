#pragma once

#include <string>

// The take's file names: one root for the session plus one label per camera, and a three-digit
// segment number after them ("<root>-<label>-001.mxf"). The number is claimed by creating the file
// with O_EXCL, so two cameras - or two runs against the same folder - cannot be given the same one.
namespace osr
{

// A camera's label as it appears in a file name: lower case, letters and digits kept, every run of
// anything else collapsed to one '-', and "cam" when nothing is left.
std::string sanitise_label(const std::string& text);

// "<stem>-<NNN><extension>". Pure: it names a file, it does not touch the disk.
std::string numbered_path(const std::string& stem, int number, const std::string& extension);

// The first free "<stem>-<NNN><extension>", created exclusively and closed again. The caller is
// handed a number no other camera can take, and an existing file is never reused or truncated.
// Empty when no name could be claimed (an unwritable directory, or the numbers are exhausted).
std::string reserve_path(const std::string& stem, const std::string& extension);

}  // namespace osr
