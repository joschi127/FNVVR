#include <utility>

#include "log.h"

#include "../util_env.h"
#include "../config/config.h"

#ifdef _WIN32
#include <algorithm>
#include <cstdio>
#include <vector>
#include <windows.h>
#endif

namespace dxvk {

#ifdef _WIN32
  namespace {

    // How many older logs stay in logs-archive/ next to the log, per log name.
    constexpr size_t MaxArchivedLogs = 10;

    std::wstring withoutLogExtension(const std::wstring& path) {
      const std::wstring ext = L".log";
      if (path.size() >= ext.size() && path.compare(path.size() - ext.size(), ext.size(), ext) == 0)
        return path.substr(0, path.size() - ext.size());
      return path;
    }

    // Before a new log starts: the last log becomes <name>.previous.log, and the
    // one before it moves to logs-archive/<name>_<its last write time>.log, so a
    // crash's log survives a few restarts. Only the newest MaxArchivedLogs stay.
    void keepEarlierLogs(const std::wstring& path) {
      if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
        return;

      std::wstring stem = withoutLogExtension(path);
      std::wstring previous = stem + L".previous.log";
      size_t slash = stem.find_last_of(L"/\\");
      std::wstring folder = slash == std::wstring::npos ? std::wstring() : stem.substr(0, slash + 1);
      std::wstring name = slash == std::wstring::npos ? stem : stem.substr(slash + 1);
      std::wstring archive = folder + L"logs-archive";

      WIN32_FILE_ATTRIBUTE_DATA data = { };
      if (GetFileAttributesExW(previous.c_str(), GetFileExInfoStandard, &data)) {
        FILETIME local = { };
        SYSTEMTIME time = { };
        FileTimeToLocalFileTime(&data.ftLastWriteTime, &local);
        FileTimeToSystemTime(&local, &time);
        wchar_t stamp[32];
        std::swprintf(stamp, 32, L"_%04u%02u%02u-%02u%02u%02u.log",
          time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond);
        CreateDirectoryW(archive.c_str(), nullptr);
        MoveFileExW(previous.c_str(), (archive + L"\\" + name + stamp).c_str(), MOVEFILE_REPLACE_EXISTING);

        std::vector<std::wstring> archived;
        WIN32_FIND_DATAW found;
        HANDLE search = FindFirstFileW((archive + L"\\" + name + L"_*.log").c_str(), &found);
        if (search != INVALID_HANDLE_VALUE) {
          do {
            archived.push_back(found.cFileName);
          } while (FindNextFileW(search, &found));
          FindClose(search);
        }
        std::sort(archived.begin(), archived.end());
        for (size_t i = 0; i + MaxArchivedLogs < archived.size(); i++)
          DeleteFileW((archive + L"\\" + archived[i]).c_str());
      }

      MoveFileExW(path.c_str(), previous.c_str(), MOVEFILE_REPLACE_EXISTING);
    }

  }
#endif

  Logger::Logger(const std::string& fileName)
  : m_fileName(fileName) {

  }
  
  
  Logger::~Logger() { }
  
  
  void Logger::trace(const std::string& message) {
    s_instance.emitMsg(LogLevel::Trace, message);
  }
  
  
  void Logger::debug(const std::string& message) {
    s_instance.emitMsg(LogLevel::Debug, message);
  }
  
  
  void Logger::info(const std::string& message) {
    s_instance.emitMsg(LogLevel::Info, message);
  }
  
  
  void Logger::warn(const std::string& message) {
    s_instance.emitMsg(LogLevel::Warn, message);
  }
  
  
  void Logger::err(const std::string& message) {
    s_instance.emitMsg(LogLevel::Error, message);
  }
  
  
  void Logger::log(LogLevel level, const std::string& message) {
    s_instance.emitMsg(level, message);
  }
  
  
  void Logger::initialize() {
    // The level can come from dxvk.conf, so it is resolved on first use
    // and not in the constructor, which runs during static initialization.
    std::call_once(m_initFlag, [this] { m_minLevel = getMinLogLevel(); });
  }


