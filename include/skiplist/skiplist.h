#pragma once
#include "../iterator/iterator.h"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <shared_mutex>
#include <string>
#include <sys/types.h>
#include <tuple>
#include <utility>
#include <vector>

namespace tiny_lsm {

// ************************ SkipListNode ************************

//跳表节点
struct SkipListNode 
{
  std::string key_;      //节点存储的键
  std::string value_;    //节点存储的值
  uint64_t tranc_id_;    //事务id

  //指向不同层级的下一个节点的指针数组
  std::vector<std::shared_ptr<SkipListNode>> forward_; 

  //指向不同层级的上一个节点的指针数组
  std::vector<std::weak_ptr<SkipListNode>> backward_; 



  SkipListNode(const std::string& k,const std::string& v,int level,
      uint64_t tranc_id)
  :key_(k),value_(v),forward_(level,nullptr),
  backward_(level,std::weak_ptr<SkipListNode>{}),
  tranc_id_(tranc_id)
  {}
  
  
  void set_backward(int level,std::shared_ptr<SkipListNode> node) 
  {
    backward_[level]=std::weak_ptr<SkipListNode>{node};
  }


  //跳表节点重载了比较运算符
  bool operator==(const SkipListNode& other)const 
  {
    return key_==other.key_&&value_==other.value_&&
          tranc_id_==other.tranc_id_;
  }


  bool operator!=(const SkipListNode& other)const 
  { 
    return !(*this==other); 
  }


  //key相等时,trans_id更大的优先级更高,也就排的越前
  //否则就是key越小排的越前
  bool operator<(const SkipListNode& other)const 
  {
    if(key_==other.key_) 
    {
      return tranc_id_>other.tranc_id_;
    }
    return key_<other.key_;
  }


  bool operator>(const SkipListNode& other)const 
  {
    if(key_==other.key_) 
    {
      //key相等时,trans_id更大的优先级更高
      return tranc_id_<other.tranc_id_;
    }
    return key_>other.key_;
  }
};





// ************************ SkipListIterator ************************

//跳表迭代器
class SkipListIterator 
:public BaseIterator 
{
public:

  //构造函数
  SkipListIterator(std::shared_ptr<SkipListNode> node) 
  :current(node) 
  {}

  //空迭代器构造函数
  SkipListIterator() 
  :current(nullptr),lock(nullptr) 
  {}

  virtual BaseIterator& operator++()override;
  virtual bool operator==(const BaseIterator& other)const override;
  virtual bool operator!=(const BaseIterator& other)const override;
  virtual value_type operator*()const override;
  virtual IteratorType get_type()const override;
  virtual bool is_end()const override;
  virtual bool is_valid()const override;
  std::string get_key()const;
  std::string get_value()const;
  uint64_t get_tranc_id()const override;

private:
  //对于skiplist的迭代器来说,最重要的是它当前指向哪一个跳表节点
  std::shared_ptr<SkipListNode> current;

  //持有读锁,整个迭代器有效期间都持有读锁
  std::shared_ptr<std::shared_lock<std::shared_mutex>> lock; 
};







// ************************ SkipList ************************

class SkipList 
{
private:
  //跳表的头节点,不存储实际数据,仅仅用于遍历跳表
  std::shared_ptr<SkipListNode> head;              
  

  int max_level;          //跳表的最大层级数的限制
  int current_level;      //跳表当前的实际层级数,会动态变化
  size_t size_bytes=0;    //跳表当前占用的内存大小(字节数),用于跟踪内存使用

  //这些都是随机算法相关...
  std::uniform_int_distribution<> dis_01;
  std::uniform_int_distribution<> dis_level;
  std::mt19937 gen;

private:
  int random_level();    //生成新节点的随机层级数

public:
  SkipList(int max_lvl=16);   //构造函数,初始化跳表

  //析构函数需要确保没有其他线程访问
  ~SkipList() 
  {
    // std::unique_lock<std::shared_mutex> lock(rw_mutex);
    // ... 清理资源
  }


  //插入或更新键值对
  //这里不对tranc_id进行检查,由上层保证tranc_id的合法性
  void put(const std::string& key,const std::string& value,uint64_t tranc_id);

  //查找键对应的值
  //事务id为0表示没有开启事务
  //否则只能查找事务id<=tranc_id的值
  //返回值:如果找到,返回value和tranc_id,否则返回空
  SkipListIterator get(const std::string& key,uint64_t tranc_id);

  //注意这里的remove是跳表本身真实的remove,会真正意义上删除节点  
  //lsm应该使用put空值表示删除,也就是说上层模块实际根本用不到它
  void remove(const std::string& key); 

  //将跳表数据刷出,返回有序键值对列表
  //value为真实value和tranc_id的二元组
  std::vector<std::tuple<std::string,std::string,uint64_t>> flush();

  size_t get_size();

  void clear();    //清空跳表,释放内存

  SkipListIterator begin();
  SkipListIterator begin_preffix(const std::string& preffix);

  SkipListIterator end();
  SkipListIterator end_preffix(const std::string& preffix);

  std::optional<std::pair<SkipListIterator,SkipListIterator>>
  iters_monotony_predicate(std::function<int(const std::string&)> predicate);

  void print_skiplist();
};
} // namespace tiny_lsm