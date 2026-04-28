#include "../../include/sst/sst.h"
#include "../../include/config/config.h"
#include "../../include/consts.h"
#include "../../include/sst/sst_iterator.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <stdexcept>



namespace tiny_lsm {


// **************************************************
// SST
// **************************************************


//这是个工厂函数,根据给定的file读出对应的sst对象(其实就是解码/反序列化)
std::shared_ptr<SST> SST::open(size_t sst_id,FileObj file,
        std::shared_ptr<BlockCache> block_cache) 
{
  //打开一个SST文件,返回一个描述类

  //文件大小至少也要包括最后的额外信息(布隆过滤器和元数据的偏移量,最大最小事务id)
  if(file.size()<sizeof(uint32_t)*2+sizeof(uint64_t)*2)
  {
    throw std::runtime_error("Invalid SST file: too small");
  }

  //最终需要返回的sst对象
  auto sst=std::make_shared<SST>();
   
  //读取最大事务id
  size_t cur_offset=file.size()-sizeof(uint64_t);
  auto max_tranc_id=file.read_to_slice(cur_offset,sizeof(uint64_t));
  ::memcpy(&sst->max_tranc_id_,max_tranc_id.data(),sizeof(uint64_t));
  
  //读取最小事务id
  cur_offset-=sizeof(uint64_t);
  auto min_tranc_id=file.read_to_slice(cur_offset,sizeof(uint64_t));
  ::memcpy(&sst->min_tranc_id_,min_tranc_id.data(),sizeof(uint64_t));
  
  //读取布隆过滤器偏移量
  cur_offset-=sizeof(uint32_t);
  auto bloom_offset=file.read_to_slice(cur_offset,sizeof(uint32_t));
  ::memcpy(&sst->bloom_offset,bloom_offset.data(),sizeof(uint32_t));

  //读取元数据偏移量
  cur_offset-=sizeof(uint32_t);
  auto meta_offset=file.read_to_slice(cur_offset,sizeof(uint32_t));
  ::memcpy(&sst->meta_block_offset,meta_offset.data(),sizeof(uint32_t));

  //获取布隆过滤器
  if(sst->bloom_offset<cur_offset)
  {
    uint32_t bloom_size=cur_offset-sst->bloom_offset;
    cur_offset=sst->bloom_offset;
    auto bloom_bytes=file.read_to_slice(cur_offset,bloom_size);
    auto bf=BloomFilter::decode(bloom_bytes);
    sst->bloom_filter=std::make_shared<BloomFilter>(std::move(bf));
  }

  //读取元信息
  uint32_t meta_size=cur_offset-sst->meta_block_offset;
  cur_offset=sst->meta_block_offset;
  auto meta_bytes=file.read_to_slice(cur_offset,meta_size);
  sst->meta_entries=BlockMeta::decode_meta_from_slice(meta_bytes);
  
  //最后设置一下sst的first_key和last_key
  if(sst->meta_entries.size())
  {
    sst->first_key=sst->meta_entries.front().first_key;
    sst->last_key=sst->meta_entries.back().last_key;
  }
  
  sst->sst_id=sst_id;
  sst->file=std::move(file);
  sst->block_cache=std::move(block_cache);
  return sst;
}



void SST::del_sst() 
{ 
  file.del_file();
}



std::shared_ptr<SST> SST::create_sst_with_meta_only(
    size_t sst_id,size_t file_size,const std::string &first_key,
    const std::string &last_key,std::shared_ptr<BlockCache> block_cache) 
{
  auto sst=std::make_shared<SST>();
  sst->file.set_size(file_size);
  sst->sst_id=sst_id;
  sst->first_key=first_key;
  sst->last_key=last_key;
  sst->meta_block_offset=0;
  sst->block_cache=block_cache;
  return sst;
}



//根据block_idx去读出对应的block
std::shared_ptr<Block> SST::read_block(size_t block_idx) 
{  
  if(block_idx>=meta_entries.size())
  {
    throw std::out_of_range("Block index out of range");
  }

  //先在缓存中查找是否存在
  if(block_cache)
  {
    auto res=block_cache->get(sst_id,block_idx);
    if(res)  return res;
  }
  else  throw std::runtime_error("Block cache not set");

  //根据元信息数组中的偏移量去查找
  const auto& meta=meta_entries[block_idx];
  size_t block_offset=meta.offset;
  size_t block_size=0;
  if(block_idx<meta_entries.size()-1)  
  {
    block_size=meta_entries[block_idx+1].offset-block_offset;
  }
  else  block_size=meta_block_offset-block_offset;  
  auto block_bytes=file.read_to_slice(block_offset,block_size);
  auto res=Block::decode(block_bytes,true);

  //再在缓存中插入
  block_cache->put(sst_id,block_idx,res);
  return res;
}



//给定一个key,返回其所属的block的索引,没有找到就返回-1
size_t SST::find_block_idx(const std::string& key) 
{
  //先在布隆过滤器判断key是否不在,不在就直接返回-1
  if(bloom_filter&&!bloom_filter->possibly_contains(key))  return -1;
  
  //开始二分查找
  size_t left=0,right=meta_entries.size()-1;
  while(left<right)
  {
    auto mid=left+right+1>>1;
    if(meta_entries[mid].first_key<=key)  left=mid;
    else  right=mid-1;
  }
  if(meta_entries[right].first_key<=key&&
      meta_entries[right].last_key>=key)
  {
    return right;
  }
  return -1;
}



SstIterator SST::get(const std::string& key,uint64_t tranc_id) 
{
  //根据查询`key`返回一个迭代器
  //如果`key`不存在, 返回一个无效的迭代器即可
  
  if(key<first_key||key>last_key)  return end();
  return SstIterator{shared_from_this(),key,tranc_id};
}


SstIterator SST::begin(uint64_t tranc_id) 
{  
  return SstIterator{shared_from_this(),tranc_id};
}



SstIterator SST::end() 
{  
  SstIterator end_iter{shared_from_this(),0};
  end_iter.set_block_idx(num_blocks());
  end_iter.set_block_it(nullptr);
  return end_iter;
}





size_t SST::num_blocks()const 
{ 
  return meta_entries.size(); 
}



std::string SST::get_first_key()const 
{ 
  return first_key; 
}




std::string SST::get_last_key()const 
{ 
  return last_key; 
}




size_t SST::sst_size()const 
{ 
  return file.size(); 
}




size_t SST::get_sst_id()const 
{ 
  return sst_id; 
}




std::pair<uint64_t, uint64_t> SST::get_tranc_id_range()const 
{
  return std::make_pair(min_tranc_id_,max_tranc_id_);
}












// **************************************************
// SSTBuilder
// **************************************************

SSTBuilder::SSTBuilder(size_t block_size,bool has_bloom) 
:block(block_size) 
{
  // 初始化第一个block
  if(has_bloom) 
  {
    bloom_filter=std::make_shared<BloomFilter>(
        TomlConfig::getInstance().getBloomFilterExpectedSize(),
        TomlConfig::getInstance().getBloomFilterExpectedErrorRate());
  }
  meta_entries.clear();
  data.clear();
  first_key.clear();
  last_key.clear();
}




//这个函数本质就是调用Block的add_entry方法将新增的键值对信息序列化
//存入Block中.如果发现Block中的数据量超过限制就会调用Finish_block
//方法,这个方法负责把当前Block数据全部存入data数组,然后meta_entries
//数组也去记录相应的元信息
void SSTBuilder::add(const std::string& key,const std::string& value,
          uint64_t tranc_id) 
{
  //添加键值对

  if(first_key.empty())  first_key=key;

  //别忘了让布隆过滤器也记录一下新加入的key
  if(bloom_filter)  bloom_filter->add(key);

  min_tranc_id_=std::min(min_tranc_id_,tranc_id);
  max_tranc_id_=std::max(max_tranc_id_,tranc_id);

  //如果当前key和上一个key相同那就必须在同一个block,因此必须强制写
  bool force_write=(key==last_key);
  if(block.add_entry(key,value,tranc_id,force_write))
  {
    last_key=key;
    return;
  }
    
  //如果block.add_entry()返回false说明不仅不强制写而且block的数据满了
  //那就必须把当前的block数据保存到data再清空然后再保存一下当前block的
  //元信息到meta_entries中,以上工作全部交给finish_block函数实现
  finish_block();
  //刚刚没加成功,现在补加到新的block中
  block.add_entry(key,value,tranc_id,false);  
  first_key=last_key=key;
}





//当add函数发现当前的block容量超出阈值时,需要将其编码到data数组中
//并清空当前的block,然后meta_entries记录相应块的元信息
void SSTBuilder::finish_block() 
{
  //构建块
 
  //利用移动操作清空当前块
  auto old_block=std::move(block);
  auto encoded=old_block.encode();

  //记录元信息
  meta_entries.emplace_back(data.size(),first_key,last_key);

  //终于在这里计算block的哈希值了(固定长度4B)
  auto block_hash=std::hash<std::string_view>{}(
    std::string_view{reinterpret_cast<const char*>(
        encoded.data()),encoded.size()});

  //真正的保存old_block中的数据以及哈希值(也算作编码一部分了)
  data.reserve(data.size()+encoded.size()+sizeof(uint32_t));
  data.insert(data.end(),encoded.begin(),encoded.end());
  data.resize(data.size()+sizeof(uint32_t));
  ::memcpy(data.data()+data.size()-sizeof(uint32_t),&block_hash,sizeof(uint32_t));
}




//build函数是SSTBuilder对象最重要的一个函数,这里先说明一下它的功能
//它会完全的把一整个sst格式完整编码出来,并写入磁盘成为一个sst文件(此时
//真正进行了数据持久化).最后它会返回一个sst对象,这个sst对象也算是个文件
//句柄,因为它可以通过内部的file对象打开和关闭sst文件.

//在memtable对象发现大小超过阈值就会将最老的冻结跳表中的数据全部取出来,
//并调用SSTBuilder的add方法将它们序列化到block.紧接着就调用build方法
//将数据全部持久化
std::shared_ptr<SST>
SSTBuilder::build(size_t sst_id,const std::string& path,
        std::shared_ptr<BlockCache> block_cache) 
{
  //构建一个SST

  //最后一个block
  if(block.size())  finish_block();

  if(meta_entries.empty())
  {
    throw std::runtime_error("Cannot build empty SST");
  }

  //编码sst格式中的元信息部分
  std::vector<uint8_t> metadata;
  BlockMeta::encode_meta_to_slice(meta_entries,metadata);
  //计算元信息的偏移量
  uint32_t meta_offset=data.size();

  //构建完整的文件
  std::vector<uint8_t> file_content=std::move(data);  //数据块部分
  //元数据部分
  file_content.insert(file_content.end(),metadata.begin(),metadata.end()); 
  
  //如果有布隆过滤器,那它也成为编码的一部分
  //布隆过滤器是判断整个sst文件中有没有某个键值,而不是针对某个块
  uint32_t bloom_offset=file_content.size();
  if(bloom_filter)
  {
    auto bf_data=bloom_filter->encode();
    file_content.insert(file_content.end(),bf_data.begin(),bf_data.end());
  }
  
  //额外数据包含:
  //1.元数据偏移量(4B)
  //2.布隆过滤器偏移量(4B)
  //3.min_tranc_id(8B)
  //4.max_tranc_id(8B)
  auto cur_offset=file_content.size();
  auto extra_len=sizeof(uint32_t)*2+sizeof(uint64_t)*2;
  file_content.resize(file_content.size()+extra_len);
  
  //编码元数据偏移量
  ::memcpy(file_content.data()+cur_offset,&meta_offset,sizeof(uint32_t));
  cur_offset+=sizeof(uint32_t);

  //编码布隆过滤器偏移量
  ::memcpy(file_content.data()+cur_offset,&bloom_offset,sizeof(uint32_t));
  cur_offset+=sizeof(uint32_t);
  
  //编码最小和最大事务id
  ::memcpy(file_content.data()+cur_offset,&min_tranc_id_,sizeof(uint64_t));
  cur_offset+=sizeof(uint64_t);
  ::memcpy(file_content.data()+cur_offset,&max_tranc_id_,sizeof(uint64_t));
  
  //创建文件并写入,这一步就是真正的持久化
  FileObj file=FileObj::create_and_write(path,file_content);

  //最后还要生成sst对象,也就是sst文件的句柄,用来操控sst文件
  auto res=std::make_shared<SST>();
  res->file=std::move(file);
  res->sst_id=sst_id;
  res->first_key=meta_entries.front().first_key;
  res->last_key=meta_entries.back().last_key;
  res->meta_entries=std::move(meta_entries);
  res->meta_block_offset=meta_offset;
  res->bloom_offset=bloom_offset;
  res->block_cache=std::move(block_cache);
  res->bloom_filter=std::move(bloom_filter);
  res->min_tranc_id_=min_tranc_id_;
  res->max_tranc_id_=max_tranc_id_;
  return res;
}


//估计大小,实际上计算的是当前data数组大小
size_t SSTBuilder::estimated_size()const 
{ 
  return data.size(); 
}
}// namespace tiny_lsm
