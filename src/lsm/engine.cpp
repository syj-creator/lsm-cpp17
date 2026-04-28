#include "../../include/lsm/engine.h"
#include "../../include/config/config.h"
#include "../../include/consts.h"
#include "../../include/logger/logger.h"
#include "../../include/lsm/level_iterator.h"
#include "../../include/sst/concact_iterator.h"
#include "../../include/sst/sst.h"
#include "../../include/sst/sst_iterator.h"
#include "spdlog/spdlog.h"
#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>


namespace fs=std::filesystem;




namespace tiny_lsm {



// *********************** LSMEngine ***********************


LSMEngine::LSMEngine(std::string path) 
:data_dir(path) 
{
  //初始化日志
  init_spdlog_file();

  //引擎初始化

  block_cache=std::make_shared<BlockCache>(
      TomlConfig::getInstance().getLsmBlockCacheCapacity(),
      TomlConfig::getInstance().getLsmBlockCacheK());
  
  //最开始啥文件都没有的时候肯定会先创建一个空目录
  if(!fs::exists(path))
  {
    fs::create_directory(path);
    return;
  }

  //有了sst文件才会继续往下走,并且读这些sst文件并生成sst对象
  //有了sst对象再利用LSMEngine的数据结构把它们存起来
  for(const auto& entry:fs::directory_iterator(path))
  {
    if(!entry.is_regular_file())  continue;
    //filename得到的就是 文件目录/ 后面的文件名
    std::string filename=entry.path().filename().string();
    
    //sst的文件路径格式为:data_dir/sst_<sst_id>.<sst_level>
    //和sst文件格式不符合的文件都要排除
    if(!filename.starts_with("sst_"))  continue;
    size_t dot_pos=filename.find('.');
    if(dot_pos==std::string::npos
      ||dot_pos==filename.size()-1||dot_pos==4)  continue;

    //走到这里说明是sst文件了,计算出sst_id和sst_level
    std::string level_str=filename.substr(dot_pos+1);
    size_t sst_level=std::stoull(level_str);
    std::string id_str=filename.substr(4,dot_pos-4);
    size_t sst_id=std::stoull(id_str);
    next_sst_id=std::max(next_sst_id,sst_id);
    cur_max_level=std::max(cur_max_level,sst_level);

    //然后再读出(或者说是加载)这些文件内容并且生成对应的sst对象保存起来
    //注意:sst_path还包含一开始的"目录/",但是filename不包含
    std::lock_guard<std::shared_mutex> lock{ssts_mtx};
    std::string sst_path=get_sst_path(sst_id,sst_level);
    auto sst=SST::open(sst_id,FileObj::open(sst_path,false),block_cache);
    level_sst_ids[sst_level].push_back(sst_id);
    ssts.emplace(sst_id,std::move(sst));
  }

  //next_sst_id作为下一个要分配的sst_id当然要比当前的都要大
  ++next_sst_id;  
  
  //第0层的sst文件之间可能是存在重叠的,就需要从大到小排序
  //这是因为sst_id越大就表示越新,我们希望早些遍历到新版本的
  //第1-n层则不存在重叠问题,正常从小到大排序就行
  for(auto& [level,sst_id_que]:level_sst_ids)
  {
    std::sort(sst_id_que.begin(),sst_id_que.end());
    if(level==0)  std::reverse(sst_id_que.begin(),sst_id_que.end());
  }
}




LSMEngine::~LSMEngine()=default;



//整个查找key的过程必须明确
//1.先从memtable中查找
//2.memtable没找到就再遍历第0层的sst文件进行查找
//3.第0层没找到就从第1-n层的sst文件中查找
std::optional<std::pair<std::string,uint64_t>>
LSMEngine::get(const std::string& key,uint64_t tranc_id) 
{
  //先在memtable中查找
  auto mem_res=memtable.get(key,tranc_id);
  if(mem_res.is_valid())
  {
    if(mem_res.get_value().empty())  return std::nullopt;
    return std::make_pair(mem_res.get_value(),mem_res.get_tranc_id());
  }
  
  //第2步和第3步交给sst_get函数完成
  std::shared_lock<std::shared_mutex> lock{ssts_mtx};
  return sst_get_(key,tranc_id);
}



//批量查询
//这个函数可能有点问题,需要区分"还没找到"和"已经找到但是空值"
std::vector<
    std::pair<std::string,std::optional<std::pair<std::string,uint64_t>>>>
LSMEngine::get_batch(const std::vector<std::string>& keys,uint64_t tranc_id) 
{
  auto res=memtable.get_batch(keys,tranc_id);
  //但凡有一个key没有找到就需要在sst中查找
  bool need_search_sst=false;
  for(const auto& [key,val]:res)
  {
    if(!val.has_value()) 
    {
      need_search_sst=true;
      break;
    }
  }
  if(!need_search_sst)  return res;

  //走到这里说明开始需要在sst文件中查找了
  //先从第0层的sst文件中找
  std::shared_lock<std::shared_mutex> lock{ssts_mtx};
  bool need_sst_deeper=false;
  for(auto& [key,val]:res)
  {
    if(val.has_value())  continue;  //已经找到的部分跳过就行
    for(size_t sst_id:level_sst_ids[0])
    {
      const auto& sst=ssts[sst_id];
      const auto& sst_iter=sst->get(key,tranc_id);
      //只要在这个分支就是找到,否则是没找到
      if(!sst_iter.is_end())  
      {
        if(sst_iter->second.empty())  val=std::nullopt;
        else
        {
          val=std::make_pair(sst_iter->second,sst_iter.get_tranc_id());
        }
        break;   //找到就可以退出内层循环了
      }
      else  need_sst_deeper=true;
    }
  }
  if(!need_sst_deeper)  return res;

  //继续在第1-n层的sst文件中查找,可以用二分法优化
  for(auto& [key,val]:res)
  {
    if(val.has_value())  continue;  //已经找到的部分跳过就行
    for(size_t level=1;level<=cur_max_level;level++)
    {
      const auto& sst_id_que=level_sst_ids[level];
      size_t left=0,right=sst_id_que.size()-1;
      while(left<right)
      {
        size_t mid=left+right+1>>1;
        size_t sst_id=sst_id_que[mid];
        const auto& sst=ssts[sst_id];
        if(sst->get_first_key()<=key)
        {
          if(key<=sst->get_last_key())
          {
            const auto& sst_iter=sst->get(key,tranc_id);

            //走到这个分支就说明已经可以找到了
            if(!sst_iter.is_end())
            {
              if(sst_iter->second.empty())  val=std::nullopt;
              else 
              {
                val=std::make_pair(sst_iter->second,sst_iter.get_tranc_id());
              }
              break;
            }
          }
          left=mid;
        }
        else  right=mid-1;  
      }
      
      //如果在这一层找到了就不用再往更深层找了
      if(val.has_value())  break;
    }
  }
  return res;
}



//sst内部查询,这个函数本身是不涉及加锁的
std::optional<std::pair<std::string,uint64_t>>
LSMEngine::sst_get_(const std::string& key,uint64_t tranc_id) 
{
  //再在第0层的sst文件中查找(其中是涉及到布隆过滤器和缓存池优化的)
  for(const size_t sst_id:level_sst_ids[0])
  {
    const auto& sst=ssts[sst_id]; 
    const auto sst_iter=sst->get(key,tranc_id);
    if(sst_iter!=sst->end())
    {
      if(sst_iter->second.empty())  return std::nullopt;
      return std::make_pair(sst_iter->second,sst_iter.get_tranc_id());
    }
  }

  //最后再在第1-n层的sst文件中查找,这里可以利用二分查找优化了
  for(size_t level=1;level<=cur_max_level;++level)
  {
    const auto& sst_id_que=level_sst_ids[level];
    size_t left=0,right=sst_id_que.size()-1;

    //先找到最后一个使first_key<=key的sst
    while(left<right)
    {
      size_t mid=left+right+1>>1;
      size_t sst_id=sst_id_que[mid];
      if(key>=ssts[sst_id]->get_first_key())  left=mid;
      else  right=mid-1;
    }
    
    //最后判断这个sst中能否找到
    size_t sst_id=sst_id_que[right];
    const auto& sst=ssts[sst_id];
    if(sst->get_first_key()<=key&&sst->get_last_key()>=key)
    {
      const auto sst_iter=sst->get(key,tranc_id);
      if(sst_iter!=sst->end())
      {
        if(sst_iter->second.empty())  return std::nullopt;
        return std::make_pair(sst_iter->second,sst_iter.get_tranc_id());
      }
    }
  }
  return std::nullopt;
}







//向memtable写入{key,val},如果memtable大小超过阈值需要调用flush函数
//flush函数调用了memtable的flush_last函数,这个函数的目的就是将
//memtable中最旧的跳表中的数据全部取出来持久化(放入sst文件),具体
//当然就利用到了sst_builder对象,会先多次调用它的add函数最后再调用
//一次build方法进行真正的持久化(还会生成sst文件的句柄也就是sst对象)
uint64_t LSMEngine::put(const std::string& key, 
      const std::string& value,uint64_t tranc_id) 
{
  //对memtable操作无需加锁,内部已经保证skipList的线程安全性了
  memtable.put(key,value,tranc_id);
  if(memtable.get_total_size()>=
        TomlConfig::getInstance().getLsmTolMemSizeLimit())
  {
    return flush();
  }
  return 0;
}





//批量版本的put,没啥好说的
uint64_t LSMEngine::put_batch(
    const std::vector<std::pair<std::string,std::string>>& kvs,
    uint64_t tranc_id) 
{
  memtable.put_batch(kvs,tranc_id);
  if(memtable.get_total_size()>=
        TomlConfig::getInstance().getLsmTolMemSizeLimit())
  {
    return flush();
  }
  return 0;
}





//和put没有本质区别
uint64_t LSMEngine::remove(const std::string& key,uint64_t tranc_id) 
{  
  memtable.remove(key,tranc_id);
  if(memtable.get_total_size()>=
        TomlConfig::getInstance().getLsmTolMemSizeLimit())
  {
    return flush();
  }
  return 0;
}





uint64_t LSMEngine::remove_batch(const std::vector<std::string>& keys,
        uint64_t tranc_id) 
{  
  memtable.remove_batch(keys,tranc_id);
  if(memtable.get_total_size()>=
        TomlConfig::getInstance().getLsmTolMemSizeLimit())
  {
    return flush();
  }
  return 0;
}





void LSMEngine::clear() 
{
  memtable.clear();
  level_sst_ids.clear();
  ssts.clear();
  // 清空当前文件夹的所有内容
  try 
  {
    for(const auto& entry:fs::directory_iterator(data_dir)) 
    {
      if(!entry.is_regular_file())  continue;
      fs::remove(entry.path());
      spdlog::info("LSMEngine--""clear file {} successfully.",
            entry.path().string());
    }
  } 
  catch(const fs::filesystem_error& e) 
  {
    // 处理文件系统错误
    spdlog::error("Error clearing directory: {}",e.what());
  }
}




//这个函数会利用sstbuilder对象持久化memtable中的最旧跳表
uint64_t LSMEngine::flush() 
{
  //刷盘形成sst文件

  if(memtable.get_total_size()==0)  return 0;
  std::lock_guard<std::shared_mutex> lock{ssts_mtx};

  //第0层sst文件总量超限就要compact
  if(level_sst_ids.find(0)!=level_sst_ids.end()
        &&level_sst_ids[0].size()>=
          TomlConfig::getInstance().getLsmSstLevelRatio())
  {
    full_compact(0);
  }

  //新的sst文件的sst_id要赋给它,此时肯定它在第0层
  size_t sst_id=next_sst_id++;
  std::string sst_path=get_sst_path(sst_id,0);
  SSTBuilder sst_builder{
        TomlConfig::getInstance().getLsmBlockSize(),true};
  
  //开始持久化
  std::vector<uint64_t> flushed_tranc_ids;
  auto new_sst=memtable.flush_last(sst_builder,sst_path,
        sst_id,flushed_tranc_ids,block_cache);
  level_sst_ids[0].push_front(sst_id);
  ssts[sst_id]=new_sst;

  //这些id都是不仅提交成功而且也确实持久化到sst中的
  //存入到tranManager对象的flushedTrancIds_中记录一下
  for(const auto tranc_id:flushed_tranc_ids)  
  {
    tran_manager.lock()->add_flushed_tranc_id(tranc_id);
  }

  return new_sst->get_tranc_id_range().second;
}




//sst的文件路径格式为:data_dir/sst_<sst_id>.<sst_level>
std::string LSMEngine::get_sst_path(size_t sst_id,size_t target_level) 
{
  //sst_id格式化为32位数字
  std::stringstream ss;
  ss<<data_dir<<"/sst_"<<std::setfill('0')<<std::setw(32)<<sst_id
    <<'.'<<target_level;
  return ss.str();
}





//这是整个项目最后一个谓词查询了,它也是应用最上层的查询
//除了在memtable中查找,还要在sst中查找
//但是这里sst并没有区分第0层和非0层,而是把所有层的sst数据全部放在
//同一个堆里面,形成同一个堆迭代器
//memtable的数据放在另一个堆里成为另一个堆迭代器
//二路归并迭代器(TwoMergeIterator)合并的也是这两个迭代器
std::optional<std::pair<TwoMergeIterator,TwoMergeIterator>>
LSMEngine::lsm_iters_monotony_predicate(uint64_t tranc_id,
    std::function<int(const std::string&)> predicate) 
{  
  //先在memtable中查找
  auto mem_res=memtable.iters_monotony_predicate(tranc_id,predicate);
  
  //再在sst中查询,这里不再区分第0层和非0层的sst,全部放到同一个堆里去重过滤
  std::vector<SearchItem> item_vec;
  for(const auto& [level,sst_id_que]:level_sst_ids)
  {
    for(size_t sst_id:sst_id_que)
    {
      const auto& sst=ssts[sst_id];
      auto sst_res=sst_iters_monotony_predicate(sst,tranc_id,predicate);
      if(!sst_res.has_value())  continue;
      const auto [begin,end]=sst_res.value();

      //取出sst对象就开始遍历它的kv数据并放到堆里
      for(auto iter=begin;iter.is_valid()&&iter!=end;++iter)
      {
        //跳过不可见事务的数据
        if(tranc_id!=0&&iter.get_tranc_id()>tranc_id)  continue;  

        //过滤掉旧重复数据
        if(item_vec.size()&&item_vec.back().key_==iter.key())  continue;
        
        item_vec.emplace_back(
            iter.key(),iter.value(),-sst_id,level,tranc_id);
      }
    }
  }

  //这就代表memtable和sst中都没有找到
  if(!mem_res.has_value()&&item_vec.empty())  return std::nullopt;
  
  auto sst_iter_ptr=
      std::make_shared<HeapIterator>(std::move(item_vec),tranc_id);
  if(mem_res.has_value())
  {
    auto [mem_begin,mem_end]=mem_res.value();
    auto mem_iter_ptr=std::make_shared<HeapIterator>();
    *mem_iter_ptr=mem_begin;
    TwoMergeIterator begin{mem_iter_ptr,sst_iter_ptr,tranc_id};
    TwoMergeIterator end{};
    return std::make_pair(begin,end);
  }
  else
  {
    TwoMergeIterator begin{
        std::make_shared<HeapIterator>(),sst_iter_ptr,tranc_id};
    TwoMergeIterator end{};
    return std::make_pair(begin,end);
  }
}







Level_Iterator LSMEngine::begin(uint64_t tranc_id) 
{
  return Level_Iterator{shared_from_this(),tranc_id};
}




Level_Iterator LSMEngine::end() 
{
  return Level_Iterator{};
}





//这个函数的作用是将第src_level的sst文件全体压缩到第src_level+1层
//它只会在flush函数中被调用(第0层sst数超过阈值就刷到第1层)
void LSMEngine::full_compact(size_t src_level) 
{
  //如果发现下一层的sst文件数量也超过阈值,就递归调用下一层
  if(level_sst_ids[src_level+1].size()>=
      TomlConfig::getInstance().getLsmSstLevelRatio())
  {
    full_compact(src_level+1);
  }

  //保存第src_level层和第src_level+1层的信息
  //等下归并的时候要用到的
  auto& old_level_x=level_sst_ids[src_level];
  auto& old_level_y=level_sst_ids[src_level+1];
  std::vector<size_t> lx_ids{old_level_x.begin(),old_level_x.end()};
  std::vector<size_t> ly_ids{old_level_y.begin(),old_level_y.end()};
  
  //这个数组保存的就是即将被合并进第src_level+1层的新sst文件
  //分src_level是不是0两种情况讨论
  std::vector<std::shared_ptr<SST>> new_ssts;
  if(src_level==0)
  {
    new_ssts=full_l0_l1_compact(lx_ids,ly_ids);
  }
  else
  {
    new_ssts=full_common_compact(lx_ids,ly_ids,src_level+1);
  }

  //先把第src_level层和第src_level+1层原先的sst文件全部删除掉
  for(size_t sst_id:level_sst_ids[src_level])
  {
    ssts[sst_id]->del_sst();
    ssts.erase(sst_id);
  }
  for(size_t sst_id:level_sst_ids[src_level+1])
  {
    ssts[sst_id]->del_sst();
    ssts.erase(sst_id);
  } 
  level_sst_ids[src_level].clear();
  level_sst_ids[src_level+1].clear();
  
  //再在第src_level+1层加入新的归并结果sst文件
  //实际上gen_sst_from_iter已经生成了该生成的文件
  //这里仅仅只是维护engine的数据结构
  cur_max_level=std::max(cur_max_level,src_level+1);
  for(auto& sst:new_ssts)
  {
    size_t sst_id=sst->get_sst_id();
    level_sst_ids[src_level+1].push_back(sst_id);
    ssts.emplace(sst_id,std::move(sst));
  }
  std::sort(level_sst_ids[src_level+1].begin(),
      level_sst_ids[src_level+1].end());
}





//这个函数的作用是针对第0层和第1层的所有sst_id进行二路归并
//然后返回一个数组,记录着新的第1层的sst文件

//为什么第0层和第1层的归并要单独拿出来讨论呢?
//因为第0层的sst文件之间是可能存在重叠的,而且需要过滤掉旧数据
//所以第0层需要HeapIterator处理,其他层只需要ConcactIterator处理
std::vector<std::shared_ptr<SST>>
LSMEngine::full_l0_l1_compact(std::vector<size_t>& l0_ids,
      std::vector<size_t>& l1_ids) 
{
  //负责完成l0和l1的full compact

  //这里先把第0层的begin迭代器全部存起来
  std::vector<SstIterator> l0_iters;
  for(size_t sst_id:l0_ids)  
  {
    l0_iters.push_back(ssts[sst_id]->begin(0));
  }

  //SstIterator::merge_sst_iterator这个函数的作用:
  //通过每一个sst对象的begin迭代器把这些sst对象都遍历一遍
  //最后返回堆迭代器的起止位置(这是为了针对第0层的重叠现象处理)
  auto [l0_begin,l0_end]=SstIterator::merge_sst_iterator(l0_iters,0);
  auto l0_begin_ptr=std::make_shared<HeapIterator>();
  *l0_begin_ptr=l0_begin;

  //第0层处理好了,用的是堆迭代器(HeapIterator)
  //开始处理第1层,肯定用sst层内迭代器了(ConcactIterator)
  std::vector<std::shared_ptr<SST>> l1_ssts;
  for(size_t sst_id:l1_ids)  l1_ssts.push_back(ssts[sst_id]);
  auto l1_begin_ptr=
    std::make_shared<ConcactIterator>(std::move(l1_ssts),0);
  
  //最后获得第0层和第1层的二路归并迭代器
  TwoMergeIterator l0_l1_begin{l0_begin_ptr,l1_begin_ptr,0};
  return gen_sst_from_iter(l0_l1_begin,
        TomlConfig::getInstance().getLsmPerMemSizeLimit()*
        TomlConfig::getInstance().getLsmSstLevelRatio(),1);
}





//这个函数的作用是针对第x层和第y层(y==x+1且x>0)的所有sst_id进行二路归并
//然后返回一个数组,记录着新的第y层sst文件
std::vector<std::shared_ptr<SST>>
LSMEngine::full_common_compact(std::vector<size_t>& lx_ids,
      std::vector<size_t>& ly_ids,size_t level_y) 
{
  std::vector<std::shared_ptr<SST>> lx_ssts;
  for(size_t sst_id:lx_ids)  lx_ssts.push_back(ssts[sst_id]);
  auto lx_begin_ptr=
    std::make_shared<ConcactIterator>(std::move(lx_ssts),0);

  std::vector<std::shared_ptr<SST>> ly_ssts;
  for(size_t sst_id:ly_ids)  ly_ssts.push_back(ssts[sst_id]);
  auto ly_begin_ptr=
    std::make_shared<ConcactIterator>(std::move(ly_ssts),0);

  //最后二路归并
  TwoMergeIterator lx_ly_begin{lx_begin_ptr,ly_begin_ptr,0};
  return gen_sst_from_iter(lx_ly_begin,
      LSMEngine::get_sst_size(level_y),level_y);
}





//只会在full_l0_l1_compact函数和full_common_compact函数中被调用
//参数iter的类型必然是TwoMergeIterator(是上面两个函数传递给它的)
//而这个函数就是用来遍历二路归并迭代器,将原先第k层和第k+1层的文件的归并
//结果写入到第k+1层(在此之后第k层和第k+1层原先的sst文件将会在
//full_compact函数中被删除掉)
std::vector<std::shared_ptr<SST>>
LSMEngine::gen_sst_from_iter(BaseIterator& iter,
    size_t target_sst_size,size_t target_level) 
{
  //实现从迭代器构造新的SST

  std::vector<std::shared_ptr<SST>> new_ssts;
  SSTBuilder sst_builder{TomlConfig::getInstance().getLsmBlockSize(),true};
  
  //遍历二路归并迭代器,生成sst文件
  while(!iter.is_end()&&iter.is_valid())
  {
    sst_builder.add((*iter).first,(*iter).second,0);
    ++iter; 
    
    //如果sst大小超出阈值就要生成sst文件持久化了
    if(sst_builder.estimated_size()>=target_sst_size)
    {
      size_t sst_id=next_sst_id++;
      std::string sst_path=get_sst_path(sst_id,target_level);
      auto sst=sst_builder.build(sst_id,sst_path,block_cache);
      new_ssts.push_back(std::move(sst));
      
      //重置sst_builder
      sst_builder=SSTBuilder{TomlConfig::getInstance().getLsmBlockSize(),true};
    }
  }
  
  //最后一个sst文件
  if(sst_builder.estimated_size())
  {
    size_t sst_id=next_sst_id++;
    std::string sst_path=get_sst_path(sst_id,target_level);
    auto sst=sst_builder.build(sst_id,sst_path,block_cache);
    new_ssts.push_back(std::move(sst));
  }
  return new_ssts;
}





size_t LSMEngine::get_sst_size(size_t level) 
{
  if(level==0) 
  {
    return TomlConfig::getInstance().getLsmPerMemSizeLimit();
  } 
  else 
  {
    return TomlConfig::getInstance().getLsmPerMemSizeLimit()*
        static_cast<size_t>(std::pow(
          TomlConfig::getInstance().getLsmSstLevelRatio(),level));
  }
}




void LSMEngine::set_tran_manager(std::shared_ptr<TranManager> tran_manager_) 
{
  tran_manager=tran_manager_;
}













// *********************** LSM ***********************

// LSM的构造函数总的来说就是根据wal文件恢复数据
// 恢复数据基于的是commit成功但是因为奔溃而没有持久化的事务,均从wal文件读出
// 恢复以后就会初始化WAL对象,包括删除所有wal文件和启动clean线程
LSM::LSM(std::string path)
:engine(std::make_shared<LSMEngine>(path))
,tran_manager_(std::make_shared<TranManager>(path)) 
{
  //控制WAL重放与组件的初始化

  //相互设置一下,利用std::weak_ptr避免循环引用
  tran_manager_->set_engine(engine);
  engine->set_tran_manager(tran_manager_);

  //开始恢复
  const auto recover_map=tran_manager_->check_recover();
  for(const auto [tranc_id,record_vec]:recover_map)
  {
    //recover_map中其实也不完全都是有用的事务id
    //里面有可能会包含commit成功并且也持久化成功的事务id
    //这种事务id是一定会被记录到tran_manager的flushedTrancIds_中的
    
    //而我们只需要恢复commit成功但因为崩溃而没有持久化的事务id
    if(tran_manager_->get_flushed_tranc_ids().count(tranc_id))
    {
      continue;
    }    

    //读取所有记录,针对put和delete两种类型的记录去恢复数据
    for(const auto& record:record_vec)
    {
      if(record.getOperationType()==OperationType::PUT)
      {
        engine->put(record.getKey(),record.getValue(),tranc_id);
      }
      else if(record.getOperationType()==OperationType::DELETE)
      {
        engine->remove(record.getKey(),tranc_id);
      }
    }
  }

  //删除所有wal文件并启动clean线程
  tran_manager_->init_new_wal();
}




//LSM析构函数中会调用flush_all函数保证memtable中的数据不丢失
//flush函数内部也会让tran_manager_记录哪些事务id已经提交成功并持久化了
LSM::~LSM() 
{
  flush_all();
}





std::optional<std::string> LSM::get(const std::string& key,bool tranc_off) 
{
  auto tranc_id=tranc_off?0:tran_manager_->getNextTransactionId();
  auto res=engine->get(key,tranc_id);
  if(res.has_value())  return res.value().first;
  return std::nullopt;
}



std::vector<std::pair<std::string,std::optional<std::string>>>
LSM::get_batch(const std::vector<std::string>& keys) 
{
  // 1. 获取事务ID
  auto tranc_id=tran_manager_->getNextTransactionId();

  // 2. 调用engine的批量查询接口
  auto batch_results=engine->get_batch(keys,tranc_id);

  // 3. 构造最终结果
  std::vector<std::pair<std::string,std::optional<std::string>>> results;
  for (const auto& [key,value]:batch_results) 
  {
    if(value.has_value()) 
    {
      results.emplace_back(key,value->first); // 提取值部分
    } 
    else 
    {
      results.emplace_back(key,std::nullopt); // 键不存在
    }
  }
  return results;
}



void LSM::put(const std::string& key,const std::string& value,
    bool tranc_off) 
{
  auto tranc_id=tranc_off?0:tran_manager_->getNextTransactionId();
  engine->put(key,value,tranc_id);
}



void LSM::put_batch(
    const std::vector<std::pair<std::string, std::string>>& kvs) 
{
  auto tranc_id=tran_manager_->getNextTransactionId();
  engine->put_batch(kvs,tranc_id);
}



void LSM::remove(const std::string& key) 
{
  auto tranc_id=tran_manager_->getNextTransactionId();
  engine->remove(key, tranc_id);
}



void LSM::remove_batch(const std::vector<std::string>& keys) 
{
  auto tranc_id=tran_manager_->getNextTransactionId();
  engine->remove_batch(keys, tranc_id);
}


void LSM::clear() 
{ 
  engine->clear(); 
}


void LSM::flush() 
{ 
  engine->flush(); 
}



//memtable中的数据统统全部刷到sst
//LSM的析构函数会调用它已确保memtable中的数据绝不丢失
void LSM::flush_all()
{
  while(engine->memtable.get_total_size()>0)  engine->flush();
}



LSM::LSMIterator LSM::begin(uint64_t tranc_id) 
{
  return engine->begin(tranc_id);
}



LSM::LSMIterator LSM::end()
{ 
  return engine->end(); 
}



std::optional<std::pair<TwoMergeIterator,TwoMergeIterator>>
LSM::lsm_iters_monotony_predicate(uint64_t tranc_id,
  std::function<int(const std::string&)> predicate) 
{
  return engine->lsm_iters_monotony_predicate(tranc_id,predicate);
}



// 开启一个事务
std::shared_ptr<TranContext>
LSM::begin_tran(const IsolationLevel& isolation_level) 
{
  return tran_manager_->new_tranc(isolation_level);
}



void LSM::set_log_level(const std::string& level) 
{ 
  reset_log_level(level); 
}
} // namespace tiny_lsm

