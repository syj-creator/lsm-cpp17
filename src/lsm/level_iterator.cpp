#include "../../include/lsm/level_iterator.h"
#include "../../include/lsm/engine.h"
#include "../../include/sst/concact_iterator.h"
#include "../../include/sst/sst.h"
#include <memory>
#include <shared_mutex>
#include <string>


// TODO: 需要进行单元测试
namespace tiny_lsm {

//主要是初始化iter_vec数组
//然后再找到当前最小的key,并用cur_idx_说明全局迭代器中具体哪一个
//迭代器指向的key最小(因为全局迭代器移动的时候确实是每次指向下一个最小key)
Level_Iterator::Level_Iterator(std::shared_ptr<LSMEngine> engine,
      uint64_t max_tranc_id)
:engine_(engine),max_tranc_id_(max_tranc_id)
,rlock_(engine_->ssts_mtx) 
{  
  //1.先存入memtable的迭代器,类型为HeapIterator
  auto mem_iter=engine_->memtable.begin(max_tranc_id_);
  auto mem_iter_ptr=std::make_shared<HeapIterator>();
  *mem_iter_ptr=mem_iter;
  iter_vec.push_back(std::move(mem_iter_ptr));

  //2.再存入第0层sst文件的迭代器,类型同样为HeapIterator
  std::vector<SearchItem> item_vec;
  
  //遍历第0层的所有sst
  for(size_t sst_id:engine_->level_sst_ids[0])
  {
    auto sst=engine_->ssts[sst_id]; 

    //遍历这一个sst文件的所有kv
    for(auto sst_iter=sst->begin(max_tranc_id_);
      !sst_iter.is_end()&&sst_iter!=sst->end();++sst_iter)
    {
      //开启事务的话比当前事务id更大的记录是不可见的
      if(max_tranc_id_!=0&&sst_iter.get_tranc_id()>max_tranc_id_)
      {
        continue;
      }

      item_vec.emplace_back(sst_iter.key(),sst_iter.value(),
          -sst_id,0,sst_iter.get_tranc_id());
    }
  }
  auto l0_iter_ptr
      =std::make_shared<HeapIterator>(item_vec,max_tranc_id_);
  iter_vec.push_back(std::move(l0_iter_ptr));

  //3.再存入第1-n层的sst迭代器(类型为ContactIterator)
  for(const auto& [level,sst_id_que]:engine_->level_sst_ids)
  {
    if(level==0)  continue;

    //将这一层的sst全部保存起来,用来构造ContactIterator
    std::vector<std::shared_ptr<SST>> ssts;
    for(size_t sst_id:sst_id_que)
    {
      ssts.push_back(engine_->ssts[sst_id]);
    }
    auto lx_iter_ptr
        =std::make_shared<ConcactIterator>(ssts,max_tranc_id_);
    iter_vec.push_back(std::move(lx_iter_ptr));
  }
  
  //到此为止iter_vec数组已经初始化成功
  //接下来需要定位最小的key并更新cur_idx_
  while(!is_end())
  {
    auto [min_idx,min_key]=get_min_key_idx();
    cur_idx_=min_idx;
    update_current();
    auto& [key,val]=*cached_value;
    
    //如果发现这个key已经删除了
    //就跳过和这个key相同的元素并继续往后走
    if(val.empty())  
    {
      skip_key(key);
      continue;
    }
    else  break;
  }
}



//获取当前全局迭代器中的最小key
//其实就是多层sst迭代器和memtable迭代器中找最小key,不用想太复杂
std::pair<size_t,std::string> Level_Iterator::get_min_key_idx()const 
{
  //获取当前key最小的迭代器在iter_vec中的索引和具体的key
 
  size_t min_idx=0;
  std::string min_key="";
  
  for(size_t idx=0;idx<iter_vec.size();++idx)
  {
    const auto& iter=iter_vec[idx];
    if(!iter->is_valid())  continue;

    const auto& [key,val]=**iter; 

    //idx=0也就是第一次初始化
    if(min_key.empty())  
    {
      min_key=key;
      continue;
    }
    if(key<min_key)  min_key=key,min_idx=idx;
    else if(key==min_key&&max_tranc_id_!=0)
    {
      if((*iter_vec[idx]).get_tranc_id()>
          (*iter_vec[min_idx]).get_tranc_id())
      {
        min_idx=idx;
      }
    }
  }
  return std::make_pair(min_idx,min_key);
}



void Level_Iterator::skip_key(const std::string& key) 
{
  //跳过key相同的部分(即被当前激活的迭代器覆盖的写入记录)

  for(const auto& iter:iter_vec)
  {
    while((*iter).is_valid())
    {
      const auto& [cur_key,val]=**iter;
      if(cur_key==key)  ++(*iter);
      else  break;
    }
  }
}



void Level_Iterator::update_current()const 
{
  //更新当前值cached_value,实现->时也许会用到 cached_value

  const auto& iter=iter_vec[cur_idx_];
  if(!(*iter).is_valid())  
  {
    throw std::runtime_error("Level_Iterator is invalid");
  }
  const auto& [key,val]=**iter;
  cached_value=std::make_optional<value_type>(key,val);
}



//之前说过了,全局迭代器移动的时候确实是每次指向下一个最小key
BaseIterator& Level_Iterator::operator++() 
{
  skip_key(cached_value->first);
  //重新选择最小key,并更新cur_idx
  while(!is_end())
  {
    const auto& [min_idx,min_key]=get_min_key_idx();
    cur_idx_=min_idx;
    update_current();
    auto& [key,val]=*cached_value;
    if(val.empty())
    {
      skip_key(key);
      continue;
    }
    else  break;
  }
  return *this;
}



//两个全局迭代器真正比较是否相等,肯定还是比较key和val
bool Level_Iterator::operator==(const BaseIterator& other)const 
{
  if(other.get_type()!=IteratorType::LevelIterator)  return false;
  const auto& rhs=dynamic_cast<const Level_Iterator&>(other);
  if(!is_valid()&&!rhs.is_valid())  return true;
  if(!is_valid()||!rhs.is_valid())  return false;
  return (*cached_value).first==(*cached_value).first
      &&(*cached_value).second==(*cached_value).second;
}




bool Level_Iterator::operator!=(const BaseIterator& other)const 
{
  return !(*this==other);
}




BaseIterator::value_type Level_Iterator::operator*()const 
{
  if(!cached_value.has_value())
  {
    throw std::runtime_error("Level_Iterator is invalid");
  }
  return *cached_value;
}


BaseIterator::pointer Level_Iterator::operator->()const 
{
  update_current();
  return &(*cached_value);
}



IteratorType Level_Iterator::get_type()const 
{
  return IteratorType::LevelIterator;
}



uint64_t Level_Iterator::get_tranc_id()const 
{ 
  return max_tranc_id_; 
}


//但凡有一层迭代器可以再往后走,全局迭代器就不算结束
bool Level_Iterator::is_end()const 
{
  for(auto& iter:iter_vec) 
  {
    if((*iter).is_valid())  return false;
  }
  return true;
}


//对于全局迭代器来说没有指到最后就是合法
bool Level_Iterator::is_valid()const 
{ 
  return !is_end(); 
}
} // namespace tiny_lsm
