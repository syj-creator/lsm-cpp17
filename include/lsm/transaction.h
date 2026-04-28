#pragma once

#include "../utils/files.h"
#include "../wal/wal.h"
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include <set>



namespace tiny_lsm {

//本项目只实现了以下三种隔离级别,没有实现"可串行化"
enum class IsolationLevel 
{
  READ_UNCOMMITTED,
  READ_COMMITTED,
  REPEATABLE_READ
};



//如果事务提交失败或者是回滚,那么状态都会是ABORTED
//如果事务提交成功(不管是否出现崩溃而没有持久化),状态都是COMMITTED
enum class TransactionState 
{
  COMMITTED,
  ABORTED
};



inline std::string isolation_level_to_string(const IsolationLevel& level) 
{
  switch(level) 
  {
  case IsolationLevel::READ_UNCOMMITTED:
    return "READ_UNCOMMITTED";
  case IsolationLevel::READ_COMMITTED:
    return "READ_COMMITTED";
  case IsolationLevel::REPEATABLE_READ:
    return "REPEATABLE_READ";
  default:
    return "UNKNOWN";
  }
}




class LSMEngine;
class TranManager;



//和LSM一样是暴露给用户的,可以理解成事务操作的句柄
class TranContext 
{
  friend class TranManager;

public:
  TranContext(uint64_t tranc_id,std::shared_ptr<LSMEngine> engine,
      std::shared_ptr<TranManager> tranManager,
      const IsolationLevel& isolation_level);
  void put(const std::string& key,const std::string& value);
  void remove(const std::string& key);
  std::optional<std::string> get(const std::string& key);

  //test_fail=true是测试中手动触发的崩溃
  //这样就导致很有可能即便事务已经commit但依旧有可能没有持久化到sst上
  //但是这种情况下依旧可以通过写wal日志来恢复
  bool commit(bool test_fail=false);
  bool abort();
  IsolationLevel get_isolation_level();


private:
  std::shared_ptr<LSMEngine> engine_;
  std::shared_ptr<TranManager> tranManager_;
  uint64_t tranc_id_;    //事务的id

  //TranContext在调用各种方法时候会在这里写入对应的记录
  //commit如果成功,就会让wal直接把所有记录写进去
  std::vector<Record> operations;

  //对于"读已提交"和"可重复读"两种隔离级别
  //commit之前的put和remove都不可能直接往engine中写入数据
  //而是暂存在temp_map_中
  std::unordered_map<std::string,std::string> temp_map_;

  IsolationLevel isolation_level_;   //这个事务的隔离级别

  //read_map_只有"可重复读"的隔离级别下用的到
  //在这种隔离级别下读某一个key只有第一次会去engine中读,然后把结果放入read_map_
  //以后读这个key相关的信息都会在read_map_中读到了
  std::unordered_map<std::string,
      std::optional<std::pair<std::string,uint64_t>>> read_map_;

  //rollback_map_只有在"读未提交"的隔离级别下用的到
  //在这种隔离级别下不管有没有commit,put和remove都是直接往engine中写
  //那么rollback_map肯定需要保存key对应的以前信息,方便abort时恢复
  std::unordered_map<std::string,
      std::optional<std::pair<std::string,uint64_t>>> rollback_map_;
};








class TranManager 
:public std::enable_shared_from_this<TranManager> 
{
public:
  TranManager(std::string data_dir);
  ~TranManager();
  void init_new_wal();
  void set_engine(std::shared_ptr<LSMEngine> engine);
  std::shared_ptr<TranContext> new_tranc(const IsolationLevel& isolation_level);

  uint64_t getNextTransactionId();
  uint64_t get_max_flushed_tranc_id();
  uint64_t get_checkpoint_tranc_id();
  std::set<uint64_t>& get_flushed_tranc_ids();

  void add_ready_to_flush_tranc_id(uint64_t tranc_id,TransactionState state);
  void add_flushed_tranc_id(uint64_t tranc_id);

  bool write_to_wal(const std::vector<Record>& records);

  std::map<uint64_t,std::vector<Record>> check_recover();

  std::string get_tranc_id_file_path();
  void write_tranc_id_file();
  void read_tranc_id_file();


private:
  mutable std::mutex mutex_;
  std::shared_ptr<LSMEngine> engine_;
  std::shared_ptr<WAL> wal;
  std::string data_dir_;

  //和下面的flushedTrancIds_一样,nextTransactionId_也是需要持久化保存的
  std::atomic<uint64_t> nextTransactionId_=1;

  //回滚的事务id会放在这里,提交成功但还目前还没有刷到sst的事务id也会存到这里
  std::map<uint64_t,TransactionState> readyToFlushTrancIds_;


  //事务已经持久化到sst,这个数据成员非常重要
  //析构函数会把它刷到磁盘文件上,构造函数则会读取文件初始化它
  
  //它内部存放的是事务id来源于三种事务
  // 1.回滚(abort)的事务
  // 2.提交(commit)失败的事务(效果和回滚是一样的)
  // 3.提交成功并且也正常持久化到sst的事务

  //而对于第4种(提交成功但是因为崩溃而没有持久化成功的事务),则不会保存它的id
  std::set<uint64_t> flushedTrancIds_;

  //这个文件保存flushedTrancIds_中的数据
  FileObj tranc_id_file_;    
};
} // namespace tiny_lsm