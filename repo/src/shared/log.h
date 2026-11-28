#pragma once

namespace vp {

// File logger shared by the injector and the injected client. Writes to
// %LOCALAPPDATA%\Vesper\<name>.log and mirrors to OutputDebugString.
void logOpen(const char* fileName);
void logClose();
void logf(const char* fmt, ...);

} // namespace vp
