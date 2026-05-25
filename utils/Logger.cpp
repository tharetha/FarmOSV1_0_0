# include "Logger.hpp" 

std::mutex Logger::MessageQueueMutex;
std::queue<LoggerStructure> Logger::messageQueue;
std::condition_variable Logger::cv;
std::thread Logger::worker_thread;
std::atomic<bool> Logger::running = false;

