#include "../../include/iterator/iterator.h"
#include <tuple>
#include <vector>



namespace tiny_lsm {

// *************************** SearchItem ***************************
bool operator<(const SearchItem& a,const SearchItem& b) 
{
  // TODO: Lab2.2 实现比较规则
  
  if(a.key_!=b.key_)  return a.key_<b.key_;
  if(a.tranc_id_>b.tranc_id_)  return true;
  if(a.level_<b.level_)  return true;
  return a.idx_<b.idx_;
}


bool operator>(const SearchItem& a,const SearchItem& b) 
{
  // TODO: Lab2.2 实现比较规则

  if(a.key_!=b.key_)  return a.key_>b.key_;
  if(a.tranc_id_<b.tranc_id_)  return true;
  if(a.level_<b.level_)  return true;
  return a.idx_>b.idx_;
}


bool operator==(const SearchItem& a,const SearchItem& b) 
{
  // TODO: Lab2.2 实现比较规则
  
  return a.key_==b.key_&&a.idx_==b.idx_;
}



// *************************** HeapIterator ***************************
HeapIterator::HeapIterator(bool skip_delete)
:skip_delete_(skip_delete)
{}



HeapIterator::HeapIterator(std::vector<SearchItem> item_vec,
    uint64_t max_tranc_id,bool skip_delete)
:max_tranc_id_(max_tranc_id),skip_delete_(skip_delete)
{
  // TODO: Lab2.2 实现 HeapIterator 构造函数

  //首先当然要把数组元素全部放入堆里
  //然后过滤掉已经删除的元素以及不可见的事务
  for(const auto& item:item_vec)  items.push(item);

  //如果当前堆为空那就根本不会进这个循环了
  while(!top_value_legal())
  {
    if(!skip_delete_)  continue;
    auto del_key=items.top().key_;
    while(items.size()&&items.top().key_==del_key)  items.pop();
    skip_by_tranc_id();    //这个函数也会判断堆是否为空,不用担心越界访问
  }
}


HeapIterator::pointer HeapIterator::operator->() const 
{
  // TODO: Lab2.2 实现 -> 重载

  update_current();
  return current.get();
}


HeapIterator::value_type HeapIterator::operator*() const 
{
  // TODO: Lab2.2 实现 * 重载
  
  return std::make_pair(items.top().key_,items.top().value_);  
}



BaseIterator& HeapIterator::operator++() 
{
  // TODO: Lab2.2 实现 ++ 重载

  if(items.empty())  return *this;
  auto old_key=items.top().key_;
  while(items.size()&&items.top().key_==old_key)  items.pop();
  while(!top_value_legal())
  {
    if(!skip_delete_)  continue;
    auto del_key=items.top().key_;
    while(items.size()&&items.top().key_==del_key)  items.pop();
    skip_by_tranc_id();
  }
  return *this;
}




bool HeapIterator::operator==(const BaseIterator& other) const 
{
  // TODO: Lab2.2 实现 == 重载

  if(other.get_type()!=IteratorType::HeapIterator)  return false;
  const auto& rhs=dynamic_cast<const HeapIterator&>(other);
  if(items.empty()&&rhs.items.empty())  return true;
  if(items.empty()||rhs.items.empty())  return false;
  return items.top().key_==rhs.items.top().key_
          &&items.top().value_==rhs.items.top().value_;
}




bool HeapIterator::operator!=(const BaseIterator& other) const 
{
  // TODO: Lab2.2 实现 != 重载

  return !(*this==other);
}



//堆顶有元素且元素的value为空就是顶部不合法
bool HeapIterator::top_value_legal()const 
{
  // TODO: Lab2.2 判断顶部元素是否合法
  // ? 被删除的值是不合法
  // ? 不允许访问的事务创建或更改的键值对不合法(暂时忽略)

  if(items.empty())  return true;

  //没开启事务 或者 开启了事务并且可见
  //skip_delete为真的时候,堆顶元素的value不空就是合法
  if(max_tranc_id_==0||items.top().tranc_id_<=max_tranc_id_)
  {
    if(skip_delete_)  return items.top().value_.size();
    return true;
  }

  //事务不可见直接返回false
  return false;
}




void HeapIterator::skip_by_tranc_id() 
{
  // TODO: Lab2.2 后续的Lab实现

  //没有开启事务
  if(max_tranc_id_==0)  return;

  //过滤掉不可见事务
  while(items.size()&&items.top().tranc_id_>max_tranc_id_)
  {
    items.pop();
  }
}


//HeapIterator的is_end函数和is_valid互为反义词
//只要堆里还有元素就可以继续往后走,就没有失效
bool HeapIterator::is_end()const 
{ 
  return items.empty(); 
}


bool HeapIterator::is_valid()const 
{ 
  return !items.empty(); 
}



void HeapIterator::update_current()const 
{
  // current 缓存了当前键值对的值, 你实现 -> 重载时可能需要
  // TODO: Lab2.2 更新当前缓存值

  if(items.empty())  current.reset();
  else
  {
    current=std::make_shared<value_type>(items.top().key_,
                          items.top().value_);
  }
}



IteratorType HeapIterator::get_type()const 
{
  return IteratorType::HeapIterator;
}



uint64_t HeapIterator::get_tranc_id()const 
{ 
  return max_tranc_id_; 
}
} // namespace tiny_lsm



