  void Logger::emitMsg(LogLevel level, const std::string& message) {
    initialize();

    if (level >= m_minLevel) {
      std::lock_guard<dxvk::mutex> lock(m_mutex);
      
      static std::array<const char*, 5> s_prefixes
        = {{ "trace: ", "debug: ", "info:  ", "warn:  ", "err:   " }};
      
      const char* prefix = s_prefixes.at(static_cast<uint32_t>(level));

      if (!std::exchange(m_initialized, true)) {
#ifdef _WIN32
        HMODULE ntdll = GetModuleHandleA("ntdll.dll");

        if (ntdll)
          m_wineLogOutput = reinterpret_cast<PFN_wineLogOutput>(GetProcAddress(ntdll, "__wine_dbg_output"));
#endif
        auto path = getFileName(m_fileName);

        if (!path.empty()) {
#ifdef _WIN32
          keepEarlierLogs(str::topath(path.c_str()));
#endif
          m_fileStream = std::ofstream(str::topath(path.c_str()).c_str());
        }
      }

      std::stringstream stream(message);
      std::string line;

      while (std::getline(stream, line, '\n')) {
        std::stringstream outstream;
        outstream << prefix << line << std::endl;

        std::string adjusted = outstream.str();

        if (!adjusted.empty()) {
#ifdef _WIN32
          if (m_wineLogOutput) {
            // __wine_dbg_output tries to buffer lines up to 1020 characters
            // including null terminator, and will cause a hang if we submit
            // anything longer than that even in consecutive calls. Work
            // around this by splitting long lines into multiple lines.
            constexpr size_t MaxDebugBufferLength = 1018;

            if (adjusted.size() <= MaxDebugBufferLength) {
              m_wineLogOutput(adjusted.c_str());
            } else {
              std::array<char, MaxDebugBufferLength + 2u> buffer;

              for (size_t i = 0; i < adjusted.size(); i += MaxDebugBufferLength) {
                size_t size = std::min(adjusted.size() - i, MaxDebugBufferLength);

                std::strncpy(buffer.data(), &adjusted[i], size);
                if (buffer[size - 1u] != '\n')
                  buffer[size++] = '\n';

                buffer[size] = '\0';
                m_wineLogOutput(buffer.data());
              }
            }
          }

          // Don't log anything to stderr if we're not on wine. Usually games are
          // compiled as gui apps anyway, and emitting anything to the standard
          // output streams can crash certain games.
#else
          // For native builds, logging to stderr should be fine.
          std::cerr << adjusted;
#endif
        }

        if (m_fileStream) {
          m_fileStream << adjusted;
          m_fileStream.flush();
        }
      }
    }
  }
  
  
  std::string Logger::getFileName(const std::string& base) {
    std::string path = env::getEnvVar("DXVK_LOG_PATH");
    
    if (path == "none")
      return std::string();

    // Without an explicit path, the log goes next to the executable
    if (path.empty())
      path = env::getExeDirectory();

    if (!path.empty() && *path.rbegin() != '/')
      path += '/';

    std::string exeName = env::getExeBaseName();
    path += exeName + "_" + base;
    return path;
  }


  LogLevel Logger::getMinLogLevel() {
    const std::array<std::pair<const char*, LogLevel>, 6> logLevels = {{
      { "trace", LogLevel::Trace },
      { "debug", LogLevel::Debug },
      { "info",  LogLevel::Info  },
      { "warn",  LogLevel::Warn  },
      { "error", LogLevel::Error },
      { "none",  LogLevel::None  },
    }};
    
    // The environment wins over dxvk.conf (option dxvk.logLevel)
    std::string logLevelStr = env::getEnvVar("DXVK_LOG_LEVEL");

    for (const auto& pair : logLevels) {
      if (logLevelStr == pair.first)
        return pair.second;
    }

    logLevelStr = Config::getUserConfig(true).getOption<std::string>("dxvk.logLevel", "");

    for (const auto& pair : logLevels) {
      if (logLevelStr == pair.first)
        return pair.second;
    }
    
    return LogLevel::Info;
  }
  
}
