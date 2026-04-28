// src/wal/record.cpp

#include "../../include/wal/record.h"
#include <cstddef>
#include <cstring>



namespace tiny_lsm {


//实现创建事务的Record
Record Record::createRecord(uint64_t tranc_id) 
{
  Record record;
  record.operation_type_=OperationType::CREATE;
  record.tranc_id_=tranc_id;
  record.record_len_=sizeof(uint16_t)+sizeof(uint64_t)+sizeof(uint8_t);
  return record;
}



//实现提交事务的Record
Record Record::commitRecord(uint64_t tranc_id) 
{  
  Record record;
  record.operation_type_=OperationType::COMMIT;
  record.tranc_id_=tranc_id;
  record.record_len_=sizeof(uint16_t)+sizeof(uint64_t)+sizeof(uint8_t);
  return record;
}



//实现回滚事务的Record
Record Record::rollbackRecord(uint64_t tranc_id) 
{  
  Record record;
  record.operation_type_=OperationType::ROLLBACK;
  record.tranc_id_=tranc_id;
  record.record_len_=sizeof(uint16_t)+sizeof(uint64_t)+sizeof(uint8_t);
  return record;
}



//实现插入键值对的Record
Record Record::putRecord(uint64_t tranc_id,const std::string& key,
    const std::string& value) 
{  
  Record record;
  record.operation_type_=OperationType::PUT;
  record.tranc_id_=tranc_id;
  record.key_=key;
  record.value_=value; 
  record.record_len_=sizeof(uint16_t)+sizeof(uint64_t)+sizeof(uint8_t)+
        sizeof(uint16_t)+key.size()+sizeof(uint16_t)+value.size();
  return record;
}



//实现删除键值对的Record
Record Record::deleteRecord(uint64_t tranc_id,const std::string& key) 
{  
  Record record;
  record.operation_type_=OperationType::DELETE;
  record.tranc_id_=tranc_id;
  record.key_=key;
  record.record_len_=sizeof(uint16_t)+sizeof(uint64_t)+sizeof(uint8_t)+
        sizeof(uint16_t)+key.size();
  return record;
}




//这个函数实现Record对象的编码
std::vector<uint8_t> Record::encode()const 
{
  std::vector<uint8_t> record;
  record.resize(record_len_,0);
  
  //先编码record_len_
  size_t offset_pos=0;
  ::memcpy(record.data(),&record_len_,sizeof(uint16_t));
  offset_pos+=sizeof(uint16_t);

  //再编码tranc_id_
  ::memcpy(record.data()+offset_pos,&tranc_id_,sizeof(uint64_t));
  offset_pos+=sizeof(uint64_t);

  //再编码operation_type_
  ::memcpy(record.data()+offset_pos,&operation_type_,sizeof(uint8_t));
  offset_pos+=sizeof(uint8_t);

  //到此为止CREATE,COMMIT和ROLLBACK三种记录已经编码完成

  if(operation_type_==OperationType::DELETE
      ||operation_type_==OperationType::PUT)
  {
    //如果是PUT/DELETE类型的记录,先编码key_len和key 
    uint16_t key_len=key_.size();
    ::memcpy(record.data()+offset_pos,&key_len,sizeof(uint16_t));
    offset_pos+=sizeof(uint16_t);

    ::memcpy(record.data()+offset_pos,key_.c_str(),key_len);
    offset_pos+=key_len;

    //如果是PUT类型的记录,还要再编码value_len和value
    if(operation_type_==OperationType::PUT)
    {
      uint16_t val_len=value_.size();
      ::memcpy(record.data()+offset_pos,&val_len,sizeof(uint16_t));
      offset_pos+=sizeof(uint16_t);

      ::memcpy(record.data()+offset_pos,value_.c_str(),val_len);
    }
  }
  return record;
}



//这个函数用来把给定的二进制数据 解码成一个 Record对象的数组
std::vector<Record> Record::decode(const std::vector<uint8_t>& data) 
{
  if(data.size()<sizeof(uint16_t)+sizeof(uint64_t)+sizeof(uint8_t))
  {
    return {};
  }

  std::vector<Record> recordVec;
  size_t offset_pos=0;
  while(offset_pos<data.size())
  {
    //先解码出record_len_
    uint16_t record_len;
    ::memcpy(&record_len,data.data()+offset_pos,sizeof(uint16_t));
    offset_pos+=sizeof(uint16_t);

    //检查数据长度是否足够
    if(data.size()<record_len) 
    {
      throw std::runtime_error("Data length does not match record length");
    }

    //再解码tranc_id_
    uint64_t tranc_id;
    ::memcpy(&tranc_id,data.data()+offset_pos,sizeof(uint64_t));
    offset_pos+=sizeof(uint64_t);

    //再解码operation_type_
    uint8_t op_type=data[offset_pos++];
    OperationType operation_type=static_cast<OperationType>(op_type);
    
    //到此为止CREATE,COMMIT和ROLLBACK三种记录已经解码完成
    Record record;
    record.record_len_=record_len;
    record.operation_type_=operation_type;
    record.tranc_id_=tranc_id;

    if(operation_type==OperationType::DELETE
        ||operation_type==OperationType::PUT)
    {
      //先解码key_len和key
      uint16_t key_len;
      ::memcpy(&key_len,data.data()+offset_pos,sizeof(uint16_t));
      offset_pos+=sizeof(uint16_t);
      
      record.key_=std::string{reinterpret_cast<const char*>
          (data.data()+offset_pos),key_len};
      offset_pos+=key_len;

      //如果是PUT类型的记录,再解码val_len和value
      if(operation_type==OperationType::PUT)
      {
        uint16_t val_len;
        ::memcpy(&val_len,data.data()+offset_pos,sizeof(uint16_t));
        offset_pos+=sizeof(uint16_t);

        record.value_=std::string{reinterpret_cast<const char*>
          (data.data()+offset_pos),val_len};
        offset_pos+=val_len;
      }
    }

    //到此为止完成解码好了一个record
    recordVec.push_back(std::move(record));
  }
  return recordVec;
}



void Record::print()const 
{
  std::cout<<"Record: tranc_id="<<tranc_id_
      <<", operation_type="<<static_cast<int>(operation_type_)
      <<", key="<<key_<<", value="<<value_<<"\n";
}



bool Record::operator==(const Record& other)const 
{
  if(tranc_id_!=other.tranc_id_||
      operation_type_!=other.operation_type_) 
  {
    return false;
  }

  // 不需要key和value比较的情况
  if(operation_type_==OperationType::CREATE||
      operation_type_==OperationType::COMMIT||
      operation_type_==OperationType::ROLLBACK) 
  {
    return true;
  }

  // 需要key比较的情况
  if(operation_type_==OperationType::DELETE) 
  {
    return key_==other.key_;
  }

  // 需要key和value比较的情况
  return key_==other.key_&&value_==other.value_;
}



bool Record::operator!=(const Record& other)const 
{ 
  return !(*this==other); 
}
} // namespace tiny_lsm
