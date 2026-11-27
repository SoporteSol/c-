#pragma once

#include <string>

namespace eng {

class Log {
public:
    static void Init(const std::string& path = "assets/engine.log");
    static void Shutdown();

    static void Info(const char* fmt, ...);
    static void Warn(const char* fmt, ...);
    static void Error(const char* fmt, ...);
};

} // namespace eng
