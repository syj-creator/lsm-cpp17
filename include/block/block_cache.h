#pragma once

#include "block.h"
#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <sys/types.h>
#include <unordered_map>
#include <utility>
#include <vector>

namespace tiny_lsm {

// 自定义哈希函数,因为c++中并没有给std::pair定义默认的哈希函数
struct pair_hash 
{
  template<typename T1,typename T2>
  std::size_t operator()(const std::pair<T1,T2>& p)const 
  {
    auto hash1=std::hash<T1>{}(p.first);
    auto hash2=std::hash<T2>{}(p.second);
    return hash1^hash2;
  }
};

// 自定义相等比较函数,同样是针对std::pair的
struct pair_equal 
{
  template<class T1,class T2>
  bool operator()(const std::pair<T1,T2>& lhs,
        const std::pair<T1,T2>& rhs)const 
  {
    return lhs.first==rhs.first&&lhs.second==rhs.second;
  }
};



//定义缓存项,其实就是LRU链表中的节点
//其中最重要的数据成员当然是sst_id(sst文件号)和block_id(sst内部的block号)

struct CacheItem 
{
  int sst_id;
  int block_id;
  std::shared_ptr<Block> cache_block;
  uint64_t access_count; // 访问次数
};



// 定义缓存池,采用lru-k算法作为淘汰策略
class BlockCache 
{
public:
  BlockCache(size_t capacity,size_t k);
  ~BlockCache();

  // 获取缓存项
  std::shared_ptr<Block> get(int sst_id,int block_id);

  // 插入缓存项
  void put(int sst_id,int block_id,std::shared_ptr<Block> data);

  // 获取缓存命中率
  double hit_rate()const;

private:
  // 更新缓存项的访问时间
  void update_access_count(std::list<CacheItem>::iterator it);

private:
  //缓存容量规定的总容量,一旦节点个数超过这个值就要开始淘汰了
  size_t capacity_;    
  size_t k_;                 //LRU-K中的K值       
  mutable std::mutex mutex_; //互斥锁保护缓存池

  //当前访问次数>=k的节点放在这个链表中
  //如果cache_list_less_k中为空则淘汰这里的最后一个节点
  std::list<CacheItem> cache_list_greater_k;   
  
  //当前访问次数<k的节点放在这个链表中,优先淘汰这里的最后一个节点
  std::list<CacheItem> cache_list_less_k;

  // 哈希表索引缓存项,哈希表的大小真正代表了当前缓存池中节点总量
  std::unordered_map<std::pair<int,int>,
      std::list<CacheItem>::iterator,pair_hash,pair_equal> cache_map_;

  // 记录请求数和命中数
  mutable size_t total_requests_=0;
  mutable size_t hit_requests_=0;
};
} // namespace tiny_lsm