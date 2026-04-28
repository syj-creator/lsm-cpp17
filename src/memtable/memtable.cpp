#include "../../include/memtable/memtable.h"
#include "../../include/config/config.h"
#include "../../include/consts.h"
#include "../../include/iterator/iterator.h"
#include "../../include/skiplist/skiplist.h"
#include "../../include/sst/sst.h"
#include "spdlog/spdlog.h"
#include <algorithm>
#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <sys/types.h>
#include <utility>
#include <vector>

namespace tiny_lsm {

class BlockCache;

// MemTable implementation using PIMPL idiom
MemTable::MemTable() 
:current_table(std::make_shared<SkipList>())
,frozen_bytes(0) 
{}


MemTable::~MemTable()=default;



//无锁版本的put,只涉及对当前跳表(活跃跳表)的put
void MemTable::put_(const std::string& key,const std::string& value,
                uint64_t tranc_id) 
{
  current_table->put(key,value,tranc_id);
}



//有锁版本的put,当发现活跃跳表的大小超过一定阈值(默认是4MB)就会将它插入到
//冻结链表头部,并为活跃跳表重新分配内存
void MemTable::put(const std::string& key,const std::string& value,
                uint64_t tranc_id) 
{  
  std::lock_guard<std::shared_mutex> lock1{cur_mtx};
  put_(key,value,tranc_id);
  if(current_table->get_size()>TomlConfig::getInstance().getLsmPerMemSizeLimit())
  {
    std::lock_guard<std::shared_mutex> lock2{frozen_mtx};
    frozen_cur_table_();
  }
}



//批量的put键值对,有锁保证线程安全
void MemTable::put_batch(
    const std::vector<std::pair<std::string,std::string>>& kvs,
    uint64_t tranc_id) 
{
  std::lock_guard<std::shared_mutex> lock1{cur_mtx};
  for(const auto& [key,val]:kvs)  put_(key,val,tranc_id);
  if(current_table->get_size()>TomlConfig::getInstance().getLsmPerMemSizeLimit())
  {
    std::lock_guard<std::shared_mutex> lock2{frozen_mtx};
    frozen_cur_table_();
  }
}




//从活跃跳表中查询key
SkipListIterator MemTable::cur_get_(const std::string& key,
      uint64_t tranc_id) 
{
  auto it=current_table->get(key,tranc_id);
  if(it.is_valid())  return it;
  return SkipListIterator{};
}




//从冻结跳表的链表中查找key
SkipListIterator MemTable::frozen_get_(const std::string& key,
      uint64_t tranc_id) 
{
  for(const auto& table:frozen_tables)
  {
    auto it=table->get(key,tranc_id);
    if(it.is_valid())  return it;
  }
  return SkipListIterator{};
}




//分两步,为了提高性能也分两阶段加锁
//从整体的memtable中查找key(当然包括活跃跳表和冻结链表)
SkipListIterator MemTable::get(const std::string& key,uint64_t tranc_id) 
{
  {
    std::shared_lock<std::shared_mutex> lock{cur_mtx};
    auto it=cur_get_(key,tranc_id);
    if(it.is_valid())  return it;
  }

  {
    std::shared_lock<std::shared_mutex> lock{frozen_mtx};
    auto it=frozen_get_(key,tranc_id);
    if(it.is_valid())  return it;
  }
  return SkipListIterator{};
}




//查询key的无锁版本
SkipListIterator MemTable::get_(const std::string& key,uint64_t tranc_id) 
{
  auto it=cur_get_(key,tranc_id);
  if(it.is_valid())  return it;
  it=frozen_get_(key,tranc_id);
  if(it.is_valid())  return it;
  return SkipListIterator{};
}





//批量get操作,先在current_table中找再在frozen_tables中一个个找
std::vector<
    std::pair<std::string,std::optional<std::pair<std::string,uint64_t>>>>
MemTable::get_batch(const std::vector<std::string>& keys,uint64_t tranc_id) 
{

  std::vector<
      std::pair<std::string,std::optional<std::pair<std::string,uint64_t>>>>
      results;
  results.reserve(keys.size());

  // 1. 先获取活跃表的锁
  std::shared_lock<std::shared_mutex> slock1(cur_mtx);
  for(size_t idx=0;idx<keys.size();idx++) 
  {
    auto key=keys[idx];
    auto cur_res=cur_get_(key, tranc_id);
    if(cur_res.is_valid()) 
    {
      // 值存在且不为空
      results.emplace_back(
          key,std::make_pair(cur_res.get_value(),cur_res.get_tranc_id()));
    } 
    else 
    {
      // 如果活跃表中未找到，先占位
      results.emplace_back(key,std::nullopt);
    }
  }

  // 2. 如果某些键在活跃表中未找到，还需要查找冻结表
  if(!std::any_of(results.begin(),results.end(), 
          [](const auto& result) 
          {
            return !result.second.has_value();
          })) 
  {
    //!最后,需要把value为空的键值对标记为nullopt
    for(auto &[key,value]:results) 
    {
      if(!value.has_value())  value = std::nullopt;
    }
    return results;
  }

  slock1.unlock();                                        // 释放活跃表的锁
  std::shared_lock<std::shared_mutex> slock2(frozen_mtx); // 获取冻结表的锁
  for(size_t idx=0;idx<keys.size();idx++) 
  {
    // 如果在活跃表中已经找到,则跳过
    if(results[idx].second.has_value())  continue;
    auto key=keys[idx];
    auto frozen_result=frozen_get_(key,tranc_id);
    if(frozen_result.is_valid()) 
    {
      // 值存在且不为空
      results[idx]=
          std::make_pair(key,std::make_pair(frozen_result.get_value(),
                                             frozen_result.get_tranc_id()));
    } 
    else 
    {
      results[idx]=std::make_pair(key,std::nullopt);
    }
  }
  return results;
}




void MemTable::remove_(const std::string &key,uint64_t tranc_id) 
{
  //无锁版本的remove

  current_table->put(key,"",tranc_id);
}



void MemTable::remove(const std::string &key,uint64_t tranc_id) 
{
  //有锁版本的remove
 
  std::lock_guard<std::shared_mutex> lock1{cur_mtx};
  remove_(key,tranc_id);
  if(current_table->get_size()>TomlConfig::getInstance().getLsmPerMemSizeLimit())
  {
    std::lock_guard<std::shared_mutex> lock2{frozen_mtx};
    frozen_cur_table_();
  }
}





//批量的删除key
void MemTable::remove_batch(const std::vector<std::string> &keys,
        uint64_t tranc_id) 
{
  //有锁版本的remove_batch

  std::lock_guard<std::shared_mutex> lock1{cur_mtx};
  for(const auto& key:keys)  remove_(key,tranc_id);
  if(current_table->get_size()>TomlConfig::getInstance().getLsmPerMemSizeLimit())
  {
    std::lock_guard<std::shared_mutex> lock2{frozen_mtx};
    frozen_cur_table_();
  }
}



void MemTable::clear() 
{
  std::unique_lock<std::shared_mutex> lock1(cur_mtx);
  std::unique_lock<std::shared_mutex> lock2(frozen_mtx);
  frozen_tables.clear();
  current_table->clear();
}





//将最老的memtable写入SST,并返回控制类
std::shared_ptr<SST>
MemTable::flush_last(SSTBuilder& builder,std::string& sst_path,
    size_t sst_id,std::vector<uint64_t>& flushed_tranc_ids,
    std::shared_ptr<BlockCache> block_cache) 
{
  // 由于flush后需要移除最老的memtable,因此需要加写锁
  std::lock_guard<std::shared_mutex> lock(frozen_mtx);

  uint64_t max_tranc_id=0;
  uint64_t min_tranc_id=UINT64_MAX;

  if(frozen_tables.empty()) 
  {
    // 如果当前表为空,直接返回nullptr
    if(current_table->get_size()==0)  return nullptr;

    // 将当前表加入到frozen_tables头部
    frozen_tables.push_front(current_table);
    frozen_bytes+=current_table->get_size();
    // 创建新的空表作为当前表
    current_table=std::make_shared<SkipList>();
  }

  //将最老的memtable写入SST,链表最后一个节点就是最久之前加入的
  std::shared_ptr<SkipList> table=frozen_tables.back();
  frozen_tables.pop_back();
  frozen_bytes-=table->get_size();

  //这一步其实就是遍历table最底层的所有节点把它们的key,val和tranc_id收集起来
  auto flush_data=table->flush();
  
  for(const auto& [k,v,t]:flush_data) 
  {
    //这个标记表示已经提交成功的事务id,flushed_tranc_ids用来收集它
    if(k==""&&v=="")  flushed_tranc_ids.push_back(t);
    
    max_tranc_id=std::max(t,max_tranc_id);
    min_tranc_id=std::min(t,min_tranc_id);
    
    //sst_builder的add方法就是将键值对写入block
    //如果发现超过阈值就编码写入data数组,并且在元数据数组中记录信息
    builder.add(k,v,t);     
  }

  //这一步会将sst_builder的数据序列化成sst文件并持久化
  //最后会返回一个sst对象(sst类是用来操控sst文件的类)
  auto sst=builder.build(sst_id,sst_path,block_cache);
  return sst;
}





//分为两步
// 1:把cur_table数据放到frozen_table的链表中(注意是头插法)
// 2:重新生成一个cur_table
void MemTable::frozen_cur_table_() 
{
  frozen_bytes+=current_table->get_size();
  frozen_tables.push_front(std::move(current_table));
  current_table=std::make_shared<SkipList>();
}



//实际上就是frozen_cur_table_的基础上加上两个锁
void MemTable::frozen_cur_table() 
{
  std::lock_guard<std::shared_mutex> lock1{cur_mtx};
  std::lock_guard<std::shared_mutex> lock2{frozen_mtx};
  frozen_cur_table_();
}


size_t MemTable::get_cur_size() 
{
  std::shared_lock<std::shared_mutex> slock(cur_mtx);
  return current_table->get_size();
}


size_t MemTable::get_frozen_size() 
{
  std::shared_lock<std::shared_mutex> slock(frozen_mtx);
  return frozen_bytes;
}


size_t MemTable::get_total_size() 
{
  std::shared_lock<std::shared_mutex> slock1(cur_mtx);
  std::shared_lock<std::shared_mutex> slock2(frozen_mtx);
  return get_frozen_size()+get_cur_size();
}




//计算memtable的起始迭代器
//其实这里可以看出来Memtable遍历自己元素的迭代器就是堆迭代器
//何为初始状态?就是把活跃跳表和冻结链表中的数据全部放到堆中(可以做部分过滤)
HeapIterator MemTable::begin(uint64_t tranc_id) 
{
  std::vector<SearchItem> item_vec;  
  {
    std::shared_lock<std::shared_mutex> lock{cur_mtx};
    for(auto it=current_table->begin();it!=current_table->end();++it)
    {
      item_vec.emplace_back(it.get_key(),it.get_value(),
                0,0,it.get_tranc_id());
    }
  }

  {
    std::shared_lock<std::shared_mutex> lock{frozen_mtx};
    int table_idx=1;
    for(const auto& table:frozen_tables)
    {
      for(auto it=table->begin();it!=table->end();++it)
      {
        item_vec.emplace_back(it.get_key(),it.get_value(),
                table_idx,0,it.get_tranc_id());
      }
      table_idx++;
    }
  }
  return HeapIterator{item_vec,tranc_id};
}



HeapIterator MemTable::end() 
{
  return HeapIterator{};
}




//MemTable的前缀迭代器
HeapIterator MemTable::iters_preffix(const std::string& preffix,
            uint64_t tranc_id) 
{
  std::vector<SearchItem> item_vec;
  {
    std::shared_lock<std::shared_mutex> lock{cur_mtx};
    for(auto it=current_table->begin_preffix(preffix);
          it!=current_table->end_preffix(preffix);++it)
    {
      if(tranc_id!=0&&it.get_tranc_id()>tranc_id)  continue;
      if(item_vec.size()&&it.get_key()==item_vec.back().key_)  continue;
      item_vec.emplace_back(it.get_key(),it.get_value(),
              0,0,it.get_tranc_id());
    }
  }

  {
    std::shared_lock<std::shared_mutex> lock{frozen_mtx};
    int table_idx=1;
    for(const auto& table:frozen_tables)
    {
      for(auto it=table->begin_preffix(preffix);
          it!=table->end_preffix(preffix);++it)
      {
        if(tranc_id!=0&&it.get_tranc_id()>tranc_id)  continue;
        if(item_vec.size()&&it.get_key()==item_vec.back().key_)  continue;
        item_vec.emplace_back(it.get_key(),it.get_value(),
              table_idx,0,it.get_tranc_id());
      }
      table_idx++;
    }
  }
  return HeapIterator{item_vec,tranc_id};
}



//MemTable的谓词查询迭代器起始范围
std::optional<std::pair<HeapIterator,HeapIterator>>
MemTable::iters_monotony_predicate(
    uint64_t tranc_id,std::function<int(const std::string&)> predicate) 
{
  std::vector<SearchItem> item_vec;
  {
    std::shared_lock<std::shared_mutex> lock{cur_mtx};
    auto result=current_table->iters_monotony_predicate(predicate);
    if(result.has_value())
    {
      const auto& [begin,end]=result.value();
      for(auto it=begin;it!=end;++it)
      {
        if(tranc_id!=0&&it.get_tranc_id()>tranc_id)  continue;
        if(item_vec.size()&&it.get_key()==item_vec.back().key_)  continue;
        item_vec.emplace_back(it.get_key(),it.get_value(),
              0,0,it.get_tranc_id());
      }
    }
  }

  {
    std::shared_lock<std::shared_mutex> lock{frozen_mtx};
    int table_idx=1;
    for(const auto& table:frozen_tables)
    {
      auto result=table->iters_monotony_predicate(predicate);
      if(result.has_value())
      {
        const auto& [begin,end]=result.value();
        for(auto it=begin;it!=end;++it)
        {
          if(tranc_id!=0&&it.get_tranc_id()>tranc_id)  continue;
          if(item_vec.size()&&it.get_key()==item_vec.back().key_)  continue;
          item_vec.emplace_back(it.get_key(),it.get_value(),
                    table_idx,0,it.get_tranc_id());
        }
      }
      table_idx++;
    }
  }
  return std::make_pair(HeapIterator{item_vec,tranc_id},HeapIterator{});
}
} // namespace tiny_lsm