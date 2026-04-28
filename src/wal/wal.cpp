#include "../../include/wal/wal.h"
#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <vector>

namespace fs=std::filesystem;


namespace tiny_lsm {

//从零开始的WAL初始化流程
//这个checkpoint_tranc_id其实是tranManager类中已持久化事务id中最大的
//实际上只有clean线程需要用到checkpoint_tranc_id
WAL::WAL(const std::string& log_dir,size_t buffer_size,
    uint64_t checkpoint_tranc_id,uint64_t clean_interval,
    uint64_t file_size_limit)
:buffer_size_(buffer_size),checkpoint_tranc_id_(checkpoint_tranc_id)
,stop_cleaner_(false),clean_interval_(clean_interval)
,file_size_limit_(file_size_limit) 
{
  active_log_path_=log_dir+"/wal.0";
  log_file_=FileObj::open(active_log_path_,true);
  cleaner_thread_=std::thread{&WAL::cleaner,this};
}



//WAL的析构函数肯定要负责把log_buffer_剩下内容强制写入文件
WAL::~WAL() 
{
  log({},true);   
  {
    std::lock_guard<std::mutex> lock{mutex_};
    stop_cleaner_.store(true);
  }
  if(cleaner_thread_.joinable())  cleaner_thread_.join();
  log_file_.sync();
}




//只会被LSM构造函数间接的调用用来恢复数据
//这个函数先是查询各wal文件,然后遍历各个文件中所有记录
//如果记录的tranc_id>checkpoint_tranc_id就需要存下来用来恢复,反之不需要
//最后返回的map,value为这个Record对象本身,key为它的tranc_id

//但是这个checkpoint_tranc_id和clean线程中的不一样
//它是tranManager类中已持久化事务中id最小的那个(而非最大)
std::map<uint64_t,std::vector<Record>>
WAL::recover(const std::string& log_dir,uint64_t checkpoint_tranc_id) 
{
  //检查需要重放的WAL日志
  
  std::map<uint64_t,std::vector<Record>> record_map;
  if(!fs::exists(log_dir))  return record_map;

  //开始收集所有的wal文件
  std::vector<std::string> path_vec;
  for(const auto& entry:fs::directory_iterator(log_dir))
  {
    //再次强调WAL的格式为 wal.<seq>

    if(!entry.is_regular_file())  continue;
    std::string filename=entry.path().filename().string();
    if(filename.substr(0,4)!="wal.")  continue;
    path_vec.push_back(entry.path().string());
  }

  //所有wal文件按照seq大小排序
  std::sort(path_vec.begin(),path_vec.end(),
      [](const std::string& a,const std::string& b)
      {
        auto a_seq_str=a.substr(a.find_last_of('.')+1);
        auto b_seq_str=b.substr(b.find_last_of('.')+1);
        return std::stoull(a_seq_str)<std::stoull(b_seq_str);
      });

  for(const auto& wal_path:path_vec)
  {
    auto wal_file=FileObj::open(wal_path,false);
    auto wal_records_encoded=wal_file.read_to_slice(0,wal_file.size());
    //解码出Record数组
    std::vector<Record> record_vec=Record::decode(wal_records_encoded);
      
    //只有tranc_id>checkpoint_tranc_id的记录才会被添加到map中
    for(auto& record:record_vec)
    {
      if(record.getTrancId()>checkpoint_tranc_id)
      {
        record_map[record.getTrancId()].push_back(std::move(record));
      }
    }
  }
  return record_map;
}






// commit 时 强制写入
void WAL::flush()
{
  // TODO  强制刷盘
  // ? 取决于log 实现是否使用了缓冲区或者异步的实现

}



void WAL::set_checkpoint_tranc_id(uint64_t checkpoint_tranc_id) 
{
  checkpoint_tranc_id_=checkpoint_tranc_id; 
}





//最核心的函数,实现WAL的写入流程,将事务记录(Record)内容持久化
//实际上是先把records数组的Record对象全部放到日志缓冲区log_buffer_中
//如果log_buffer_的大小超过阈值或者force_flush为true就会强行写入WAL文件
//如果WAL文件大小也超过了阈值,就会调用reset_file函数新建一个WAL文件

//最后注意,实际上真正的写日志只会在commit或者abort事务中进行
void WAL::log(const std::vector<Record>& records,bool force_flush) 
{  
  for(const auto& record:records)
  {
    log_buffer_.push_back(record);
  }

  //如果没有超出阈值也没有要求强制写入,那么执行到这里就能返回了
  if(log_buffer_.size()<buffer_size_&&!force_flush)  return;

  std::lock_guard<std::mutex> lock{mutex_};
  //这里开始写入文件
  auto temp_buf=std::move(log_buffer_);
  for(const auto& record:temp_buf)
  {
    std::vector<uint8_t> record_encoded=record.encode();
    log_file_.append(record_encoded);
  }

  //刚刚只是写到文件缓冲区,现在再保证同步刷入磁盘
  if(!log_file_.sync())
  {
    throw std::runtime_error("Failed to sync WAL file");
  }

  //如果当前WAL文件也超过了阈值就要调用reset_file函数新建一个WAL文件
  if(log_file_.size()>file_size_limit_)  reset_file();
}






//WAL文件的清理线程绑定的就是这个函数,while循环中一直调用cleanWALFile函数
//注意:clean线程的启动在WAL::recover之后
void WAL::cleaner() 
{
  while(true)
  {
    std::this_thread::sleep_for(std::chrono::seconds(clean_interval_));
    if(stop_cleaner_)  break;
    cleanWALFile(); 
  }
}




//清理线程的主要工作
void WAL::cleanWALFile() 
{  
  std::string dir_path;
  {
    std::lock_guard<std::mutex> lock{mutex_};
    if(active_log_path_.find('/')!=std::string::npos)
    {
      dir_path=active_log_path_.substr(0,
            active_log_path_.find_last_of('/'))+'/';
    }
    else  dir_path="./";
  }
  
  //收集所有wal文件
  std::vector<std::pair<size_t,std::string>> path_vec;
  for(const auto& entry:fs::directory_iterator(dir_path))
  {
    if(!entry.is_regular_file())  continue;
    std::string filename=entry.path().filename().string();
    if(filename.substr(0,4)!="wal.")  continue;
    std::string seq_str=filename.substr(filename.find_last_of('.')+1);
    uint64_t seq=std::stoull(seq_str);
    path_vec.emplace_back(seq,entry.path().string());
  }

  //按照wal文件的seq给它们排序
  std::sort(path_vec.begin(),path_vec.end(),
      [](const std::pair<size_t,std::string>& a,
         const std::pair<size_t,std::string>& b)
      {
        return a.first<b.first;
      });
   
  std::vector<FileObj> del_vec;  //用来存储需要删除的wal
  
  //最新的文件肯定是不能删掉的,也就不需要去扫描它
  for(int idx=0;idx<path_vec.size()-1;idx++)
  {
    auto wal_path=path_vec[idx].second;
    auto wal_file=FileObj::open(wal_path,false);

    size_t offset_pos=0;
    bool unfinished=false;
    while(offset_pos+sizeof(uint16_t)<wal_file.size())
    {
      uint16_t record_len=wal_file.read_uint16(offset_pos);
      uint64_t tranc_id=wal_file.read_uint64(offset_pos+sizeof(uint16_t));
      if(tranc_id>checkpoint_tranc_id_)
      {
        unfinished=true;
        break;
      } 
      offset_pos+=record_len;
    }

    //所有记录的tranc_id都<=checkpoint_tranc_id_的文件就会被清理
    if(!unfinished)  del_vec.push_back(std::move(wal_file));
  }

  //删掉多余的WAL文件
  for(auto& del_file:del_vec)  del_file.del_file(); 
}




//在当前WAL文件的容量超过了阈值就会调用这个函数
//它会生成一个新的WAL文件,以后写记录就是写入这个文件了
//WAL的文件格式为: wal.<seq>   (新生成的WAL文件的seq是当前文件的seq值+1)
void WAL::reset_file() 
{
  std::string old_path=active_log_path_;
  uint64_t seq=std::stoull(old_path.substr(old_path.find_last_of('.')+1));
  active_log_path_=old_path.substr(0,old_path.find_last_of('.'))
      +'.'+std::to_string(seq+1); 
  log_file_=FileObj::create_and_write(active_log_path_,{});
}

} // namespace tiny_lsm
