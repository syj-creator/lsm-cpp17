#include "../../include/block/block.h"
#include "../../include/block/block_iterator.h"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>




namespace tiny_lsm {
Block::Block(size_t capacity_)
:capacity(capacity_) 
{}




//编码单个类实例形成一段字节数组,主要分为3个步骤
//1:写入数据部分(实际上就是data数组,刚好是以1B为单位)
//2:写入offset信息部分(实际就是offsets数组,每个offset固定长度2B)
//3:写入额外信息:键值对数量,占用长度固定为2B
//最后说明下:这里并不会为哈希值编码,sstBuilder的finish_block函数那里才会
std::vector<uint8_t> Block::encode() 
{ 
  size_t total_bytes=data.size()*sizeof(uint8_t)+
        offsets.size()*sizeof(uint16_t)+sizeof(uint16_t);
  std::vector<uint8_t> encoded(total_bytes);

  //先编码 block中的键值对部分
  ::memcpy(encoded.data(),data.data(),data.size()*sizeof(uint8_t));
  size_t offset_pos=data.size()*sizeof(uint8_t);

  //再编码 block中的偏移信息部分
  ::memcpy(encoded.data()+offset_pos,offsets.data(),
        offsets.size()*sizeof(uint16_t));
  offset_pos+=offsets.size()*sizeof(uint16_t);

  //然后编码 额外信息:键值对的数量
  uint16_t entry_num=offsets.size();
  ::memcpy(encoded.data()+offset_pos,&entry_num,sizeof(uint16_t));
  return encoded;
}





//decode函数实际上是个工厂函数,解码字节数组形成类实例
//造出的Block对象数据都是根据参数encoded序列化出来的
std::shared_ptr<Block> Block::decode(
    const std::vector<uint8_t>& encoded,bool with_hash) 
{
  if(encoded.size()<sizeof(uint16_t))
  {
    throw std::runtime_error("Encoded data too small");
  }

  //先解码 键值对的数量
  //这个时候的offset_pos表示的是entry_num的偏移位置
  //如何with_hash为true则必须校验哈希值是否正确
  size_t offset_pos=encoded.size()-sizeof(uint16_t);
  if(with_hash)  
  {
    offset_pos-=sizeof(uint32_t);
    size_t hash_pos=encoded.size()-sizeof(uint32_t);
    uint32_t hash_val;
    ::memcpy(&hash_val,encoded.data()+hash_pos,sizeof(uint32_t));
    uint32_t compute_hash=std::hash<std::string_view>{}(
        std::string_view{reinterpret_cast<const char*>(
          encoded.data()),encoded.size()-sizeof(uint32_t)});
    if(compute_hash!=hash_val)
    {
      throw std::runtime_error("Block hash verification failed");
    }
  }

  //获得 键值对的数量
  uint16_t entry_num;
  ::memcpy(&entry_num,encoded.data()+offset_pos,sizeof(uint16_t));
  
  //验证一下数据大小
  if(encoded.size()<(entry_num+1)*sizeof(uint16_t)) 
  {
    throw std::runtime_error("Invalid encoded data size");
  }

  //这一阶段解码 偏移量信息(读取偏移数组)
  //这时候的offset_pos表示的是 偏移信息部分 的起始位置
  auto block=std::make_shared<Block>();
  block->offsets.resize(entry_num);
  offset_pos-=entry_num*sizeof(uint16_t);
  ::memcpy(block->offsets.data(),
        encoded.data()+offset_pos,entry_num*sizeof(uint16_t));
  
  //最后一阶段就是解码 键值对部分 
  //offset_pos不用再改变,因为已经表达了block中 键值对部分 字节量的意思
  block->data.reserve(offset_pos);
  block->data.assign(encoded.begin(),encoded.begin()+offset_pos);
  return block;
}





std::string Block::get_first_key() 
{
  if(data.empty()||offsets.empty())  return "";

  // 读取第一个key的长度(前2字节)
  uint16_t key_len;
  memcpy(&key_len,data.data(),sizeof(uint16_t));

  // 读取key
  std::string key{reinterpret_cast<char*>(data.data()+sizeof(uint16_t)),
                  key_len};
  return key;
}



size_t Block::get_offset_at(size_t idx)const 
{
  if(idx>offsets.size()) 
  {
    throw std::runtime_error("idx out of offsets range");
  }
  return offsets[idx];
}



//这个函数主要由sstable_builder对象直接调用,由memtable对象间接调用
//一般来说不会要求强制写入(force_write为false)
//但是如果存在相同的key,那必须在同一个block中,就需要强制写入了
bool Block::add_entry(const std::string& key,const std::string& value,
            uint64_t tranc_id,bool force_write) 
{
  //添加一个键值对到block中
  //返回值说明为true,表示成功添加
  //否则说明block已满,拒绝此次添加
 

  //不强制写的时候如果发现新加kv后,block的需求量超过了capacity就拒绝加入
  //1:目前已有的数据量
  //2:新增后的Entry大小(key.size()+value.size()+2B+2B+8B)
  //3:新增的偏移量大小(固定长度2B)

  if(!force_write&&cur_size()+key.size()+value.size()+
      sizeof(uint16_t)*3+sizeof(uint64_t)>capacity&&offsets.size())
  {
    return false;
  }
  
  //写入新Entry的偏移量
  uint16_t old_size=data.size();
  offsets.push_back(old_size);

  //给data扩容
  size_t entry_size=key.size()+value.size()+
      sizeof(uint16_t)*2+sizeof(uint64_t);
  data.resize(entry_size+old_size);

  //先写入key_len
  uint16_t key_len=key.size();
  ::memcpy(data.data()+old_size,&key_len,sizeof(uint16_t));
  
  //再写入key本身
  size_t cur_offset=old_size+sizeof(uint16_t);
  ::memcpy(data.data()+cur_offset,key.c_str(),key_len);
  cur_offset+=key_len;

  //再写入vel_len
  uint16_t val_len=value.size();
  ::memcpy(data.data()+cur_offset,&val_len,sizeof(uint16_t));
  cur_offset+=sizeof(uint16_t);

  //再写入val本身
  ::memcpy(data.data()+cur_offset,value.c_str(),val_len);
  cur_offset+=val_len;
  
  //最后再写入tranc_id
  ::memcpy(data.data()+cur_offset,&tranc_id,sizeof(uint64_t));
  return true;
}





//从指定偏移量获取entry的key
std::string Block::get_key_at(size_t offset)const 
{  
  uint16_t key_len;
  ::memcpy(&key_len,data.data()+offset,sizeof(uint16_t));
  return std::string{reinterpret_cast<const char*>(
      data.data()+offset+sizeof(uint16_t)),key_len};
}




//从指定偏移量获取entry的value
std::string Block::get_value_at(size_t offset)const 
{
  uint16_t key_len;  
  ::memcpy(&key_len,data.data()+offset,sizeof(uint16_t));
  uint16_t val_len;
  size_t val_len_pos=offset+sizeof(uint16_t)+key_len;
  ::memcpy(&val_len,data.data()+val_len_pos,sizeof(uint16_t));
  return std::string{reinterpret_cast<const char*>(
      data.data()+val_len_pos+sizeof(uint16_t)),val_len};
}



//从指定偏移量获取entry的tranc_id
uint64_t Block::get_tranc_id_at(size_t offset)const 
{ 
  uint16_t key_len;  
  ::memcpy(&key_len,data.data()+offset,sizeof(uint16_t));
  uint16_t val_len;
  size_t val_len_pos=offset+sizeof(uint16_t)+key_len;
  ::memcpy(&val_len,data.data()+val_len_pos,sizeof(uint16_t));
  size_t tranc_id_pos=val_len_pos+sizeof(uint16_t)+val_len;
  uint64_t tranc_id;
  ::memcpy(&tranc_id,data.data()+tranc_id_pos,sizeof(uint64_t));
  return tranc_id;
}





//比较指定偏移量处的key与目标key
int Block::compare_key_at(
    size_t offset,const std::string& target)const 
{
  std::string key=get_key_at(offset);
  return key.compare(target);
}




bool Block::is_same_key(
    size_t idx,const std::string& target_key)const 
{
  if(idx>=offsets.size())  return false; // 索引超出范围
  return get_key_at(offsets[idx])==target_key;
}




// 使用二分查找获取value
// 要求在插入数据时有序插入
std::optional<std::string> Block::get_value_binary(
    const std::string& key,uint64_t tranc_id) 
{
  auto idx=get_idx_binary(key,tranc_id);
  if(!idx.has_value())  return std::nullopt;
  return get_value_at(offsets[*idx]);
}





//给定一个key,找到它在offsets中的下标位置
//其实就是回答:给定的key是这个块中第几个key
std::optional<size_t> Block::get_idx_binary(
    const std::string& key,uint64_t tranc_id) 
{
  //使用二分查找获取key对应的索引

  if(offsets.empty())  return std::nullopt;

  //先找到一个idx,offsets[idx]中是第一个>=key的
  int left=0,right=offsets.size()-1;
  while(left<right)
  {
    int mid=left+right>>1;
    int cmp=compare_key_at(offsets[mid],key);
    if(cmp>=0)  right=mid; 
    else  left=mid+1;
  }

  //最后再单独判断最终找到的位置是否真的有Key,当然还要考虑事务
  int cmp=compare_key_at(offsets[right],key);
  if(cmp==0)
  {
    auto res=adjust_idx_by_tranc_id(right,tranc_id);
    if(res!=-1)  return res;
  }
  return std::nullopt;
}




//相同的key连续分布,且相同的key的事务id从大到小排布
//这个函数的逻辑是找到最接近tranc_id的键值对的索引位置
int Block::adjust_idx_by_tranc_id(size_t idx,uint64_t tranc_id) 
{  
  //根据上面的函数,我传进来的idx是可以保证offsets[idx]含目标key的
  //而且是满足第一个含key的idx,也就是说这里的事务已经是尽可能最大的了

  //没有开启事务,那么直接返回事务id最大的也就是当前指向的这个idx
  if(tranc_id==0)  return idx;
  
  //然后就是开启事务的情况下
  //如果idx这里读出的tranc_id>给定的tranc_id也就是事务不可见
  //那就要尽量往右移动,因为越后面tranc_id就越小,当然要保证key相同
  std::string target_key=get_key_at(offsets[idx]);
  while(idx<offsets.size())
  {
    uint64_t cur_tranc_id=get_tranc_id_at(offsets[idx]);
    std::string cur_key=get_key_at(offsets[idx]);
    if(cur_key!=target_key)  break;
    if(cur_tranc_id<=tranc_id)  return idx;
    idx++;
  }
  return -1;
}




//获取前缀匹配的区间迭代器
std::optional<
    std::pair<std::shared_ptr<BlockIterator>,std::shared_ptr<BlockIterator>>>
Block::iters_preffix(uint64_t tranc_id,const std::string& preffix) 
{
  auto func=[&preffix](const std::string& key) 
  {
    return -key.compare(0,preffix.size(),preffix);
  };
  return get_monotony_predicate_iters(tranc_id,func);
}





// 返回第一个满足谓词的位置和最后一个满足谓词的位置
// 如果不存在, 范围nullptr
// 谓词作用于key, 且保证满足谓词的结果只在一段连续的区间内, 例如前缀匹配的谓词
// 返回的区间是闭区间, 开区间需要手动对返回值自增
// predicate返回值:
//   0: 满足谓词
//   >0:不满足谓词,需要向右移动
//   <0:不满足谓词,需要向左移动
std::optional<
    std::pair<std::shared_ptr<BlockIterator>,std::shared_ptr<BlockIterator>>>
Block::get_monotony_predicate_iters(
    uint64_t tranc_id,std::function<int(const std::string&)> predicate) 
{
  //Block这里使用二分查找获取满足谓词的区间迭代器

  //先找到谓词<=0的第一个位置
  int left=0,right=offsets.size()-1;
  while(left<right)
  {
    int mid=left+right>>1;
    std::string cur_key=get_key_at(offsets[mid]);
    int cmp=predicate(cur_key);
    if(cmp<=0)  right=mid;
    else  left=mid+1;
  }
  if(predicate(get_key_at(offsets[right]))!=0)  return std::nullopt;
  int first=right;

  //再找谓词>=0的最后一个位置
  left=0,right=offsets.size()-1;
  while(left<right)
  {
    int mid=left+right+1>>1;
    std::string cur_key=get_key_at(offsets[mid]);
    int cmp=predicate(cur_key);
    if(cmp>=0)  left=mid;
    else  right=mid-1;
  }
  auto begin_iter=std::make_shared<BlockIterator>
        (shared_from_this(),first,tranc_id);
  auto end_iter=std::make_shared<BlockIterator>
        (shared_from_this(),right+1,tranc_id);  
  return std::make_pair(begin_iter,end_iter);
}




//在offset处获取Entry(调用了get_key_at,get_value_at和get_tranc_id_at)
Block::Entry Block::get_entry_at(size_t offset)const 
{
  Entry entry;
  entry.key = get_key_at(offset);
  entry.value = get_value_at(offset);
  entry.tranc_id = get_tranc_id_at(offset);
  return entry;
}


//获取的是block当前存储的键值对数量
size_t Block::size()const 
{ 
  return offsets.size(); 
}


//获取的是block当前存储数据的占用字节大小
//包括 键值对部分(实际数据)+偏移量信息(偏移数组)+2B的键值对的数量
//这里还是没有4B的哈希值
size_t Block::cur_size() const 
{
  return data.size()+offsets.size()*sizeof(uint16_t)+sizeof(uint16_t);
}



bool Block::is_empty()const 
{ 
  return offsets.empty(); 
}





BlockIterator Block::begin(uint64_t tranc_id) 
{
  return BlockIterator{shared_from_this(),0,tranc_id};
}




BlockIterator Block::end() 
{
  return BlockIterator{shared_from_this(),offsets.size(),0};
}
} // namespace tiny_lsm






















