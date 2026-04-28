#include "../../include/lsm/two_merge_iterator.h"


namespace tiny_lsm {

TwoMergeIterator::TwoMergeIterator(){}

TwoMergeIterator::TwoMergeIterator(
    std::shared_ptr<BaseIterator> it_a,
    std::shared_ptr<BaseIterator> it_b,
    uint64_t max_tranc_id)
:it_a(std::move(it_a)),it_b(std::move(it_b))
,max_tranc_id_(max_tranc_id) 
{
  skip_by_tranc_id();        //先跳过不可见的事务
  skip_it_b();               //跳过与it_a重复的key
  choose_a=choose_it_a();    //决定使用哪个迭代器
}


//当前哪个迭代器的key小就选谁,当然失效的迭代器不能选
//这个函数完全是更新choose_a用的
bool TwoMergeIterator::choose_it_a() 
{
  // TODO: Lab 4.4: 实现选择迭代器的逻辑

  if(it_a->is_end())  return false;
  if(it_b->is_end())  return true;
  return (**it_a).first<(**it_b).first;
}


//如果b迭代器当前的key和a迭代器的key相同,那就往后移动避免归并到重复元素
void TwoMergeIterator::skip_it_b() 
{
  if(!it_a->is_end()&&!it_b->is_end()&&(**it_a).first==(**it_b).first) 
  {
    ++(*it_b);
  }
}


//先根据当前选择哪个迭代器 ++对应的迭代器
//然后再做和构造函数一样的事情,跳过不可见的事务+去重+更新choose_a
BaseIterator& TwoMergeIterator::operator++() 
{
  if(choose_a)  ++(*it_a);
  else  ++(*it_b);
  skip_by_tranc_id();
  skip_it_b();
  choose_a=choose_it_a();
  return *this;
}



bool TwoMergeIterator::operator==(const BaseIterator& other)const 
{
  if(other.get_type()!=IteratorType::TwoMergeIterator)  return false;
  const auto& rhs=dynamic_cast<const TwoMergeIterator&>(other);
  if(is_end()&&rhs.is_end())  return true;
  if(is_end()||rhs.is_end())  return false;
  return it_a==rhs.it_a&&it_b==rhs.it_b&&choose_a==rhs.choose_a;
}




bool TwoMergeIterator::operator!=(const BaseIterator& other)const 
{
  return !(*this==other);
}



void TwoMergeIterator::update_current()const 
{
  if(choose_a)  current=std::make_shared<value_type>(**it_a);
  else  current=std::make_shared<value_type>(**it_b);
}



BaseIterator::value_type TwoMergeIterator::operator*()const 
{
  if(choose_a)  return **it_a;
  return **it_b;
}




TwoMergeIterator::pointer TwoMergeIterator::operator->()const 
{
  update_current();
  return current.get();
}




void TwoMergeIterator::skip_by_tranc_id() 
{
  //没开启事务什么都不用做
  if(max_tranc_id_==0)  return;
  
  while(it_a->get_tranc_id()>max_tranc_id_)  ++(*it_a);
  while(it_b->get_tranc_id()>max_tranc_id_)  ++(*it_b);
}




IteratorType TwoMergeIterator::get_type()const 
{
  return IteratorType::TwoMergeIterator;
}



uint64_t TwoMergeIterator::get_tranc_id()const 
{ 
  return max_tranc_id_; 
}



//两个迭代器都走到最后说明整体的二路归并迭代器不能再往后走了
bool TwoMergeIterator::is_end()const 
{
  if(!it_a&&!it_b)  return true;
  if(!it_a)  return it_b->is_end();
  if(!it_b)  return it_a->is_end();
  return it_a->is_end()&&it_b->is_end();
}


//只要有一个迭代器还没失效,二路归并迭代器就不算失效,它还能继续往后走
bool TwoMergeIterator::is_valid()const 
{
  if(!it_a&&!it_b)  return false;
  if(!it_a)  return it_b->is_valid();
  if(!it_b)  return it_a->is_valid();
  return it_a->is_valid()||it_b->is_valid();
}
} // namespace tiny_lsm

