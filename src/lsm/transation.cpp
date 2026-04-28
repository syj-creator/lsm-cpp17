#include "../../include/lsm/engine.h"
#include "../../include/lsm/transaction.h"
#include "../../include/utils/files.h"
#include "../../include/utils/set_operation.h"
#include "spdlog/spdlog.h"
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <thread>
#include <vector>

namespace fs=std::filesystem;


namespace tiny_lsm {


// *********************** TranContext ***********************
TranContext::TranContext(uint64_t tranc_id,
    std::shared_ptr<LSMEngine> engine,
    std::shared_ptr<TranManager> tranManager,
    const IsolationLevel& isolation_level)
:tranc_id_(tranc_id),engine_(std::move(engine))
,tranManager_(std::move(tranManager))
,isolation_level_(isolation_level) 
{
  operations.push_back(Record::createRecord(tranc_id_));
}




//对于"读未提交"来说,它是将数据直接写入engine的
//但是这么做的话回滚就需要做相反的操作,因此必须在rollback_map_做记录

//而对于"读已提交"和"可重复读"来说,它们在commit之前不会把数据写入engine
//而是把它放入自己的暂存区temp_map_,这样它们不提交的话其他事务当然也读不到
void TranContext::put(const std::string& key,const std::string& value) 
{
  operations.push_back(Record::putRecord(tranc_id_,key,value));

  //"读未提交"隔离级别下的处理逻辑
  if(isolation_level_==IsolationLevel::READ_UNCOMMITTED)
  {
    const auto pre_res=engine_->get(key,0);   //直接读取的最新值
    rollback_map_[key]=pre_res;
    engine_->put(key,value,tranc_id_);
    return;
  }

  //put方法下"读已提交"和"可重复读"的处理逻辑是一样的
  temp_map_[key]=value;
}




//原理和put方法完全一样,不再赘述
void TranContext::remove(const std::string& key) 
{
  operations.push_back(Record::deleteRecord(tranc_id_,key));

  //"读未提交"隔离级别下的处理逻辑
  if(isolation_level_==IsolationLevel::READ_UNCOMMITTED)
  {
    const auto pre_res=engine_->get(key,0);   
    rollback_map_[key]=pre_res;
    engine_->remove(key,tranc_id_);
  }
  
  //remove方法下"读已提交"和"可重复读"的处理逻辑是一样的
  temp_map_[key]="";
}





//get方法其实是最好理解的,因为三种隔离级别本来就是根据读的区别来划分的

// 1.对于"读未提交",只需要从engine中读取最新版本的数据即可

// 2.对于"读已提交",也是从engine中读取数据,因为在这种隔离级别下只要在engine
//中的数据就是已经commit成功的,否则也不可能在engine中读到."读已提交"只是无脑
//读出最新版本的数据,而这种级别下只能读到最高的可见版本

// 3."可重复读",读某个key只需要在第一次读到它的时候把信息存入read_map_,
//以后再读这个key相关都可以从read_map_中读,从而保证每次读的结果都一样
std::optional<std::string> TranContext::get(const std::string& key) 
{
  std::optional<std::pair<std::string,uint64_t>> res;

  //"读未提交"处理逻辑最简单,直接从engine中读取最新版本的数据
  if(isolation_level_==IsolationLevel::READ_UNCOMMITTED)
  {
    res=engine_->get(key,0);
  }

  //另外两种隔离级别查找的逻辑
  else
  {
    //都是先从temp_map_中查找,找到就直接返回
    if(temp_map_.find(key)!=temp_map_.end())  return temp_map_[key];

    //"读已提交"会从engine中查找最大可见版本的key相关信息
    if(isolation_level_==IsolationLevel::READ_COMMITTED)
    {
      res=engine_->get(key,tranc_id_);
    }

    //"可重复读"则会优先从read_map_中查找
    else
    {
      if(read_map_.find(key)!=read_map_.end())  
      {
        res=read_map_[key];
      }
      else
      {
        res=engine_->get(key,tranc_id_);
        read_map_.emplace(key,res);
      }
    }
  }
  return res.has_value()?std::make_optional(res->first):std::nullopt;
}




//项目中只有"读未提交"的级别下commit一定成功,另外两种级别有可能失败

//凡是commit失败的事务和abort(回滚)的事务,它们相关的事务记录是一律不会
//写到wal文件中的,因此wal文件中的记录也只有两种:commit成功且持久化的事务 和 
//commit成功且没有持久化的事务(实际上是test_fail为true时候模拟数据库崩溃
//造成的结果),而数据库恢复的时候只需要利用后者的记录进行恢复
bool TranContext::commit(bool test_fail) 
{
  //"读未提交"的逻辑
  if(isolation_level_==IsolationLevel::READ_UNCOMMITTED)
  {
    operations.push_back(Record::commitRecord(tranc_id_));

    //确定可以提交成功之前要先写入wal文件
    bool wal_success=tranManager_->write_to_wal(operations);
    if(!wal_success)
    {
      throw std::runtime_error("write to wal failed");
    }

    //这里就是做了一个记号,engine的flush底层会调用memtable的flush_last函
    //数,是可以找到这个tranc_id的,知道这个事务不仅提交成功了还持久化了.
    //最后还会把这个tranc_id存入到tranManager_的flushedTrancIds_中
    engine_->memtable.put_("","",tranc_id_);
    tranManager_->add_ready_to_flush_tranc_id(tranc_id_,
          TransactionState::COMMITTED);
    return true;
  }


  //剩下两种隔离级别的逻辑(要先做冲突检测避免脏写)
  MemTable& memtable=engine_->memtable;
  std::lock_guard<std::shared_mutex> wlock1{memtable.frozen_mtx};
  std::lock_guard<std::shared_mutex> wlock2{memtable.cur_mtx};
  //先在memtable中找
  {
    //这是sst的锁.检测只涉及读不涉及写,因此这里用读锁
    std::shared_lock<std::shared_mutex> rlock3{engine_->ssts_mtx};
    
    for(const auto& [key,val]:temp_map_)
    {
      //这里先无视事务可见性的查找,如果发现数据库中已经存在的答案的版本大于
      //tem_map_中的版本(其实就是事务id更大),也就是说更晚创建的事务先提交
      //了同一个key的相关信息那么当前事务就判为提交失败,因为这样就表示冲突(脏写)
      const auto mem_res=memtable.get_(key,0);   

      //这种情况就是提交失败和回滚没有本质区别,TransactionState也是ABORTED
      if(mem_res.is_valid()&&mem_res.get_tranc_id()>tranc_id_)
      {
        tranManager_->add_ready_to_flush_tranc_id(tranc_id_,
              TransactionState::ABORTED);
        return false;
      }

      //走到这里说明memtable中的检测通过了,接下来是sst的检测
      //sst中已经持久化的最大事务id都<当前id,那么一定没有冲突
      if(tranManager_->get_max_flushed_tranc_id()<tranc_id_)
      {
        continue;
      }
    
      //这里就和上面memtable逻辑一样了
      const auto sst_res=engine_->sst_get_(key,0);
      if(sst_res.has_value())
      {
        const auto [val,tranc_id]=sst_res.value();
        
        //这里就是提交失败
        if(tranc_id>tranc_id_)
        {
          tranManager_->add_ready_to_flush_tranc_id(tranc_id_,
              TransactionState::ABORTED);
          return false;
        }
      }
    }
  }

  //到此为止检测完毕,开始正式将temp_map_中待提交的数据写入数据库
  //走到这里,commit是一定成功的,但是能不能持久化就不一定了
  operations.push_back(Record::commitRecord(tranc_id_));
  bool wal_success=tranManager_->write_to_wal(operations);
  if(!wal_success)
  {
    throw std::runtime_error("write to wal failed");
  }
  
  //这是数据库没有崩溃的情况,可以正常写入
  //如果test_fail为true数据就没法持久化了(但是提交是成功的)
  //正是针对这种情况才需要用wal文件恢复
  if(!test_fail)
  {
    for(const auto& [key,val]:temp_map_)
    {
      memtable.put_(key,val,tranc_id_);
    }

    //做个持久化成功的记号
    memtable.put_("","",tranc_id_);
  }
  tranManager_->add_ready_to_flush_tranc_id(tranc_id_,
      TransactionState::COMMITTED);
  return true;
}






//回滚只会成功,不可能失败,所以这返回类型设为void其实也行
//回滚逻辑下只有"读未提交"是特殊的,它需要根据rollback_map_恢复engine中的数据
bool TranContext::abort() 
{
  //只有"读未提交"级别下需要完成这一步
  if(isolation_level_==IsolationLevel::READ_UNCOMMITTED)
  {
    for(const auto& [key,res]:rollback_map_)
    {
      if(res.has_value())  
      {
        const auto [val,tranc_id]=res.value();
        engine_->put(key,val,tranc_id);
      }
      else  engine_->remove(key,tranc_id_);
    }
  }

  //另外两种隔离级别只要做下面的步骤就行
  tranManager_->add_ready_to_flush_tranc_id(tranc_id_,
        TransactionState::ABORTED);
  return true;
}




IsolationLevel TranContext::get_isolation_level() 
{
  return isolation_level_;
}











// *********************** TranManager ***********************

//初始化会先打开tranc文件
//然后初始化flushedTrancIds_,方式是调用read_tranc_id_file函数
TranManager::TranManager(std::string data_dir) 
:data_dir_(data_dir) 
{
  //初始化时读取持久化的事务状态信息
  
  auto file_path=get_tranc_id_file_path();
  if(!fs::exists(file_path))
  {
    tranc_id_file_=FileObj::open(file_path,true);
    flushedTrancIds_.insert(0);
  }
  else
  {
    tranc_id_file_=FileObj::open(file_path,false);
    read_tranc_id_file();
  }
}



//析构函数必须保证flushedTrancIds_信息都被写入trans文件
TranManager::~TranManager() 
{ 
  write_tranc_id_file(); 
}






//LSM构造函数会先针对所有有用的Wal文件进行恢复,最后再调用这个函数
//具体做法就是把所有已经存在的wal文件删了(因为刚刚才利用现在已经没用了)

//然后重新生成WAL对象,也会清空当前的flushedTrancIds_
//生成WAL对象的同时也启动了clean线程去取消所有记录的事务id都过时的wal文件
void TranManager::init_new_wal() 
{
  //先删除所有wal文件
  for(const auto& entry:fs::directory_iterator(data_dir_))
  {
    if(entry.path().filename().string().find("wal.")==0)
    {
      fs::remove(entry.path());
    }
  }

  //再初始化WAL对象(主要是启动了clean线程)
  //假如flushedTrancIds_中的id为:1,3,5,7,9
  //经过了LSM构造函数的恢复操作后, 2,4,6,8这些事务操作也当然就被持久化了
  //所以在wal的clean线程看来,id<=9的事务所有操作已经过期了
  //它后面看到一个wal文件所有记录都<=9就会把这个wal文件删除
  wal=std::make_shared<WAL>(data_dir_,128,get_max_flushed_tranc_id(),1,4096);
  flushedTrancIds_.clear();
  flushedTrancIds_.insert(nextTransactionId_.load()-1);
}




void TranManager::set_engine(std::shared_ptr<LSMEngine> engine) 
{
  engine_=std::move(engine);
}




//这个函数只会在TranManager的析构函数中调用
//把flushedTrancIds_中的事务id全部写入tranc文件

//tranc_file的格式如下
//nextTransactionId_(固定长度8B)
//flush_num,即flushed_id的数量(固定长度8B)
//flush_num个flushed_id(均为固定长度8B)
void TranManager::write_tranc_id_file() 
{
  //持久化事务状态信息

  uint64_t flush_num=flushedTrancIds_.size();
  std::vector<uint8_t> encoded((flush_num+2)*sizeof(uint64_t),0);
  size_t offset=0;

  //先编码nextTransactionId_
  ::memcpy(encoded.data()+offset,&nextTransactionId_,sizeof(uint64_t));
  offset+=sizeof(uint64_t);

  //再编码flush_num
  ::memcpy(encoded.data()+offset,&flush_num,sizeof(uint64_t));
  offset+=sizeof(uint64_t);

  //最后编码flush_num个flush_id
  for(const auto tranc_id:flushedTrancIds_)
  {
    ::memcpy(encoded.data()+offset,&tranc_id,sizeof(uint64_t));
    offset+=sizeof(uint64_t);
  }

  //到此为止编码完成,全部写入tranc_file
  tranc_id_file_.write(0,encoded);
  tranc_id_file_.sync();
}





//只会在TranManager初始化(构造函数)中调用
//把tranc文件中所有记录的tranc_id全部写到flushedTrancIds_中
void TranManager::read_tranc_id_file() 
{
  //读取持久化的事务状态信息

  size_t offset=0;

  //先读出nextTransactionId_
  nextTransactionId_=tranc_id_file_.read_uint64(offset);
  offset+=sizeof(uint64_t);

  //再读出flush_num
  uint64_t flush_num=tranc_id_file_.read_uint64(offset);
  offset+=sizeof(uint64_t);

  //最后读出flush_num个flush_id
  for(int i=0;i<flush_num;i++)
  {
    uint64_t flush_id=tranc_id_file_.read_uint64(offset);
    offset+=sizeof(uint64_t);
    flushedTrancIds_.insert(flush_id);
  }
}





//只会在TranContext类的commit函数和abort函数中调用
//必须明白readToFlushTrancIds保存的是已经提交但是还没有持久化到sst的事务id

//需要注意的细节:如果是提交失败,那么第二个参数也是TransactionState::ABORTED
//如果是commit成功,那么lsmEngine的memtable会插入("","",tranc_id)
//即key和value都为空表示提交成功的事务id
void TranManager::add_ready_to_flush_tranc_id(uint64_t tranc_id,TransactionState state) 
{
  std::lock_guard<std::mutex> lock{mutex_};
  readyToFlushTrancIds_[tranc_id]=state;
}




//只会在LsmEngine的flush函数中调用,实际上是memtable在刷盘时候如果
//找到了("","",tranc_id),那么就会明白这是commit成功的事务,并间接的
//调用这个函数.它会把==tranc_id的这个事务(已经持久化了)放入flushedTrancIds_
//中用来标记它已经持久化.至于<=tranc_id的事务都是提交失败或者回滚的
//那么这些事务的id也存入flushedTrancIds_(但实际上也没必要持久化只是标注)
void TranManager::add_flushed_tranc_id(uint64_t tranc_id) 
{
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<uint64_t> needRemove;
  for(const auto& [readyId,state]:readyToFlushTrancIds_) 
  {
    if(readyId<tranc_id&&state==TransactionState::ABORTED) 
    {
      flushedTrancIds_.insert(readyId);
      needRemove.push_back(readyId);
    } 
    else if(readyId==tranc_id) 
    {
      flushedTrancIds_.insert(readyId);
      needRemove.push_back(readyId);
      break;
    }
  }
  for(const auto id:needRemove)  readyToFlushTrancIds_.erase(id);
  flushedTrancIds_=compressSet<uint64_t>(flushedTrancIds_);
}





//简单的自增生成新的事务id给下一个TranContext对象
uint64_t TranManager::getNextTransactionId() 
{
  return nextTransactionId_.fetch_add(1);
}



std::set<uint64_t>& TranManager::get_flushed_tranc_ids() 
{
  return flushedTrancIds_;
}



//获取flushedTrancIds_的最大事务id(需保证size至少为1)
//WAL的clean线程需要它
uint64_t TranManager::get_max_flushed_tranc_id() 
{
  return *flushedTrancIds_.rbegin();
}


//获取flushedTrancIds_的最小事务id(需保证size至少为1)
//WAL::recover函数需要它
uint64_t TranManager::get_checkpoint_tranc_id() 
{
  return *flushedTrancIds_.begin();
}




//事务上下文分配.这是一个工厂函数,通过生成一个tranc_id
//再生成一个TranContext对象指针给用户当作事务句柄
std::shared_ptr<TranContext>
TranManager::new_tranc(const IsolationLevel& isolation_level) 
{
  uint64_t tranc_id=getNextTransactionId();
  return std::make_shared<TranContext>(
      tranc_id,engine_,shared_from_this(),isolation_level);
}




//获取tranc文件的路径
std::string TranManager::get_tranc_id_file_path() 
{
  if(data_dir_.empty())  data_dir_="./";
  return data_dir_+"/tranc_id";
}





//这个函数只会在LSM类的构造函数中一开始调用
//其实就是调用WAL类的recover函数,查找所有需要恢复的记录

std::map<uint64_t,std::vector<Record>> TranManager::check_recover() 
{
  //为什么这里是获取flushedTrancIds_中最小的id而不是最大的?
  //flushedTrancIds_中的id其实都是不需要恢复的,要么是回滚,要么提交失败
  //要么就已经是提交成功并且持久化成功的了.
  
  //而恢复数据,需要的就是提交成功但是因为崩溃而持久化失败的事务
  //比如flushedTrancIds_中的数字是:1,3,5,6,9,11
  //那么显然>1的事务id都有可能是需要恢复的,都是WAL::recover需要收集的
  //至于3,5,6...这些已经出现在flushedTrancIds_中的其实也不需要恢复
  //LSM的构造函数可以排除所有已经出现在flushedTrancIds_中的事务id

  return WAL::recover(data_dir_,get_checkpoint_tranc_id());
}




//这个函数只会在TranContext类的commit方法中,commit成功的情况下 被调用
//其实就是调用WAL类的log方法把事务记录写入WAL日志
//当然如果文件sync失败抛出异常就会返回true
bool TranManager::write_to_wal(const std::vector<Record>& records) 
{  
  try
  {
    wal->log(records,true);
  }
  catch(const std::exception& e)
  {
    return false;
  }
  return true;
}
} // namespace tiny_lsm






