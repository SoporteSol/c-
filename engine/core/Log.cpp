#include "engine/core/Log.h"

#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <mutex>

namespace eng {

namespace {
std::mutex g_logMutex;
FILE*      g_logFile = nullptr;

void WriteLog(const char* level, const char* fmt, va_list args) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (!g_logFile) return;

    std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
#if defined(_WIN32)
    localtime_s(&tmBuf, &now);
#else
    tmBuf = *std::localtime(&now);
#endif
    fprintf(g_logFile, "[%02d:%02d:%02d][%s] ", tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec, level);
    vfprintf(g_logFile, fmt, args);
    fputc('\n', g_logFile);
    fflush(g_logFile);
}
} // namespace

void Log::Init(const std::string& path) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logFile) {
        fclose(g_logFile);
        g_logFile = nullptr;
    }
    std::error_code ec;
    std::filesystem::path p(path);
    if (p.has_parent_path()) {
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    g_logFile = fopen(path.c_str(), "w");
    if (!g_logFile) {
        g_logFile = fopen("engine.log", "w");
    }
    if (g_logFile) {
        fprintf(g_logFile, "=== Apex Studio Engine Log ===\n");
        fflush(g_logFile);
    }
}

void Log::Shutdown() {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logFile) {
        fprintf(g_logFile, "=== Log Shutdown ===\n");
        fflush(g_logFile);
        fclose(g_logFile);
        g_logFile = nullptr;
    }
}

void Log::Info(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLog("INFO", fmt, args);
    va_end(args);
}

void Log::Warn(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLog("WARN", fmt, args);
    va_end(args);
}

void Log::Error(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLog("ERROR", fmt, args);
    va_end(args);
}

} // namespace eng
