#include "../../include/sst/concact_iterator.h"


namespace tiny_lsm {

ConcactIterator::ConcactIterator(
    std::vector<std::shared_ptr<SST>> ssts_,uint64_t tranc_id)
:ssts(ssts_),cur_iter(nullptr,tranc_id),cur_idx(0)
,max_tranc_id_(tranc_id) 
{
  if(ssts.size())  cur_iter=ssts[0]->begin(max_tranc_id_);
}


//正常来说就是sst迭代器的移动(在sst内部)
//如果超出了这个sst的范围,就要让sst迭代器走到下一个sst的开始
BaseIterator& ConcactIterator::operator++() 
{  
  ++cur_iter;
  if(cur_iter.is_end()||!cur_iter.is_valid())
  {
    if(++cur_idx==ssts.size())  
    {
      cur_iter=SstIterator{nullptr,max_tranc_id_};
      return *this;
    }
    cur_iter=ssts[cur_idx]->begin(max_tranc_id_);
  }
  return *this;
}



bool ConcactIterator::operator==(const BaseIterator& other)const 
{
  if(other.get_type()!=IteratorType::ConcactIterator)  return false;
  const auto& rhs=dynamic_cast<const ConcactIterator&>(other);
  return cur_iter==rhs.cur_iter;
}



bool ConcactIterator::operator!=(const BaseIterator& other)const 
{
  return !(*this==other);
}



ConcactIterator::value_type ConcactIterator::operator*()const
{
  return *cur_iter;
}



ConcactIterator::pointer ConcactIterator::operator->()const 
{
  return cur_iter.operator->();
}



IteratorType ConcactIterator::get_type()const
{
  return IteratorType::ConcactIterator;
}


uint64_t ConcactIterator::get_tranc_id()const 
{ 
  return max_tranc_id_; 
}


bool ConcactIterator::is_end()const 
{
  return cur_iter.is_end()||!cur_iter.is_valid();
}


bool ConcactIterator::is_valid()const 
{
  return !cur_iter.is_end()&&cur_iter.is_valid();
}



std::string ConcactIterator::key() 
{ 
  return cur_iter.key(); 
}



std::string ConcactIterator::value() 
{ 
  return cur_iter.value(); 
}
} // namespace tiny_lsm
