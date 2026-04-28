#pragma once

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace tiny_lsm {

enum class OperationType 
{
  CREATE,
  COMMIT,
  ROLLBACK,
  PUT,
  DELETE,
};


//Record类代表的是日志记录
//上面的枚举也说明有5种日志记录
//其中CREATE,COMMIT和ROLLBACK都是操控事务的记录类型,它们的日志组成也最基础

// 编码格式如下
// 1.record_len_(记录长度),固定2B
// 2.tranc_id_(事务id),固定8B
// 3.operation_type_(操作类型),固定1B

//如果是PUT类型的记录
//在上面的基础上还要编码key_len(固定2B),key,value_len(固定2B)和value
//至于DELETE的记录只要key不要value

class Record
{
public:
  // 操作类型枚举
  static Record createRecord(uint64_t tranc_id);
  static Record commitRecord(uint64_t tranc_id);
  static Record rollbackRecord(uint64_t tranc_id);
  static Record putRecord(uint64_t tranc_id,const std::string& key,
        const std::string& value);
  static Record deleteRecord(uint64_t tranc_id,const std::string& key);

  // 编码记录
  std::vector<uint8_t> encode()const;

  // 解码记录
  static std::vector<Record> decode(const std::vector<uint8_t>& data);

  // 获取记录的各个部分
  uint64_t getTrancId()const 
  { 
    return tranc_id_; 
  }
  
  OperationType getOperationType()const 
  { 
    return operation_type_; 
  }
  
  std::string getKey()const 
  { 
    return key_; 
  }
  
  std::string getValue()const 
  { 
    return value_; 
  }

  // 打印记录（用于调试）
  void print()const;

  bool operator==(const Record& other)const;
  bool operator!=(const Record& other)const;

private:
  //构造函数设为私有,因为Record对象的创建全靠上面那几个静态方法(工厂函数)
  Record()=default;

private:
  uint64_t tranc_id_;
  OperationType operation_type_;
  std::string key_;
  std::string value_;
  uint16_t record_len_;
};
} // namespace tiny_lsm