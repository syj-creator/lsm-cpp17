#include "../..//include/utils/bloom_filter.h"
#include <cstring>
#include <functional>
#include <iostream>
#include <numeric>
#include <string>

namespace tiny_lsm {
  

//初始化布隆过滤器
// expected_elements:预期插入的元素数量
// false_positive_rate:允许的假阳性率
BloomFilter::BloomFilter(size_t expected_elements,double false_positive_rate)
:expected_elements_(expected_elements),
false_positive_rate_(false_positive_rate) 
{
  //初始化数组长度

  double m=-static_cast<double>(expected_elements)*
        std::log(false_positive_rate)/std::pow(std::log(2),2);

  num_bits_=static_cast<size_t>(std::ceil(m));

  num_hashes_=static_cast<size_t>(
        std::ceil(m/expected_elements*std::log(2)));

  // 初始化位数组
  bits_.resize(num_bits_,false);
}



void BloomFilter::add(const std::string& key) 
{
  //添加一个记录到布隆过滤器中

  for(int i=0;i<num_hashes_;i++)  bits_[hash(key,i)]=true;
}



//  如果key可能存在于布隆过滤器中，返回true；否则返回false
bool BloomFilter::possibly_contains(const std::string& key)const 
{
  //检查一个记录是否可能存在于布隆过滤器中

  for(int i=0;i<num_hashes_;i++)
  {
    if(!bits_[hash(key,i)])  return false;
  }
  return true;
}



// 清空布隆过滤器
void BloomFilter::clear() 
{ 
  bits_.assign(bits_.size(),false); 
}



size_t BloomFilter::hash1(const std::string& key)const 
{
  std::hash<std::string> hasher;
  return hasher(key);
}



size_t BloomFilter::hash2(const std::string& key)const 
{
  std::hash<std::string> hasher;
  return hasher(key+"salt");
}



//计算哈希值
size_t BloomFilter::hash(const std::string& key,size_t idx)const 
{
  // idx标识这是第几个哈希函数
  // 需要按照某些方式,从hash1和hash2中组合成新的哈希函数

  auto h1=hash1(key);
  auto h2=hash2(key);
  return (h1*idx+h2)%num_bits_;
}




//编码布隆过滤器为 std::vector<uint8_t>
//这里就把布隆过滤器的5个数据成员全部编码了
//前面4个数据成员都是固定的,都是占用8B的大小
std::vector<uint8_t> BloomFilter::encode() 
{
  std::vector<uint8_t> encoded;
  
  //先编码expected_elements_
  encoded.insert(encoded.end(),reinterpret_cast<const uint8_t*>
      (&expected_elements_),reinterpret_cast<const uint8_t*>
      (&expected_elements_)+sizeof(expected_elements_));
  
  //再编码false_positive_rate_
  encoded.insert(encoded.end(),reinterpret_cast<const uint8_t*>
      (&false_positive_rate_),reinterpret_cast<const uint8_t*>
      (&false_positive_rate_)+sizeof(false_positive_rate_));

  //再编码布隆过滤器位数组的大小
  encoded.insert(encoded.end(),reinterpret_cast<const uint8_t*>
      (&num_bits_),reinterpret_cast<const uint8_t*>
      (&num_bits_)+sizeof(num_bits_));

  //再编码哈希数量的大小
  encoded.insert(encoded.end(),reinterpret_cast<const uint8_t*>
      (&num_hashes_),reinterpret_cast<const uint8_t*>
      (&num_hashes_)+sizeof(num_hashes_));

  //最后编码bits数组的大小,要注意字节对齐,就是保证这一块编码大小
  //必须是8的倍数.这里除以8上取整就是为了达到这个目的
  size_t num_bytes=(num_bits_+7)/8;  
  for(size_t i=0;i<num_bytes;i++)
  {
    //大循环中轮询的次数*8就是bits数组部分的编码大小,每个小循环贡献8B大小
    uint8_t byte=0;
    for(size_t j=0;j<8;j++)
    {
      if(i*8+j<num_bits_)  byte|=(bits_[i*8+j]<<j);
    }
    encoded.push_back(byte);
  }
  return encoded;
}




//从std::vector<uint8_t>解码布隆过滤器
BloomFilter BloomFilter::decode(const std::vector<uint8_t>& data) 
{
  //先解码expected_elements_
  size_t offset=0;
  size_t expected_elements;
  ::memcpy(&expected_elements,&data[offset],sizeof(expected_elements));
  offset+=sizeof(expected_elements);

  //再解码false_positive_rate_
  double false_positive_rate;
  ::memcpy(&false_positive_rate,&data[offset],sizeof(false_positive_rate));
  offset+=sizeof(false_positive_rate);

  //再解码num_bits_
  size_t num_bits;
  ::memcpy(&num_bits,&data[offset],sizeof(num_bits));
  offset+=sizeof(num_bits);

  //再解码num_hashes_
  size_t num_hashes;
  ::memcpy(&num_hashes,&data[offset],sizeof(num_hashes));
  offset+=sizeof(num_hashes);

  //最后解码bits数组,这里剩下的比特数绝对是8的倍数,否则就是编码那里有问题
  std::vector<bool> bits(num_bits,false);
  size_t num_bytes=(num_bits+7)/8;
  for(size_t i=0;i<num_bytes;i++)
  {
    uint8_t byte=data[offset++];
    for(size_t j=0;j<8;j++)
    {
      if(i*8+j<num_bits)  bits[i*8+j]=(byte>>j&1);
    }
  }
  BloomFilter bf;
  bf.expected_elements_=expected_elements;
  bf.false_positive_rate_=false_positive_rate;
  bf.num_bits_=num_bits;
  bf.num_hashes_=num_hashes;
  bf.bits_=bits;
  return bf;
}
} // namespace tiny_lsm