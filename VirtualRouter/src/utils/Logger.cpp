#include "utils/Logger.h"
#include <iostream>
#include <chrono>
#include <ctime>
#include "utils/text/Json.hpp"
#include <fstream>
#include <iomanip> // for std::put_time
#include <arpa/inet.h> // for inet_pton
#include <unistd.h> // for close
#include <cstring>
#include <atomic>

namespace utils
{

#ifndef CONFIG_FILE
#define CONFIG_FILE "./configs/Configs.json"
#endif

Logger& Logger::getInstance()
{
    static Logger instance;
    return instance;
}

Logger::Logger()
    : running(false), serverIP_("127.0.0.1"), serverPort_(54000), 
    minLogLevel_(LogLevel::INFO), timestampFormat_("%Y-%m-%d %H:%M:%S"), sock_(-1) {
}

Logger::~Logger()
{
    running = false;
    queueCV_.notify_all();
    if (senderThread_.joinable())
    {
        senderThread_.join();
    }
    if (sock_ != -1) {
        close(sock_);
    }
}

void Logger::initialize(bool start, bool isolateMode)
{
    if (!start || running) {
        return;
    }

    isolatedMode = isolateMode;

    json::JsonNode configJson;
    std::string configPath = CONFIG_FILE;
    try
    {
        configJson = json::load(configPath);
    }
    catch(const std::exception &e)
    {
        std::cerr << "JSON Parse Error: " << e.what() << std::endl;
        return;
    }

    if (configJson.contains("Logger"))
    {
        if (configJson["Logger"].contains("IP") && configJson["Logger"].contains("Port"))
        {
            serverIP_ = std::string(configJson["Logger"]["IP"].asString());
            int tempPort  = static_cast<int>(configJson["Logger"]["Port"].asNumber());
            if (tempPort < 0)
            {
                std::cerr << "Invalid port number in config file: " << tempPort << std::endl;
                serverPort_ = 54000; // Default port
            }
            else
            {
                serverPort_ = static_cast<uint16_t>(tempPort);
            }
        }
        else
        {
            std::cerr << "Logger configuration incomplete in config file." << std::endl;
            return;
        }

        if (configJson["Logger"].contains("LogLevel"))
        {
            std::string levelStr = std::string(configJson["Logger"]["LogLevel"].asString());
            if (levelStr == "INFO")
            {
                minLogLevel_ = LogLevel::INFO;
            }
            else if (levelStr == "DEBUG")
            {
                minLogLevel_ = LogLevel::DEBUG_LEVEL;
            }
            else if(levelStr == "WARN")
            {
                minLogLevel_ = LogLevel::WARN;
            }
            else if (levelStr == "ERROR")
            {
                minLogLevel_ = LogLevel::ERROR;
            }
            else
            {
                std::cerr << "Unknown LogLevel in config file: " << levelStr << ". Using INFO" << std::endl;
                minLogLevel_ = LogLevel::INFO;
            }
        }

        if (configJson["Logger"].contains("TimestampFormat"))
        {
            std::string formatStr = std::string(configJson["Logger"]["TimestampFormat"].asString());
            timestampFormat_ = formatStr;
        }
    }
    else
    {
        std::cerr << "Logger configuration missing in config file." << std::endl;
        return;
    }

    running = true;
    
    connectToServer();

    senderThread_ = std::thread(&Logger::processLogs, this);
}

void Logger::connectToServer()
{
    sock_ = socket(AF_INET, SOCK_STREAM, 0);
    if (sock_ < 0)
    {
        std::cerr << "Logger: Failed to create socket." << std::endl;
        exit(EXIT_FAILURE);
    }

    sockaddr_in serverAddr;
    serverAddr.sin_family = AF_INET;
    serverAddr.sin_port = htons(serverPort_);

    if (inet_pton(AF_INET, serverIP_.c_str(), &serverAddr.sin_addr) <= 0)
    {
        std::cerr << "Logger: Connection to Log Server failed." << std::endl;
        close(sock_);
        running = false;
        return;
    }

    if (connect(sock_, reinterpret_cast<sockaddr*>(&serverAddr), sizeof(serverAddr)) < 0)
    {
        std::cerr << "Logger: Connection to Log Server failed" << std::endl;
        close (sock_);
        running = false;
        return;
    }

    std::cout << "Logger: Connected to Log Server at " << serverIP_ << ":" << serverPort_ << std::endl;
}

void Logger::enqueue(const std::string& message, LogLevel level)
{
    if (static_cast<int>(level) < static_cast<int>(minLogLevel_))
    {
        return; // Discard the message
    }
    
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        logQueue_.emplace(message, level);
    }
    queueCV_.notify_one();
}

