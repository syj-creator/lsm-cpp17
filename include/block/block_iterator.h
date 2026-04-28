#pragma once

#include "../iterator/iterator.h"
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace tiny_lsm {
class Block;


//对于blockIterator来说其实它最关心的也只是某一个key
//因此它最重要的两个数据成员是所指向的block以及key在block中
//哪一个索引的Entry中(就是block中offsets数组的索引)
//block和current_index能唯一确定key的位置
class BlockIterator 
{
public:
  // 标准迭代器类型定义
  using iterator_category=std::forward_iterator_tag;
  using value_type=std::pair<std::string, std::string>;
  using difference_type=std::ptrdiff_t;
  using pointer=const value_type*;
  using reference=const value_type&;

  // 构造函数
  BlockIterator(std::shared_ptr<Block> b,size_t index,uint64_t tranc_id);
  BlockIterator(std::shared_ptr<Block> b,const std::string& key,
                uint64_t tranc_id);

  //end iterator,默认的构造函数
  BlockIterator()
  :block(nullptr),current_index(0),tranc_id_(0)
  {} 

  // 迭代器操作
  pointer operator->()const;
  BlockIterator& operator++();
  BlockIterator operator++(int)=delete;
  bool operator==(const BlockIterator& other)const;
  bool operator!=(const BlockIterator& other)const;
  value_type operator*()const;
  bool is_end();

private:
  void update_current()const;
  // 跳过当前不可见事务的id (如果开启了事务功能)
  void skip_by_tranc_id();

private:
  std::shared_ptr<Block> block;                   // 指向所属的Block
  size_t current_index;                           // 当前位置的索引
  uint64_t tranc_id_;                             // 当前事务id
  mutable std::optional<value_type> cached_value; // 缓存当前值
};
} // namespace tiny_lsm
