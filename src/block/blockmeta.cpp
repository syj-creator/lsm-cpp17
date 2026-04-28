#include "../../include/block/blockmeta.h"
#include <cstring>
#include <functional>
#include <stdexcept>

namespace tiny_lsm {
BlockMeta::BlockMeta()
:offset(0),first_key(""),last_key("") 
{}



BlockMeta::BlockMeta(size_t offset_,const std::string& first_key_,
      const std::string& last_key_)
:offset(offset_),first_key(first_key_),last_key(last_key_) 
{}




//meta_entries顾名思义就是BlockMeta数组,编码函数根据它进行序列化
//metadata传进来的时候是空的,这个函数就需要填充它(其实相当于返回值)
void BlockMeta::encode_meta_to_slice(std::vector<BlockMeta>& meta_entries,
        std::vector<uint8_t>& metadata) 
{
  //将内存中所有`Block`的元数据编码为二进制字节数组  
  //编码结果是由以下部分组成
  //1.num_entries(固定长度32B)
  //2.num_entries个MetaEntry
  //3.Hash值(固定长度4B)

  uint32_t num_entries=meta_entries.size();
  size_t total_size=sizeof(uint32_t);
  
  //计算num_entries个MetaEntry的总大小
  for(const auto& meta:meta_entries)
  {
    total_size+=sizeof(uint32_t)+sizeof(uint16_t)+
      meta.first_key.size()+sizeof(uint16_t)+meta.last_key.size();
  }

  //最终计算出总的大小
  total_size+=sizeof(uint32_t);
  metadata.resize(total_size);

  //先编码num_entries本身
  uint8_t* start=metadata.data();
  ::memcpy(start,&num_entries,sizeof(uint32_t)); 
  start+=sizeof(uint32_t);

  //再编码num_entries个MetaEntry
  for(const auto& meta:meta_entries)
  {
    uint32_t offset=static_cast<uint32_t>(meta.offset);
    std::string first_key=meta.first_key;
    std::string last_key=meta.last_key;

    //编码offset部分
    ::memcpy(start,&offset,sizeof(uint32_t));
    start+=sizeof(uint32_t);

    //编码first_key_len
    uint16_t first_key_len=first_key.size();
    ::memcpy(start,&first_key_len,sizeof(uint16_t));
    start+=sizeof(uint16_t);

    //编码first_key本身
    ::memcpy(start,first_key.c_str(),first_key_len);
    start+=first_key_len;

    //编码last_key_len
    uint16_t last_key_len=last_key.size();
    ::memcpy(start,&last_key_len,sizeof(uint16_t));
    start+=sizeof(uint16_t);

    //编码last_key本身
    ::memcpy(start,last_key.c_str(),last_key_len);
    start+=last_key_len;
  }

  //最后编码Hash部分
  size_t len=(start-metadata.data())-sizeof(uint32_t);
  uint32_t hash=std::hash<std::string_view>{}(
      std::string_view{reinterpret_cast<const char*>(
        metadata.data()+sizeof(uint32_t)),len});
  ::memcpy(start,&hash,sizeof(uint32_t));
}



//解码函数把metadata字节数组反序列化到返回值的数组中
//返回值自然就是元素为BlockMeta的数组
std::vector<BlockMeta>
BlockMeta::decode_meta_from_slice(const std::vector<uint8_t>& metadata) 
{
  //将二进制字节数组解码为内存中的`Block`元数据

  if(metadata.size()<sizeof(uint32_t)*2)
  {
    //至少也要有meta_entries和Hash这两个部分
    throw std::runtime_error("Invalid metadata size");
  }

  std::vector<BlockMeta> meta_entries;
  const uint8_t* start=metadata.data();
  
  //先解码出num_entries
  uint32_t num_entries;
  ::memcpy(&num_entries,start,sizeof(uint32_t));
  start+=sizeof(uint32_t);

  //然后解码num_entries个MetaEntry
  for(uint32_t i=0;i<num_entries;i++)
  {
    //先解码offset
    uint32_t offset;
    ::memcpy(&offset,start,sizeof(uint32_t));
    start+=sizeof(uint32_t);

    //解码first_key_len
    uint16_t first_key_len;
    ::memcpy(&first_key_len,start,sizeof(uint16_t));
    start+=sizeof(uint16_t);

    //再解码first_key本身
    std::string first_key;
    first_key.assign(reinterpret_cast<const char*>(start),first_key_len);
    start+=first_key_len;

    //再解码last_key_len
    uint16_t last_key_len;
    ::memcpy(&last_key_len,start,sizeof(uint16_t));
    start+=sizeof(uint16_t);

    //最后解码last_key本身
    std::string last_key;
    last_key.assign(reinterpret_cast<const char*>(start),last_key_len);
    start+=last_key_len;

    //直接在meta_entries中构造BlockMeta对象
    meta_entries.emplace_back(offset,first_key,last_key);
  }
  
  //验证哈希
  uint32_t stored_hash;
  ::memcpy(&stored_hash,start,sizeof(uint32_t));
  size_t len=start-metadata.data()-sizeof(uint32_t);
  uint32_t computed_hash=std::hash<std::string_view>{}(
    std::string_view{reinterpret_cast<const char*>(
      metadata.data()+sizeof(uint32_t)),len});
  if(stored_hash != computed_hash) 
  {
    throw std::runtime_error("Metadata hash mismatch");
  }

  return meta_entries;
}
} // namespace tiny_lsm