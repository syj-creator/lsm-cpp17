#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

/**
 * SST文件的结构
 * -------------------------------------------------------------------------------------------
 * |         Block Section         |          Meta Section         | Extra                   |
 * -------------------------------------------------------------------------------------------
 * | data block | ... | data block |            metadata           | meta block offset (32)  |
 * -------------------------------------------------------------------------------------------

 * 其中metadata是一个数组加上一些描述信息,数组每个元素由一个BlockMeta
 编码形成MetaEntry,MetaEntry结构如下:
 * --------------------------------------------------------------------------------------------------------------
 * | offset (32) | first_key_len (16) | first_key (first_key_len) |
    last_key_len(16) | last_key (last_key_len) |
 * --------------------------------------------------------------------------------------------------------------

 * Meta Section的结构如下:
 * --------------------------------------------------------------------------------------------------------------
 * | num_entries (32) | MetaEntry | ... | MetaEntry | Hash (32) |
 * --------------------------------------------------------------------------------------------------------------
 * 其中num_entries表示metadata数组的长度,Hash是metadata数组的哈希值
 * (只包括数组部分,不包括num_entries),用于校验metadata的完整性
 */


//每一个Meta都是一一对应某一个Block的

namespace tiny_lsm {
class BlockMeta 
{
  friend class BlockMetaTest;

public:
  size_t offset;         // 块在文件中的偏移量
  std::string first_key; // 块的第一个key
  std::string last_key;  // 块的最后一个key

  
  static void encode_meta_to_slice(std::vector<BlockMeta>& meta_entries,
                std::vector<uint8_t>& metadata);
  static std::vector<BlockMeta>
  decode_meta_from_slice(const std::vector<uint8_t>& metadata);
  BlockMeta();
  BlockMeta(size_t offset_,const std::string& first_key_,
            const std::string& last_key_);
};
} // namespace tiny_lsm
