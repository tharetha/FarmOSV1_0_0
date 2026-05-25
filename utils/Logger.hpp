# ifndef LOGGER_H
# define LOGGER_H

# include <chrono>
# include <thread>
# include <atomic>
# include <mutex>
# include <string>
# include <ctime>
# include <iomanip>
# include <queue>
# include <fstream>
# include <iostream>
# include <condition_variable>

/////////////////////////////////////////////////////
////////////////////////////////////////////////////
///////////////////////////////////////////////////

enum class Level{
   INFO=1,
   WARN,
   ERROR,
   DEBUG,
};

struct LoggerStructure{
   std::string message;
   Level levels;
   std::time_t timestamp;

   LoggerStructure(const std::string& message, Level level){
      auto now = std::chrono::system_clock::now();
      this->timestamp = std::chrono::system_clock::to_time_t(now);
      this->levels = level;
      this->message = message;
   }
};


class Logger{
   private:
      // shared mutex and message queue
      static std::mutex MessageQueueMutex;
      static std::queue<LoggerStructure> messageQueue;
      static std::condition_variable cv;
      static std::thread worker_thread;
      static std::atomic<bool> running;
      static std::atomic<bool> accepting_logs;

   public:
      static void start(){
         bool expected = false;
         if(!Logger::running.compare_exchange_strong(expected, true))
            return; // already running

         Logger::worker_thread = std::thread(&Logger::Log);
      }

      static void stop(){
         bool expected = true;
         if(!running.compare_exchange_strong(expected, false))
            return; // already stopped

         cv.notify_all();   // wake the sleeping logger

         if(worker_thread.joinable())
            worker_thread.join();
      }
      // threaded log function
      static void Log(){ 
         std::ofstream logfile("LogerFile.txt", std::ios::app);

         while (true){   
            std::queue<LoggerStructure> localQueue;

            {
                  std::unique_lock<std::mutex> lock(MessageQueueMutex);
                  cv.wait(lock, [](){
                     return !messageQueue.empty() || !running;
                  });

                  if (!running && messageQueue.empty())
                     break;

                  // O(1) swap instead of queue copying
                  std::swap(messageQueue, localQueue);
            }

            while (!localQueue.empty()) {
                  const auto& buff = localQueue.front();
                  logfile << buff.message
                        << "|-|"
                        << ret_enum_string(buff.levels)
                        << "|-|"
                        << std::put_time(std::localtime(&buff.timestamp), "%Y-%m-%d %H:%M:%S")
                        << "\n";
                  localQueue.pop();
            }

            logfile.flush(); // ensures durability
         }

         logfile.close();
      }


      // helper returning the string val of enum obj
      static std::string ret_enum_string(Level lvl){
         switch (lvl){
            case Level::INFO: {return "info";}
            case Level::WARN: {return "warn";}
            case Level::ERROR: {return "error";}
            case Level::DEBUG: {return "debug";}
            default: {return "N/A";}
         }
      }

      static void info(const std::string& msg){

         // info log 
         Level lvl = Level::INFO;
         LoggerStructure newLog(msg, lvl);
         {
            std::lock_guard<std::mutex> lock(MessageQueueMutex);
            if (!Logger::running)
               return;
            // locked safe access to message queue
            messageQueue.push(std::move(newLog));
            cv.notify_one();
         }
      }
      static void err(const std::string& msg){
         if (!Logger::running)
            return;
         // info log 
         Level lvl = Level::ERROR;
         LoggerStructure newLog(msg, lvl);
         {
            std::lock_guard<std::mutex> lock(MessageQueueMutex);
            if (!Logger::running)
               return;
            // locked safe access to message queue
            messageQueue.push(std::move(newLog));
            cv.notify_one();         
         }
      }
      static void warn(const std::string& msg){
         // info log 
         Level lvl = Level::WARN;
         LoggerStructure newLog(msg, lvl);
         {
            std::lock_guard<std::mutex> lock(MessageQueueMutex);
            if (!Logger::running)
               return;
            // locked safe access to message queue
            messageQueue.push(std::move(newLog));
            cv.notify_one(); 
         }
    
      }
      static void debug(const std::string& msg){
         // info log 
         Level lvl = Level::DEBUG;
         LoggerStructure newLog(msg, lvl);
         {
            std::lock_guard<std::mutex> lock(MessageQueueMutex);
            if (!Logger::running)
               return;
            // locked safe access to message queue
            messageQueue.push(std::move(newLog));
            cv.notify_one();
         }
      }


};
/////////////////////////////////////////////////////
////////////////////////////////////////////////////
///////////////////////////////////////////////////

# endif

/////////////////////////////////////////////////////
////////////////////////////////////////////////////
///////////////////////////////////////////////////