#pragma once

#include "../utils/files.h"
#include "record.h"
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>




namespace tiny_lsm {

class WAL 
{
public:
  WAL(const std::string& log_dir,size_t buffer_size,
      uint64_t checkpoint_tranc_id,uint64_t clean_interval,
      uint64_t file_size_limit);
  ~WAL();

  //整理需要重放的WAL日志并返回一个map
  //其中key为事务id,value为该事务的所有WAL操作记录
  static std::map<uint64_t,std::vector<Record>>
  recover(const std::string& log_dir,uint64_t checkpoint_tranc_id);

  // 将记录添加到缓冲区
  void log(const std::vector<Record>& records,bool force_flush=false);

  // 强制将缓冲区中的数据写入WAL文件
  void flush();

  void set_checkpoint_tranc_id(uint64_t checkpoint_tranc_id);

private:
  void cleaner();
  void cleanWALFile();
  void reset_file();

protected:
  //这两个数据成员是强绑定的
  std::string active_log_path_;      //当前写入的WAL文件路径
  FileObj log_file_;                 //当前写入的WAL文件对象
  
  //WAL文件的阈值,超过这个值就要创建新的WAL文件了
  size_t file_size_limit_;        
  
  //因为清理线程和主线程都要操作文件
  //所以log_file_和active_log_path_都要用互斥锁保护
  std::mutex mutex_;

  //Record数组,实际上是写入WAL文件之前的缓冲区
  std::vector<Record> log_buffer_;   
  //这也是阈值,log_buffer_的数据大小超过它就可能直接刷入WAL文件
  size_t buffer_size_;               
  
  //recover只会保存事务id>checkpoint_tranc_id_的记录
  //清理线程也只会删除所有记录的tranc_id都<=checkpoint_tranc_id的文件
  uint64_t checkpoint_tranc_id_;

  //清理线程和它需要的属性
  std::thread cleaner_thread_;
  std::atomic<bool> stop_cleaner_;
  uint64_t clean_interval_;
};
} // namespace tiny_lsm














