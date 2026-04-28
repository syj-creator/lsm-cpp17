#pragma once
#include "../iterator/iterator.h"
#include <memory>
#include <optional>
#include <shared_mutex>

namespace tiny_lsm {
class LSMEngine;

//这是全局迭代器,也就是LsmEngine遍历要用的迭代器
//整个lsm涉及memtable和sst
//所以它包含了memtable迭代器和sst层内迭代器,全部用数组存起来
//其中memtable和第0层sst用的HeapIterator,第1-n层sst用ConcactIterator
class Level_Iterator 
:public BaseIterator 
{
public:
  Level_Iterator()=default;
  Level_Iterator(std::shared_ptr<LSMEngine> engine_,uint64_t max_tranc_id);

  virtual BaseIterator& operator++() override;
  virtual bool operator==(const BaseIterator& other)const override;
  virtual bool operator!=(const BaseIterator& other)const override;
  virtual value_type operator*()const override;
  virtual IteratorType get_type()const override;
  virtual uint64_t get_tranc_id()const override;
  virtual bool is_end()const override;
  virtual bool is_valid()const override;

  BaseIterator::pointer operator->()const;

private:
  void update_current()const;
  std::pair<size_t,std::string> get_min_key_idx()const;
  void skip_key(const std::string& key);

private:
  std::shared_ptr<LSMEngine> engine_;
  
  //迭代器数组,保存了memtable迭代器以及各层sst的迭代器
  std::vector<std::shared_ptr<BaseIterator>> iter_vec;
  
  size_t cur_idx_;     //当前指向最小key的迭代器在数组中的下标
  uint64_t max_tranc_id_;
  mutable std::optional<value_type> cached_value; // 缓存当前值
  std::shared_lock<std::shared_mutex> rlock_;
};
} // namespace tiny_lsm
