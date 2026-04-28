#include "../../include/sst/sst_iterator.h"
#include "../../include/sst/sst.h"
#include <cstddef>
#include <optional>
#include <stdexcept>


namespace tiny_lsm {


// predicate返回值:
// ==0:满足谓词
// >0:不满足谓词,需要向右移动
// <0:不满足谓词,需要向左移动
std::optional<std::pair<SstIterator,SstIterator>> sst_iters_monotony_predicate(
    std::shared_ptr<SST> sst,uint64_t tranc_id,
    std::function<int(const std::string&)> predicate) 
{  
  std::optional<SstIterator> begin_iter;
  std::optional<SstIterator> end_iter;

  //这里begin_iter和end_iter可能跨block,因此不用二分法定位block了
  for(int block_idx=0;block_idx<sst->num_blocks();block_idx++)
  {
    //可能涉及缓存池优化
    auto block=sst->read_block(block_idx);    
    auto& meta=sst->meta_entries[block_idx];  
    if(predicate(meta.first_key)<0)  break;
    if(predicate(meta.last_key)>0)  continue;
    
    //找出这个block中满足谓词的区间
    auto range=block->get_monotony_predicate_iters(tranc_id,predicate);
    if(!range.has_value())  continue;

    auto [block_begin,block_end]=range.value();
    //只有第一次走到这里才会更新begin_iter
    if(!begin_iter.has_value())
    {
      auto temp=SstIterator{sst,tranc_id};
      temp.set_block_idx(block_idx);
      temp.set_block_it(block_begin);
      begin_iter=temp;
    }

    //end_iter每次都需要更新下
    auto temp=SstIterator{sst,tranc_id};
    temp.set_block_idx(block_idx);
    temp.set_block_it(block_end);
    end_iter=temp; 
  }
  if(!begin_iter.has_value()||!end_iter.has_value())  return std::nullopt;  
  return std::make_pair(begin_iter.value(),end_iter.value());
}










SstIterator::SstIterator(std::shared_ptr<SST> sst,uint64_t tranc_id)
:m_sst(sst),m_block_idx(0),m_block_it(nullptr),max_tranc_id_(tranc_id) 
{
  if(m_sst)  seek_first();
}



SstIterator::SstIterator(std::shared_ptr<SST> sst,
      const std::string& key,uint64_t tranc_id)
:m_sst(sst),m_block_idx(0),m_block_it(nullptr),max_tranc_id_(tranc_id) 
{
  if(m_sst)  seek(key);
}



void SstIterator::set_block_idx(size_t idx) 
{ 
  m_block_idx=idx; 
}



void SstIterator::set_block_it(std::shared_ptr<BlockIterator> it) 
{
  m_block_it=it;
}



//将迭代器定位到第一个key
void SstIterator::seek_first() 
{
  if(!m_sst||m_sst->num_blocks()==0)  
  {
    m_block_it=nullptr;
    return;
  }
  m_block_idx=0;

  //可能涉及缓存池的优化
  auto block=m_sst->read_block(m_block_idx);     
  m_block_it=std::make_shared<BlockIterator>(std::move(block),0,max_tranc_id_);
}



//将迭代器定位到指定key的位置,最重要的一个函数,用于外部调用get(key)使用
void SstIterator::seek(const std::string& key) 
{
  if(!m_sst||m_sst->num_blocks()==0)
  {
    m_block_it=nullptr;
    return;
  }

  //这里是布隆过滤器起作用,以及二分查找
  m_block_idx=m_sst->find_block_idx(key);
  if(m_block_idx==-1)  
  {
    m_block_idx=m_sst->num_blocks();
    m_block_it=nullptr;
    return;
  }

  //这里是缓存池起作用
  auto block=m_sst->read_block(m_block_idx);
  if(!block)  
  {
    m_block_it=nullptr;
    return;
  }
  m_block_it=std::make_shared<BlockIterator>(std::move(block),key,max_tranc_id_);
  if(m_block_it->is_end())
  {
    m_block_idx=m_sst->num_blocks();
    m_block_it=nullptr;
  }
}



std::string SstIterator::key() 
{
  if(!m_block_it) 
  {
    throw std::runtime_error("Iterator is invalid");
  }
  return (*m_block_it)->first;
}


std::string SstIterator::value() 
{
  if(!m_block_it) 
  {
    throw std::runtime_error("Iterator is invalid");
  }
  return (*m_block_it)->second;
}




BaseIterator& SstIterator::operator++() 
{
  if(!m_block_it)  return *this;
  
  //尝试在块的内部从当前key移动到下一个key
  ++(*m_block_it);
  
  //已经是当前块的最后一个key了,那么就需要移动到下一个块的第一个key
  if(m_block_it->is_end())
  {
    //如果是m_sst的最后一个块说明迭代器已经在最后了,没法再往后
    if(++m_block_idx==m_sst->num_blocks())  m_block_it=nullptr;
    else
    {
      auto block=m_sst->read_block(m_block_idx);
      m_block_it=std::make_shared<BlockIterator>(
            std::move(block),0,max_tranc_id_);
    }
  }
  return *this;
}



bool SstIterator::operator==(const BaseIterator& other)const 
{
  if(other.get_type()!=IteratorType::SstIterator)  return false;
  const auto& rhs=dynamic_cast<const SstIterator&>(other);
  if(m_sst!=rhs.m_sst||m_block_idx!=rhs.m_block_idx)  return false;
  if(!m_block_it&&!rhs.m_block_it)  return true;
  if(!m_block_it||!rhs.m_block_it)  return false;
  return *m_block_it==*rhs.m_block_it;
}



bool SstIterator::operator!=(const BaseIterator& other)const 
{
  return !(*this==other);
}





SstIterator::value_type SstIterator::operator*()const 
{
  if(!m_block_it) 
  {
    throw std::runtime_error("Iterator is invalid");
  }
  return **m_block_it;
}



IteratorType SstIterator::get_type()const 
{ 
  return IteratorType::SstIterator; 
}




uint64_t SstIterator::get_tranc_id()const 
{ 
  return max_tranc_id_; 
}




bool SstIterator::is_end()const 
{ 
  return !m_block_it; 
}




bool SstIterator::is_valid()const 
{
  return m_block_it&&!m_block_it->is_end()&&
        m_block_idx<m_sst->num_blocks();
}



SstIterator::pointer SstIterator::operator->()const 
{
  update_current();
  return &(*cached_value);
}



void SstIterator::update_current()const 
{
  if(!cached_value&&m_block_it&&!m_block_it->is_end()) 
  {
    cached_value=*(*m_block_it);
  }
}



//接收的是各个sst对象的begin迭代器
//最后把sst对象的数据全部放入堆迭代器的堆里
//最终返回堆迭代器的begin和end位置
std::pair<HeapIterator,HeapIterator>
SstIterator::merge_sst_iterator(std::vector<SstIterator> iter_vec,
            uint64_t tranc_id) 
{
  if(iter_vec.empty()) 
  {
    return std::make_pair(HeapIterator{},HeapIterator{});
  }

  //这里千万不能直接跳过已经删除的key!
  //否则会在更深层的sst层查找到已经删除掉的key(实际上应该在浅层被删除了)
  HeapIterator it_begin{false};
  
  for(auto& iter:iter_vec) 
  {
    while(iter.is_valid()&&!iter.is_end()) 
    {
      //此处的level是没有作用的,因为sst都在第0层
      //而在第0层可以利用sst_id去区分新旧,sst_id越大就应该越接近堆顶
      //由于是小根堆,这里使用取反的技巧

      it_begin.items.emplace(iter.key(),iter.value(),
          -iter.m_sst->get_sst_id(),0,tranc_id); 
      ++iter;
    }
  }
  return std::make_pair(it_begin,HeapIterator{});
}
} // namespace tiny_lsm
