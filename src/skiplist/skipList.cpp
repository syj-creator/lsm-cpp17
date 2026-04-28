#include "../../include/skiplist/skiplist.h"
#include <cstdint>
#include <iostream>
#include <spdlog/spdlog.h>
#include <stdexcept>
#include <tuple>
#include <utility>




namespace tiny_lsm {

// ************************ SkipListIterator ************************

//跳表迭代器的++操作,实际上就是当前的跳表节点移动到下一个跳表节点
BaseIterator& SkipListIterator::operator++() 
{
  if(current)  current=current->forward_[0];
  return *this;
}



bool SkipListIterator::operator==(const BaseIterator& other)const 
{
  if(other.get_type()!=IteratorType::SkipListIterator)  return false;
  const auto& rhs=dynamic_cast<const SkipListIterator&>(other);
  return current==rhs.current;
}



bool SkipListIterator::operator!=(const BaseIterator& other)const 
{
  return !(*this==other);  
}



//对跳表迭代器解引用得到的是节点的key和value的对组
SkipListIterator::value_type SkipListIterator::operator*()const 
{
  if(!current)
  {
    throw std::runtime_error("Dereferencing invalid iterator");
  }
  return std::make_pair(current->key_,current->value_);
}



IteratorType SkipListIterator::get_type()const 
{
  return IteratorType::SkipListIterator;
}




bool SkipListIterator::is_valid()const 
{
  return current&&current->key_.size();
}




bool SkipListIterator::is_end()const 
{ 
  return current==nullptr; 
}


std::string SkipListIterator::get_key()const 
{ 
  return current->key_; 
}


std::string SkipListIterator::get_value()const 
{ 
  return current->value_; 
}


uint64_t SkipListIterator::get_tranc_id()const 
{ 
  return current->tranc_id_; 
}




// ************************ SkipList ************************
// 构造函数
SkipList::SkipList(int max_lvl) 
:max_level(max_lvl),current_level(1) 
{
  head=std::make_shared<SkipListNode>("","",max_level,0);
  dis_01=std::uniform_int_distribution<>(0,1);
  dis_level=std::uniform_int_distribution<>(0,(1<<max_lvl)-1);
  gen=std::mt19937(std::random_device()());
}




//随机生成一个高度
int SkipList::random_level() 
{
  //通过"抛硬币"的方式随机生成层数：
  //每次有50%的概率增加一层
  //确保层数分布为:第1层100%,第2层50%,第3层25%,以此类推
  //层数范围限制在[1,max_level]之间,避免浪费内存
  int level=1;
  while(level<max_level&&dis_01(gen))  level++;
  return level;
}





//插入或更新键值对,对于上层模块来说它也用于删除
void SkipList::put(const std::string& key,const std::string& value,
      uint64_t tranc_id) 
{
  //需要保证不同Level的步长从底层到高层逐渐增加
  
  int new_level=std::max(random_level(),current_level);
  auto new_node=std::make_shared<SkipListNode>(key,value,new_level,tranc_id);
  std::vector<std::shared_ptr<SkipListNode>> pre(new_level,nullptr);
  auto cur=head;
  for(int i=new_level-1;i>=0;i--)
  {
    while(cur->forward_[i]&&*cur->forward_[i]<*new_node)
    {
      cur=cur->forward_[i];
    }
    pre[i]=cur;
  }
  cur=cur->forward_[0];
  if(cur&&cur->key_==key&&cur->tranc_id_==tranc_id)
  {
    size_bytes+=value.size()-cur->value_.size();
    cur->value_=value;
    return;
  }
  
  //走到这里说明真正要加元素了
  size_bytes+=key.size()+value.size()+sizeof(uint64_t);

  //然后这里就是优化的重头戏
  int random_bits=dis_level(gen);
  for(int i=0;i<new_level;i++)
  {
    bool need_update=false;
    if(i==0||new_level>current_level||(random_bits>>i&1))
    {
      need_update=true;
    }
    if(!need_update)  break;
    auto next_node=pre[i]->forward_[i];
    pre[i]->forward_[i]=new_node;
    new_node->forward_[i]=next_node;
    new_node->set_backward(i,pre[i]);
    if(next_node)  next_node->set_backward(i,new_node);
  }
  current_level=new_level;
}




//在skipList中查找键值对,并返回相应的迭代器
SkipListIterator SkipList::get(const std::string& key,uint64_t tranc_id) 
{  
  auto cur=head;
  for(int i=current_level-1;i>=0;i--)
  {
    while(cur->forward_[i]&&cur->forward_[i]->key_<key)
    {
      cur=cur->forward_[i];
    }
  }
  cur=cur->forward_[0];
  while(cur&&cur->key_==key)
  {
    //没有开启事务的情况,很简单直接返回
    //开启事务的情况下就只返回<=当前事务id的值
    //如果某个节点的id>当前事务id的值那么就说明晚加入,不可见.
    //实际上这就是本项目中mvcc的逻辑,很简单(当然也有点不完善)
    if(tranc_id==0||cur->tranc_id_<=tranc_id)  
    {
      return SkipListIterator{cur};
    }
    cur=cur->forward_[0];
  }
  return SkipListIterator{};
}





//这里的remove是跳表本身真实的remove,lsm应该使用put空值表示删除,
//这里只是为了实现完整的SkipList不会真正被上层调用
void SkipList::remove(const std::string& key) 
{  
  std::vector<std::shared_ptr<SkipListNode>> pre(max_level,nullptr);
  auto cur=head;
  for(int i=max_level-1;i>=0;i--)
  {
    while(cur->forward_[i]&&cur->forward_[i]->key_<key)
    {
      cur=cur->forward_[i];
    }
    pre[i]=cur;
  }
  cur=cur->forward_[0];
  if(!cur||cur->key_!=key)  return;

  //走到这里说明确实存在这个key并且需要删除
  //cur就是要删除的点
  for(int i=0;i<cur->forward_.size();i++)
  {
    if(pre[i]->forward_[i]!=cur)  break;
    auto next_node=cur->forward_[i];
    pre[i]->forward_[i]=next_node;
    if(next_node)  next_node->set_backward(i,pre[i]);
  }
  size_bytes-=(cur->key_.size()+cur->value_.size()+sizeof(uint64_t));
  while(current_level>1&&!head->forward_[current_level-1])
  {
    current_level--;
  }
}





//实际就是遍历skipList最底层的链表,并收集所有节点的key,value和tranc_id
//那么这个函数是干什么的?是刷盘用的,memtable会把frozen_table链表中
//最老的那个跳表数据全部取出来刷到磁盘.
std::vector<std::tuple<std::string,std::string,uint64_t>> 
SkipList::flush() 
{
  // std::shared_lock<std::shared_mutex> slock(rw_mutex);
  spdlog::debug("SkipList--flush(): Starting to flush skiplist data");

  std::vector<std::tuple<std::string,std::string,uint64_t>> data;
  auto node=head->forward_[0];
  while(node) 
  {
    data.emplace_back(node->key_,node->value_,node->tranc_id_);
    node=node->forward_[0];
  }
  spdlog::debug("SkipList--flush(): Flushed {} entries",data.size());
  return data;
}



//获取跳表当前所有节点的key,value和tranc_id所占字节的大小
size_t SkipList::get_size() 
{
  // std::shared_lock<std::shared_mutex> slock(rw_mutex);
  return size_bytes;
}



//清空跳表,释放内存
void SkipList::clear() 
{
  // std::unique_lock<std::shared_mutex> lock(rw_mutex);
  head=std::make_shared<SkipListNode>("","",max_level,0);
  size_bytes=0;
}



SkipListIterator SkipList::begin() 
{
  // return SkipListIterator(head->forward[0], rw_mutex);
  return SkipListIterator{head->forward_[0]};
}


SkipListIterator SkipList::end() 
{
  return SkipListIterator{}; // 使用空构造函数
}




//找到前缀的起始位置,返回第一个前缀匹配或者大于前缀的迭代器
//实际上就是返回跳表中第一个key>=preffix的节点的对应迭代器
SkipListIterator SkipList::begin_preffix(const std::string& preffix) 
{
  auto current=head;
  for(int i=current_level-1;i>=0;i--)
  {
    while(current->forward_[i]&&current->forward_[i]->key_<preffix)
    {
      current=current->forward_[i];
    }
  }
  return SkipListIterator{current->forward_[0]};
}





//找到前缀的终结位置
SkipListIterator SkipList::end_preffix(const std::string& preffix) 
{
  auto current=head;
  for(int i=current_level-1;i>=0;i--)
  {
    while(current->forward_[i]&&current->forward_[i]->key_<preffix)
    {
      current=current->forward_[i];
    }
  }
  current=current->forward_[0];
  while(current&&current->key_.substr(0,preffix.size())==preffix)
  {
    current=current->forward_[0];
  }
  return SkipListIterator{current};
}






//这里单调谓词的含义是,整个数据库只会有一段连续区间满足此谓词
//例如之前特化的前缀查询,以及后续可能的范围查询,都可以转化为谓词查询
//返回第一个满足谓词的位置和最后一个满足谓词的迭代器
//如果不存在,范围nullptr
//谓词作用于key,且保证满足谓词的结果只在一段连续的区间内,例如前缀匹配的谓词

// predicate返回值:
// ==0:满足谓词
// >0:不满足谓词,需要向右移动
// <0:不满足谓词,需要向左移动
//Skiplist中的谓词查询不会进行事务id的判断,需要上层自己进行判断
std::optional<std::pair<SkipListIterator,SkipListIterator>>
SkipList::iters_monotony_predicate(
    std::function<int(const std::string&)> predicate) 
{ 
  //实现谓词查询的起始位置

  bool find1=false;
  auto current=head;

  //先找有没有满足谓词的,别管找到的位置是第一个还是最后一个
  //不可能直接遍历第0层找的,那效率也太低了(那为啥不用二分,因为是链表结构)
  for(int i=current_level-1;i>=0;i--)
  {
    while(!find1)
    {
      auto next=current->forward_[i]; 
      if(!next)  break;
      int direction=predicate(next->key_);
      if(direction<0)  break;
      if(direction==0)
      {
        find1=true;
        current=next;
        break;
      }
      current=next;
    }  
  }

  //要是这么遍历下来没找到满足谓词的,那就是真不存在,直接返回空
  if(!find1)  return std::nullopt;

  //保存一下当前位置
  //此时找到的这个节点不一定是第一个满足谓词的节点也不一定是最后一个
  auto current2=current;

  //先找第一个满足谓词的节点
  for(int i=current->backward_.size()-1;i>=0;i--)
  {
    while(true)
    {
      auto pre=current->backward_[i].lock();
      if(!pre||pre==head)  break;
      int direction=predicate(pre->key_);
      if(direction>0)  break;
      if(direction==0)
      {
        current=pre;
        continue;
      }
      //走到这里就说明需要向左移动,那肯定是跳表本身出问题了
      //难道当前节点predicate函数返回0,上一个节点还能返回<0的?
      throw std::runtime_error("iters_predicate: invalid direction");
    }
  }

  //到此为止current就是第一个满足谓词的节点了,那继续找最后一个
  for(int i=current2->forward_.size()-1;i>=0;i--)
  {
    while(true)
    {
      auto next=current2->forward_[i];
      if(!next)  break;
      int direction=predicate(next->key_);
      if(direction<0)  break;
      if(direction==0)
      {
        current2=next;
        continue;
      }
      
      //同理,走到这里说明跳表本身的设计就有问题
      throw std::runtime_error("iters_predicate: invalid direction");
    }
  }
  SkipListIterator begin_iter{current};
  SkipListIterator end_iter{current2};
  ++end_iter;
  return std::make_pair(begin_iter,end_iter);
}







//打印跳表,可以在出错时调用此函数进行调试
void SkipList::print_skiplist() 
{
  for(int level=0;level<current_level;level++) 
  {
    std::cout<<"Level "<<level<<": ";
    auto current=head->forward_[level];
    while(current) 
    {
      std::cout<<current->key_;
      current=current->forward_[level];
      if(current)  std::cout<<" -> ";
    }
    std::cout<<"\n";
  }
  std::cout<<"\n";
}
 // namespace tiny_lsm
}
