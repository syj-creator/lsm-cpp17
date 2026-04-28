#include "../../include/block/block_iterator.h"
#include "../../include/block/block.h"
#include <cstdint>
#include <memory>
#include <stdexcept>

class Block;


namespace tiny_lsm {

//这个构造函数更多是为了复制状态
BlockIterator::BlockIterator(std::shared_ptr<Block> b,size_t index,
        uint64_t tranc_id)
:block(b),current_index(index),tranc_id_(tranc_id)
,cached_value(std::nullopt) 
{
  skip_by_tranc_id();
}



//最重要的构造函数,根据给定的key和Block对象找到对应Block对象中的Entry下标
BlockIterator::BlockIterator(std::shared_ptr<Block> b,
        const std::string& key,uint64_t tranc_id)
:block(b),tranc_id_(tranc_id),cached_value(std::nullopt) 
{
  //创建迭代器时直接移动到指定的key位置
  auto idx=block->get_idx_binary(key,tranc_id);
  if(idx.has_value())  current_index=idx.value();
  else  current_index=block->size();
}



BlockIterator::pointer BlockIterator::operator->() const 
{
  update_current();
  return &(*cached_value);
}



//对于任意一种迭代器,++运算符都反映了移动遍历的能力
//这里的作用肯定是将block的Entry下标current_index+1
BlockIterator& BlockIterator::operator++() 
{
  //迭代器无效的情况,啥都不用做
  if(!block||current_index>=block->size())  return *this;
  
  //真正往后移动的逻辑
  std::string old_key=block->get_key_at(block->get_offset_at(current_index));
  current_index++;
  while(current_index<block->size())
  {
    std::string cur_key=
          block->get_key_at(block->get_offset_at(current_index));

    //相同的key必然是由不同的事务创建的,需要跳过
    if(cur_key!=old_key)  break;
    current_index++;
  }
  
  //对于不同的key,如果是不可见事务的键值对那也要跳过
  skip_by_tranc_id();   
  return *this;
}



//==运算符基本都是用来跟end迭代器比较
bool BlockIterator::operator==(const BlockIterator& other)const 
{  
  if(!block&&!other.block)  return true;
  if(!block||!other.block)  return false;
  return block==other.block&&current_index==other.current_index;
}




bool BlockIterator::operator!=(const BlockIterator& other)const 
{  
  return !(*this==other);
}




BlockIterator::value_type BlockIterator::operator*()const 
{
  if(!block||current_index>=block->size())
  {
    throw std::out_of_range("Iterator out of range");
  }
  update_current(); 
  return cached_value.value();
}




bool BlockIterator::is_end() 
{ 
  return current_index==block->size(); 
}



void BlockIterator::update_current()const 
{
  //更新当前指针
  //该函数是可选的实现,可以采用自己的其他方案实现->,而不是使用
  //cached_value来缓存当前指针

  if(!cached_value.has_value()&&current_index<block->size())
  {
    size_t offset=block->get_offset_at(current_index);
    cached_value=std::make_pair(block->get_key_at(offset),
            block->get_value_at(offset));
  }
}




void BlockIterator::skip_by_tranc_id() 
{
  //跳过事务ID
  //没有开启事务的情况,除了清空失效的缓存啥也不用做
  if(tranc_id_==0)
  {
    cached_value=std::nullopt;
    return;
  }

  //开启事务的情况
  while(current_index<block->size())
  {
    uint64_t cur_tranc_id=
        block->get_tranc_id_at(block->get_offset_at(current_index));
    if(cur_tranc_id<=tranc_id_)  break;
    current_index++;
  }
  cached_value=std::nullopt;
}
} // namespace tiny_lsm

