#pragma once

#include "sst.h"
#include "sst_iterator.h"
#include <memory>
#include <vector>

namespace tiny_lsm {


//ConcactIterator表达的是sst层内部的迭代器
//它遍历的时候不仅要考虑sst内部如何走(sstIterator已经完成了这个工作)
//还可能需要从一个sst走向同一层中的下一个sst
class ConcactIterator
:public BaseIterator 
{
private:
  SstIterator cur_iter;
  size_t cur_idx; // 不是真实的sst_id,而是在需要连接的sst数组中的索引
  std::vector<std::shared_ptr<SST>> ssts;    //表示当前层的sst数组 
  uint64_t max_tranc_id_;

public:
  ConcactIterator(std::vector<std::shared_ptr<SST>> ssts,uint64_t tranc_id);

  std::string key();
  std::string value();

  virtual BaseIterator& operator++()override;
  virtual bool operator==(const BaseIterator& other)const override;
  virtual bool operator!=(const BaseIterator& other)const override;
  virtual value_type operator*()const override;
  virtual IteratorType get_type()const override;
  virtual uint64_t get_tranc_id()const override;
  virtual bool is_end()const override;
  virtual bool is_valid()const override;

  pointer operator->()const;
};
} // namespace tiny_lsm