void Logger::processLogs()
{
    while (running)
    {
        std::unique_lock<std::mutex> lock(queueMutex_);
        queueCV_.wait(lock, [this]() { return !logQueue_.empty() || !running; });

        while (!logQueue_.empty())
        {
            auto [msg, level] = logQueue_.front();
            logQueue_.pop();
            lock.unlock();

                    ssize_t bytesSent = send(sock_, msg.c_str(), msg.size(), 0);
            if (bytesSent < 0) {
                std::cerr << "Logger: Failed to send log message. Attempting to reconnect..." << std::endl;
                close(sock_);
                connectToServer();
            }

            lock.lock();
        }
    }
}

std::string Logger::getLogLevelString(LogLevel level)
{
    switch (level)
    {
        case LogLevel::INFO: return "INFO";
        case LogLevel::DEBUG_LEVEL: return "DEBUG";
        case LogLevel::WARN: return "WARN";
        case LogLevel::ERROR: return "ERROR";
        default:              return "UNKNOWN";
    }
}

std::string Logger::getCurrentTimestamp()
{
    auto now = std::chrono::system_clock::now();
    std::time_t now_time = std::chrono::system_clock::to_time_t(now);
    std::tm local_tm;

    localtime_r(&now_time, &local_tm);

    std::ostringstream oss;
    oss << std::put_time(&local_tm, timestampFormat_.c_str());
    return oss.str();
}


LogStream::LogStream(Logger& logger, LogLevel level, bool isFiltered)
    : filtered(isFiltered), logger_(logger), level_(level) {}

LogStream::~LogStream() {
    if (!logger_.running) { return; }
    std::string msg = stream_.str();
    if (!msg.empty() && msg.back() == '\n')
    {
        msg.pop_back();
    }

    std::string formattedMsg = "[" + logger_.getCurrentTimestamp() + "] [" + logger_.getLogLevelString(level_) + "] " + msg + "\n";
    
    if (!filtered) 
    {
        logger_.enqueue(formattedMsg, level_);
    }
}

LogStream& LogStream::operator<<(std::ostream& (*manip)(std::ostream&))
{
    stream_ << manip;
    return *this;
}


LogStream Logger::info(bool isolate)
{
    if (isolatedMode)
    {
        return LogStream(*this, LogLevel::INFO, !isolate);
    }
    return LogStream(*this, LogLevel::INFO);
}

LogStream Logger::debug(bool isolate)
{
    if (isolatedMode)
    {
        return LogStream(*this, LogLevel::DEBUG_LEVEL, !isolate);
    }
    return LogStream(*this, LogLevel::DEBUG_LEVEL);
}

LogStream Logger::warn(bool isolate)
{
    if (isolatedMode)
    {
        return LogStream(*this, LogLevel::WARN, !isolate);
    }
    return LogStream(*this, LogLevel::WARN);
}

LogStream Logger::error(bool isolate)
{
    if (isolatedMode)
    {
        return LogStream(*this, LogLevel::ERROR, !isolate);
    }
    return LogStream(*this, LogLevel::ERROR);
}

} // namespace utils
