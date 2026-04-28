#include "../../include/block/block_cache.h"
#include "../../include/block/block.h"
#include <chrono>
#include <list>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace tiny_lsm 
{
BlockCache::BlockCache(size_t capacity,size_t k)
:capacity_(capacity),k_(k) 
{}


BlockCache::~BlockCache()=default;



//从缓存池中根据(ssd_id,block_id)取出一个block
std::shared_ptr<Block> BlockCache::get(int sst_id,int block_id) 
{
  std::lock_guard<std::mutex> lock{mutex_};
  ++total_requests_;
  auto key=std::make_pair(sst_id,block_id);
  auto it=cache_map_.find(key);
  if(it==cache_map_.end())  return nullptr;
  ++hit_requests_;
  update_access_count(it->second);
  return it->second->cache_block;
}




//把block放入缓冲池(插入一个Block)
void BlockCache::put(int sst_id,int block_id,std::shared_ptr<Block> block) 
{
  std::lock_guard<std::mutex> lock{mutex_};
  auto key=std::make_pair(sst_id,block_id);
  auto it=cache_map_.find(key);
  
  //如果发现节点存在,就当这个节点访问次数+1(但不会增加访问总次数和命中次数)
  if(it!=cache_map_.end())  update_access_count(it->second);
  else
  {
    if(cache_map_.size()>=capacity_)
    {
      //cache_list_less_k不空就删除它最后一个节点
      //否则删除cache_list_greater_k的最后一个节点
      if(cache_list_less_k.size())
      {
        auto item=cache_list_less_k.back();
        cache_list_less_k.pop_back();
        cache_map_.erase(std::make_pair(item.sst_id,item.block_id));
      }
      else
      {
        auto item=cache_list_greater_k.back();
        cache_list_greater_k.pop_back();
        cache_map_.erase(std::make_pair(item.sst_id,item.block_id));
      }
    } 
    CacheItem item{sst_id,block_id,block,1};
    cache_list_less_k.push_front(item);
    cache_map_.emplace(key,cache_list_less_k.begin());
  }
}




//单纯计算整个缓存池的命中率,其他成员函数不会调用到它
double BlockCache::hit_rate()const 
{
  std::lock_guard<std::mutex> lock(mutex_);
  return total_requests_==0?0.0:
          static_cast<double>(hit_requests_)/total_requests_;
}




//更新统计信息.作为put和get用到的实现部分私有函数,不需要加锁
//整个过程只涉及节点在链表中的跳转,并不会涉及真正的销毁节点释放内存
void BlockCache::update_access_count(std::list<CacheItem>::iterator it) 
{
  ++(it->access_count);

  //依然在链表cache_list_less_k内部,这里把它移到链表头部
  if(it->access_count<k_)
  {
    cache_list_less_k.splice(cache_list_less_k.begin(),
            cache_list_less_k,it);
  }
  
  //把它从链表cache_list_less_k内部转移到链表cache_list_greater_k头部
  else if(it->access_count==k_)
  {
    auto item=*it;
    cache_list_less_k.erase(it);
    cache_list_greater_k.push_front(item);
    cache_map_[std::make_pair(item.sst_id,item.block_id)]=
              cache_list_greater_k.begin();
  }

  //依然在链表cache_list_greater_k内部,这里把它移到链表头部
  else
  {
    cache_list_greater_k.splice(cache_list_greater_k.begin(),
            cache_list_greater_k,it);
  }
}
} // namespace tiny_lsm