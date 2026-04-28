#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <queue>
#include <string>
#include <utility>

namespace tiny_lsm {

//定义所有迭代器的类型
enum class IteratorType 
{
  SkipListIterator,
  MemTableIterator,
  SstIterator,
  HeapIterator,
  TwoMergeIterator,
  ConcactIterator,
  LevelIterator,
  Undefined,
};



//基类迭代器
class BaseIterator 
{
public:
  using value_type=std::pair<std::string, std::string>;
  using pointer=value_type*;
  using reference=value_type&;

  virtual BaseIterator& operator++()=0;
  virtual bool operator==(const BaseIterator& other)const=0;
  virtual bool operator!=(const BaseIterator& other)const=0;
  virtual value_type operator*()const=0;
  virtual IteratorType get_type()const=0;
  virtual uint64_t get_tranc_id()const=0;
  virtual bool is_end()const=0;
  virtual bool is_valid()const=0;
};

class SstIterator;





// *************************** SearchItem ***************************

/*

这个结构体可以看成堆节点

实际上最重要的两个元素是key_(键)和idx_(用来表示新旧)

关于这个idx_,因为每次memtable中冻结curr_table的时候,
都是使用std::list的push_front将它头插进链表,而HeapIterator
的构造函数需要把冻结跳表链表里的东西都放进vector容器items中,
那么自然就是idx_越小的节点越晚插入越新，也越接近堆顶节点
(而HeapIterator内部的堆是小根堆)

最后说明下:同一个skipList中不可能出现相同key的两个不同键值对,
SkipList的put方法已经可以保证这个结果

*/

struct SearchItem 
{
  std::string key_;
  std::string value_;

  //这个idx是双重含义,因为堆迭代器可以只是服务memtable,也可以服务sst
  //如果是memtable,那么代表的就是内部frozen_table链表中的索引下标位置
  //如果是sst,那么idx_代表sst_id(sst_id越大就说明这个sst越新)
  int idx_;   
  
  int level_; //来自sst的level
  uint64_t tranc_id_;

  SearchItem()=default;
  
  SearchItem(std::string k,std::string v,int i,int l,uint64_t tranc_id)
  :key_(std::move(k)),value_(std::move(v)),idx_(i)
  ,level_(l),tranc_id_(tranc_id){}
};

bool operator<(const SearchItem& a,const SearchItem& b);
bool operator>(const SearchItem& a,const SearchItem& b);
bool operator==(const SearchItem& a,const SearchItem& b);






// *************************** HeapIterator ***************************

/*

HeapIterator就是解决这样一个问题:
由于memtable中远不止一个skipList,而同一个key是很有可能在多个skipList中
出现的(比如冻结链表[0]是{"syj",24},冻结链表[2]是{"syj",20},那肯定是
冻结链表[0]中的数据更新).

这种情况可以考虑利用设计模式的迭代器模式,这个迭代器需要做到:
遍历各个键值对的时候能自动的屏蔽已经被删除的元素或者版本更旧的元素(去重).

可以考虑使用堆,因为堆可以自动排序,把版本更新的键值对(代码体现就是idx越小)
排到更接近堆顶的位置,这样堆遍历元素发现相同的key只会视第一个有效.

至于迭代器和堆的结合,也算是迭代器模式的巧妙用法.迭代器只需要
重点维护同一个堆,在构造函数中把memtable的键值对元素全部加进堆.
而运算符++(也就是移动迭代器的行为)实际上也只是改变堆的状态罢了
(具体行为就是pop掉当前元素并继续pop无效元素)

*/

class HeapIterator 
:public BaseIterator 
{
  friend class SstIterator;

public:
  HeapIterator(bool skip_delete=true);
  HeapIterator(std::vector<SearchItem> item_vec,
      uint64_t max_tranc_id,bool skip_delete=true);
  pointer operator->()const;
  virtual value_type operator*()const override;
  BaseIterator& operator++()override;
  BaseIterator operator++(int)=delete;
  virtual bool operator==(const BaseIterator& other)const override;
  virtual bool operator!=(const BaseIterator& other)const override;

  virtual IteratorType get_type()const override;
  virtual uint64_t get_tranc_id()const override;
  virtual bool is_end()const override;
  virtual bool is_valid()const override;

private:
  bool top_value_legal()const;

  // 跳过当前不可见事务的id (如果开启了事务功能)
  void skip_by_tranc_id();

  void update_current()const;

private:
  std::priority_queue<SearchItem,std::vector<SearchItem>,
            std::greater<SearchItem>> items;
  mutable std::shared_ptr<value_type> current; // 用于存储当前元素
  uint64_t max_tranc_id_=0;
  bool skip_delete_;
};
} // namespace tiny_lsm