#pragma once

#include "../iterator/iterator.h"
#include "../sst/sst_iterator.h"
#include <memory>

//需求:lsm的compact往往需要第k层sst的数据和第k+1层的数据归并
//这种情况就需要用到二路归并迭代器

//下面举个例子
// a迭代器:在第4层,当前的key为100
// b迭代器:在第5层,当前的key为200

//对于TwoMergeIterator来说,它必须知道目前要选择a迭代器
//下一次++(往后移动)也是对a迭代器进行++操作,如果a迭代器的key变为300
//那么就会选择b迭代器了(其实主要看两个迭代器谁的key小)

namespace tiny_lsm {

//准确的说这是二路归并迭代器
//第0层sst和第1层sst归并主要是heap迭代器和concact迭代器归并
//第k层和第k+1层(k>0)主要是两个concact迭代器归并
class TwoMergeIterator 
:public BaseIterator 
{
public:
  TwoMergeIterator();
  TwoMergeIterator(std::shared_ptr<BaseIterator> it_a,
        std::shared_ptr<BaseIterator> it_b,uint64_t max_tranc_id);
  bool choose_it_a();
  // 跳过当前不可见事务的id (如果开启了事务功能)
  void skip_by_tranc_id();
  void skip_it_b();

  virtual BaseIterator& operator++()override;
  virtual bool operator==(const BaseIterator& other)const override;
  virtual bool operator!=(const BaseIterator& other)const override;
  virtual value_type operator*()const override;
  virtual IteratorType get_type()const override;
  virtual uint64_t get_tranc_id()const override;
  virtual bool is_end()const override;
  virtual bool is_valid()const override;

  pointer operator->()const;

private:
  void update_current()const;

private:
  //两个迭代器,当前选择哪一个是整体的TwoMergeIterator要考虑的问题
  std::shared_ptr<BaseIterator> it_a;
  std::shared_ptr<BaseIterator> it_b;
  bool choose_a=false;
  
  //用于存储当前元素,当作缓存的数据成员往往声明成mutable
  //这是逻辑不变性的体现,缓存数据对用户根本不可见
  mutable std::shared_ptr<value_type> current; 
  uint64_t max_tranc_id_=0;
};
} // namespace tiny_lsm