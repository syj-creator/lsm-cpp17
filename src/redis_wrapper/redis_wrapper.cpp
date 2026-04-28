#include "../../include/redis_wrapper/redis_wrapper.h"
#include "../../include/config/config.h"
#include "../../include/consts.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <optional>
#include <shared_mutex>
#include <sstream>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>



namespace tiny_lsm {

// Helper functions
RedisWrapper::RedisWrapper(const std::string& db_path) 
:lsm(std::make_unique<LSM>(db_path))
{}


void RedisWrapper::clear() 
{ 
  lsm->clear(); 
}


void RedisWrapper::flushall() 
{ 
  lsm->flush(); 
}




// ************************* Redis Command *************************
// 基础String类型的操作
std::string RedisWrapper::set(std::vector<std::string>& args) 
{
  return redis_set(args[1],args[2]);
}


std::string RedisWrapper::get(std::vector<std::string>& args) 
{
  return redis_get(args[1]);
}


std::string RedisWrapper::del(std::vector<std::string>& args) 
{
  return redis_del(args);
}


std::string RedisWrapper::incr(std::vector<std::string>& args) 
{
  return redis_incr(args[1]);
}


std::string RedisWrapper::decr(std::vector<std::string>& args) 
{
  return redis_decr(args[1]);
}


std::string RedisWrapper::expire(std::vector<std::string>& args) 
{
  return redis_expire(args[1], args[2]);
}


std::string RedisWrapper::ttl(std::vector<std::string>& args) 
{
  return redis_ttl(args[1]);
}



// 哈希操作
std::string RedisWrapper::hset(std::vector<std::string>& args) 
{
  // return redis_hset(args[1], args[2], args[3]);
  if(args.size()<4||(args.size()-1)%2!=1) 
  {
    return "-ERR wrong number of arguments for 'hset' command\r\n";
  }

  const std::string& key=args[1];
  std::vector<std::pair<std::string,std::string>> fieldValues;

  // 从第2个参数开始，每两个为一组 field-value
  for(size_t i=2;i<args.size();i+=2) 
  {
    if(i+1>=args.size())  break;    //防止越界
    fieldValues.emplace_back(args[i],args[i+1]);
  }
  return redis_hset_batch(key,fieldValues);
}



std::string RedisWrapper::hget(std::vector<std::string>& args) 
{
  return redis_hget(args[1],args[2]);
}


std::string RedisWrapper::hdel(std::vector<std::string>& args) 
{
  return redis_hdel(args[1],args[2]);
}


std::string RedisWrapper::hkeys(std::vector<std::string>& args) 
{
  return redis_hkeys(args[1]);
}



// 链表操作
std::string RedisWrapper::lpush(std::vector<std::string>& args) 
{
  return redis_lpush(args[1],args[2]);
}


std::string RedisWrapper::rpush(std::vector<std::string>& args) 
{
  return redis_rpush(args[1],args[2]);
}


std::string RedisWrapper::lpop(std::vector<std::string>& args) 
{
  return redis_lpop(args[1]);
}


std::string RedisWrapper::rpop(std::vector<std::string>& args) 
{
  return redis_rpop(args[1]);
}


std::string RedisWrapper::llen(std::vector<std::string>& args) 
{
  return redis_llen(args[1]);
}



std::string RedisWrapper::lrange(std::vector<std::string>& args) 
{
  int start=std::stoi(args[2]);
  int end=std::stoi(args[3]);
  return redis_lrange(args[1],start,end);
}



// 有序集合操作
std::string RedisWrapper::zadd(std::vector<std::string>& args) 
{
  return redis_zadd(args);
}


std::string RedisWrapper::zrem(std::vector<std::string>& args) 
{
  return redis_zrem(args);
}


std::string RedisWrapper::zrange(std::vector<std::string>& args) 
{
  return redis_zrange(args);
}


std::string RedisWrapper::zcard(std::vector<std::string>& args) 
{
  return redis_zcard(args[1]);
}


std::string RedisWrapper::zscore(std::vector<std::string>& args) 
{
  return redis_zscore(args[1],args[2]);
}


std::string RedisWrapper::zincrby(std::vector<std::string>& args) 
{
  return redis_zincrby(args[1],args[2],args[3]);
}


std::string RedisWrapper::zrank(std::vector<std::string>& args) 
{
  return redis_zrank(args[1],args[2]);
}




// 无序集合操作
std::string RedisWrapper::sadd(std::vector<std::string>& args) 
{
  return redis_sadd(args);
}


std::string RedisWrapper::srem(std::vector<std::string>& args) 
{
  return redis_srem(args);
}


std::string RedisWrapper::sismember(std::vector<std::string>& args) 
{
  return redis_sismember(args[1],args[2]);
}


std::string RedisWrapper::scard(std::vector<std::string>& args) 
{
  return redis_scard(args[1]);
}


std::string RedisWrapper::smembers(std::vector<std::string>& args) 
{
  return redis_smembers(args[1]);
}





















//上面的public函数都是简单的调用下面的私有函数
//因此下面的函数才是重头戏,实现的核心


// *********************** Redis ***********************

//仅仅声明
std::string get_hash_value_from_fields(const std::vector<std::string>& fields);
std::vector<std::string>
get_fileds_from_hash_value(const std::optional<std::string>& field_list_opt);
std::string get_hash_filed_key(const std::string& key,
    const std::string& field);
bool is_value_hash(const std::string& key);






// 基础String类型的操作



//简单的给key加上数据头,这是设置过期时间的key的格式
std::string get_explire_key(const std::string& key)
{
  return TomlConfig::getInstance().getRedisExpireHeader()+key;
}



//简单的判断现在时间是否超过了expire_str代表的时间
bool is_expired(const std::optional<std::string>& expire_str,
      std::time_t* now_time) 
{
  if(!expire_str.has_value())  return false;
  
  //获取当前时间
  auto now=std::chrono::system_clock::now();
  auto now_time_t=std::chrono::system_clock::to_time_t(now);
  if(now_time)  *now_time=now_time_t;
  
  //最后的比较
  return now_time_t>std::stoll(expire_str.value());
}



//获取过期时间点,seconds_count可以理解成当前时间的多久后过期
std::string get_expire_time(const std::string& seconds_count) 
{
  //获取当前时间戳,以秒为单位
  auto now=std::chrono::system_clock::now();
  auto now_time_t=std::chrono::system_clock::to_time_t(now);
  auto time_add=std::stoll(seconds_count); 

  //将时间戳转换为字符串
  std::string expire_time_str=std::to_string(now_time_t+time_add);
  return expire_time_str;
}



//实现自增操作
std::string RedisWrapper::redis_incr(const std::string& key) 
{
  //自增一个值类型的key,不存在则新建一个值为1的key

  std::lock_guard<std::shared_mutex> lock{redis_mtx};
  const auto res=lsm->get(key);
  if(!res.has_value())
  {
    lsm->put(key,"1");
    return "1";
  }
  const auto new_val=std::to_string(std::stoll(res.value())+1);
  lsm->put(key,new_val);
  return new_val;
}



//实现自减操作
std::string RedisWrapper::redis_decr(const std::string& key) 
{
  //自增一个值类型的key,不存在则新建一个值为-1的key

  std::lock_guard<std::shared_mutex> lock{redis_mtx};
  const auto res=lsm->get(key);
  if(!res.has_value())
  {
    lsm->put(key,"-1");
    return "-1";
  }
  const auto new_val=std::to_string(std::stoll(res.value())-1);
  lsm->put(key,new_val);
  return new_val;
}



//删除一个或多个key的操作,args第二个元素开始才是key
//这里有点特殊的是也有可能删除Hash的key(也就是连同所有field一起删了)
std::string RedisWrapper::redis_del(const std::vector<std::string>& args) 
{
  std::lock_guard<std::shared_mutex> lock{redis_mtx};
  int del_count=0;
  for(size_t idx=1;idx<args.size();++idx)
  {
    const auto& key=args[idx];
    const auto res=lsm->get(key);
    if(res.has_value())
    {
      //这里需要判断一下value有没有可能是哈希类型的
      //是的话就要把所有field一起删了
      if(is_value_hash(res.value()))
      {
        const auto field_vec=get_fileds_from_hash_value(res);
        for(const auto& field:field_vec)
        {
          const auto key_field=get_hash_filed_key(key,field);
          lsm->remove(key_field);
        }
      }
      lsm->remove(key);
      ++del_count;
    }

    //如果之前设置了过期时间,也把相关信息删了
    const auto expire_key=get_explire_key(key);
    if(lsm->get(expire_key).has_value())
    {
      lsm->remove(expire_key);
    }
  }

  //返回值的格式,查询RESP官方文档
  return ":"+std::to_string(del_count)+"\r\n";
}



//设置一个key的过期时间
//格式就是必须插入一个键值对,其实key为原本的key之前加上数据头,val为过期时间

//一定要注意:这里我并没有判断原本的key是否存在于lsm中
//也就是说expire_key存在于lsm中但是key却不存在,是有可能的
std::string RedisWrapper::redis_expire(const std::string& key,
    const std::string seconds_count) 
{
  std::lock_guard<std::shared_mutex> lock{redis_mtx};
  const auto expire_key=get_explire_key(key);
  const auto expire_time=get_expire_time(seconds_count);
  lsm->put(expire_key,expire_time);
  return ":1\r\n";
}




//新建或更改一个key的value
std::string RedisWrapper::redis_set(const std::string& key,
                                    const std::string& value) 
{
  std::lock_guard<std::shared_mutex> lock{redis_mtx};
  lsm->put(key,value);
  
  //再删掉这个key相关的过期信息
  const auto expire_key=get_explire_key(key);
  if(lsm->get(expire_key).has_value())
  {
    lsm->remove(expire_key);
  }
  return "+OK\r\n";
}



//获取一个key的value
std::string RedisWrapper::redis_get(const std::string& key) 
{  
  std::shared_lock<std::shared_mutex> rlock{redis_mtx};
  const auto res=lsm->get(key);
  const auto expire_key=get_explire_key(key);
  const auto expire_res=lsm->get(expire_key);
  
  //就算找到了,还要判断是否过期
  if(res.has_value())
  {  
    //设置了过期时间的情况并且确实过期了
    if(expire_res.has_value()&&is_expired(expire_res,nullptr))
    {
      rlock.unlock();
      std::lock_guard<std::shared_mutex> wlock{redis_mtx};
      lsm->remove(key);
      lsm->remove(expire_key);
      return "$-1\r\n";
    }

    //走到这里说明没有设置过期时间或者设置了但是没有过期,直接返回
    return "$"+std::to_string(res.value().size())+"\r\n"+
          res.value()+"\r\n";
  }

  //走到这里说明key根本就不存在,但是expired_key在的话还是要清理的
  if(is_expired(expire_res,nullptr))
  {
    rlock.unlock();
    std::lock_guard<std::shared_mutex> wlock{redis_mtx};
    lsm->remove(key);
    lsm->remove(expire_key);
  }
  return "$-1\r\n"; 
}



//获取一个key的剩余存活时间
std::string RedisWrapper::redis_ttl(const std::string& key) 
{
  std::shared_lock<std::shared_mutex> lock{redis_mtx};
  const auto res=lsm->get(key);
  const auto expire_key=get_explire_key(key);
  const auto expire_time=lsm->get(expire_key);

  //key存在于lsm中并且确实给它设置过 过期值
  if(res.has_value()&&expire_time.has_value())
  {
    std::time_t now_time_t;

    //表示过期了
    if(is_expired(expire_time,&now_time_t))  return ":-2\r\n";

    //没过期就返回剩下的时间
    return ":"+std::to_string(std::stoll(expire_time.value())-
          now_time_t)+"\r\n";
  }

  //表示要么就不存在这个key,要么就没有给这个key设置过 过期值
  return ":1\r\n"; 
}












// 哈希结构的操作



//这个函数相当于编码,把field数组编码成一个字符串field_str
//这样就插入<key,field_str>表示哈希结构中key有field数组中的所有field

//但是这是哈希结构,需要区分field_str和普通String结果中的val
//因此field_str需要一个哈希结构专有的数据头
std::string get_hash_value_from_fields(const std::vector<std::string>& fields)
{
  std::ostringstream oss;
  
  //先把数据头给加上
  oss<<TomlConfig::getInstance().getRedisHashValuePreffix();

  for(size_t i=0;i<fields.size();i++)
  {
    //每两个field之间都要加上分隔符
    if(i>0)  oss<<TomlConfig::getInstance().getRedisFieldSeparator(); 
    oss<<fields[i];
  }
  return oss.str();
}




//这个函数可以理解成解码,把<key,fields_str>中的fields_str解码成
//std::vector<std::string>类型的field数组
std::vector<std::string>
get_fileds_from_hash_value(const std::optional<std::string>& field_list_opt)
{
  std::string field_str=field_list_opt.value_or("");
  if(field_str.size())
  {
    //先把数据头去掉
    std::string head=TomlConfig::getInstance().getRedisHashValuePreffix();
    field_str=field_str.substr(head.size(),field_str.size()-head.size());
  }

  std::vector<std::string> field_vec;
  std::istringstream iss{field_str};
  std::string field;

  //这里就是去掉分隔符,从field_str中取出所有的field装入field_vec中
  while(std::getline(iss,field,TomlConfig::getInstance().getRedisFieldSeparator()))
  {
    field_vec.push_back(field);
  }
  return field_vec;
}




//依旧是在插入<key,field,val>时候需要用到

//这个函数相当于把key和field混合编码作为一个新的键,value作为值
//需要区分它和普通String结果中的key,需要另一个数据头
std::string get_hash_filed_key(const std::string& key,
    const std::string& field)
{
  return TomlConfig::getInstance().getRedisFieldPrefix()+key+"_"+field;
}



//就是区分哈希结构中field_vec编码成的field_str和普通String的value
//只要看数据头就行
bool is_value_hash(const std::string& key)
{
  return key.find(TomlConfig::getInstance().getRedisHashValuePreffix())==0;
}



//检查hash的key是否过期.如果是key过期了,那就清理整个哈希结构并返回true
bool RedisWrapper::expire_hash_clean(const std::string& key,
    std::shared_lock<std::shared_mutex>& rlock)
{
  const auto expire_key=get_explire_key(key);
  const auto expire_time=lsm->get(expire_key);
  
  //确实过期了,需要删除整个哈希结构.而且过期的情况也需要把读锁升级成写锁
  if(is_expired(expire_time,nullptr))
  {
    rlock.unlock();
    std::lock_guard<std::shared_mutex> lock{redis_mtx};

    //解码获得key对应的所有fields并一一删除
    const auto field_vec=get_fileds_from_hash_value(lsm->get(key));
    for(const auto& field:field_vec)
    {
      const auto key_field=get_hash_filed_key(key,field);
      lsm->remove(key_field);
    }
    lsm->remove(key);
    lsm->remove(expire_key);
    return true;
  }

  //没有过期的情况下不会把读锁解开,需要在外面手动解锁
  return false;
}




//插入<key,field,value>主要就两大核心过程

//1.把key和field联合编码作为key_field,在lsm中插入<key_field,value>
//2.把key的所有field编码成field_str,在lsm中插入<key,field_str>
std::string RedisWrapper::redis_hset(const std::string& key,
      const std::string& field,const std::string& value) 
{
  //先判断这个key是否过期
  //如果没有发生清理工作,在expire_hash_clean函数内部是不会解开读锁的
  //因此需要在这里手动解除读锁,再手动设置写锁
  std::shared_lock<std::shared_mutex> rlock(redis_mtx); 
  if(expire_hash_clean(key,rlock))  rlock.unlock();
  std::lock_guard<std::shared_mutex> wlock{redis_mtx}; 

  //把key和field联合编码作为key_field,在lsm中插入<key_field,value>
  const auto key_field=get_hash_filed_key(key,field);
  lsm->put(key_field,value);


  //然后把key的所有field编码成field_str,在lsm中插入<key,field_str>
  
  //但是这里要先判断这个field是否是新的,如果是新的它就会改变field_str
  //那么这种情况下我才有必要再重新编码再插入
  auto field_vec=get_fileds_from_hash_value(lsm->get(key));
  if(std::find(field_vec.begin(),field_vec.end(),field)==field_vec.end())
  {
    field_vec.push_back(field);
    auto field_str=get_hash_value_from_fields(field_vec);
    lsm->put(key,field_str);
  }
  return "+OK\r\n";
}




//redis_hset的批量版本
std::string RedisWrapper::redis_hset_batch(const std::string& key,
    const std::vector<std::pair<std::string,std::string>>& field_value_pairs) 
{
  //批量设置一个哈希类型的`key`的多个字段值

  //还是和上面逻辑一样,先判断是否因为key过期而需要清理
  std::shared_lock<std::shared_mutex> rlock{redis_mtx};
  if(!expire_hash_clean(key,rlock))  rlock.unlock();
  std::lock_guard<std::shared_mutex> wlock{redis_mtx};
  
  //注:这个added_count表示的是增加了多少个field,而不是增加多少个value
  int added_count=0;
  auto field_vec=get_fileds_from_hash_value(lsm->get(key));

  //专门用来统计批量插入之前,field_vec原来存在哪些field
  std::unordered_set<std::string> field_set{
      field_vec.begin(),field_vec.end()};

  for(const auto& [field,val]:field_value_pairs)
  {
    const auto key_field=get_hash_filed_key(key,field);
    lsm->put(key_field,val);

    //原来没有,就要新加field进去
    if(field_set.find(field)==field_set.end())
    {
      field_vec.push_back(field);
      field_set.emplace(field);
      ++added_count;
    }
  }
  const auto field_str=get_hash_value_from_fields(field_vec);
  lsm->put(key,field_str);
  return ":"+std::to_string(added_count)+"\r\n";
}




std::string RedisWrapper::redis_hget(const std::string& key,
                                     const std::string& field) 
{
  //获取一个哈希类型的`key`的某个字段值
  
  //还是一样,先判断是否过期.
  std::shared_lock<std::shared_mutex> rlock{redis_mtx};
  if(expire_hash_clean(key,rlock))  return "$-1\r\n";
  
  const auto key_field=get_hash_filed_key(key,field);
  auto res=lsm->get(key_field);
  if(!res.has_value())  return "$-1\r\n";
  return "$"+std::to_string(res->size())+"\r\n"+res.value()+"\r\n";
}




//分为2个步骤(当然前提是删除的东西确实存在)
//1.key和field的联合编码为key_field,删除<key_field,val>
//2.key的所有field编码为field_str,如果当前field确实存在那要重新编码
//如果2中field的key中的最后一个,那么需要连同key也一块删掉了
std::string RedisWrapper::redis_hdel(const std::string& key,
                                     const std::string& field) 
{
  {
    std::shared_lock<std::shared_mutex> rlock{redis_mtx};
    if(expire_hash_clean(key,rlock))  return ":0\r\n";
  }

  std::lock_guard<std::shared_mutex> wlock{redis_mtx};

  //先把<key_field,val>删掉
  int del_count=0;    //实际上它只有可能为0或者1
  const auto key_field=get_hash_filed_key(key,field);
  if(lsm->get(key_field).has_value())
  {
    lsm->remove(key_field);
    ++del_count;
  }

  //再针对<key,field_str>,如果以前真的存在field就删掉再重新编码field_str
  auto field_vec=get_fileds_from_hash_value(lsm->get(key));
  auto iter=std::find(field_vec.begin(),field_vec.end(),field);
  
  //这种情况就是确实以前就存在field,需要删掉再重新编码
  if(iter!=field_vec.end())
  {
    field_vec.erase(iter);
    
    //如果删掉的field是这个key的最后一个,那么连key一起删掉了
    if(field_vec.empty())  lsm->remove(key);
    else
    {
      const auto field_str=get_hash_value_from_fields(field_vec);
      lsm->put(key,field_str);
    }
  }
  return ":"+std::to_string(del_count)+"\r\n";
}




//获取一个key的所有field
//但是重点是编码格式
std::string RedisWrapper::redis_hkeys(const std::string& key) 
{
  std::shared_lock<std::shared_mutex> rlock{redis_mtx};
  if(expire_hash_clean(key,rlock))  return "*0\r\n";
  const auto field_vec=get_fileds_from_hash_value(lsm->get(key));
  std::string res{"*"};
  res+=std::to_string(field_vec.size())+"\r\n";
  for(const auto& field:field_vec)
  {
    res+="$"+std::to_string(field.size())+"\r\n"+field+"\r\n";
  }
  return res;
}















// 链表操作

//这个函数就是实现编码功能.链表对于同一个key存储着多个串起来的val,而编码所要
//做的就是把这么多val联合编码成一个
//具体方式就是用链表特有的分隔符,和哈希表不同,项目中暂时没有用专属的头部做标记
std::string join(const std::vector<std::string>& elements) 
{
  std::ostringstream oss;
  for(size_t i=0;i<elements.size();i++)
  {
    if(i>0)  oss<<TomlConfig::getInstance().getRedisListSeparator();
    oss<<elements[i];
  }
  return oss.str();
}


//解码,从参数字符串中去掉分隔符提取出原始val并全放到数组中
std::vector<std::string> split(const std::string& list_str) 
{
  std::vector<std::string> val_vec;
  std::istringstream iss{list_str};
  std::string val;
  while(std::getline(iss,val,TomlConfig::getInstance().getRedisListSeparator()))
  {
    val_vec.push_back(val);
  }
  return val_vec;
}



//链表结构的删除操作很普通,没有哈希表那么复杂
bool RedisWrapper::expire_list_clean(const std::string& key,
      std::shared_lock<std::shared_mutex>& rlock)
{
  const auto expire_key=get_explire_key(key);
  const auto expire_time=lsm->get(expire_key);
  if(is_expired(expire_time,nullptr))
  {
    rlock.unlock();
    std::lock_guard<std::shared_mutex> wlock{redis_mtx};
    lsm->remove(expire_key);
    lsm->remove(key);
    return true;
  }
  return false;
}



//注:返回值是链表现有的大小(只是要转化成字符串并注意格式)
std::string RedisWrapper::redis_lpush(const std::string& key,
                                      const std::string& value) 
{
  //新建一个链表类型的`key`,并添加一个元素到链表头部

  //老规矩,先检查是否过期
  std::shared_lock<std::shared_mutex> rlock{redis_mtx};
  if(!expire_list_clean(key,rlock))  rlock.unlock();
  std::lock_guard<std::shared_mutex> wlock{redis_mtx};
  
  const auto res=lsm->get(key);
  auto list_str=res.value_or("");
  
  //从左边加入value,这里都不需要解码再编码了
  if(list_str.size())
  {
    list_str=value+
        TomlConfig::getInstance().getRedisListSeparator()+list_str;
  }
  else  list_str=value;
  lsm->put(key,list_str);
  return ":"+std::to_string(split(list_str).size())+"\r\n";
}




std::string RedisWrapper::redis_rpush(const std::string& key,
                                      const std::string& value) 
{
  //新建一个链表类型的`key`,并添加一个元素到链表尾部

  std::shared_lock<std::shared_mutex> rlock{redis_mtx};
  if(!expire_list_clean(key,rlock))  rlock.unlock();
  std::lock_guard<std::shared_mutex> wlock{redis_mtx};
  
  const auto res=lsm->get(key);
  auto list_str=res.value_or("");
  
  //从右边加入value,除此之外和redis_lpush函数没有任何区别
  if(list_str.size())
  {
    list_str+=
        TomlConfig::getInstance().getRedisListSeparator()+value;
  }
  else  list_str=value;
  lsm->put(key,list_str);
  return ":"+std::to_string(split(list_str).size())+"\r\n";
}



//返回被弹出的那个val
std::string RedisWrapper::redis_lpop(const std::string& key) 
{
  //获取一个链表类型的`key`的头部元素

  {
    std::shared_lock<std::shared_mutex> rlock{redis_mtx};
    if(expire_list_clean(key,rlock))  return "$-1\r\n";
  }

  std::lock_guard<std::shared_mutex> wlock{redis_mtx};
  const auto res=lsm->get(key);
  if(!res.has_value())  return "$-1\r\n";

  auto val_vec=split(res.value());
  if(val_vec.empty())  return "$-1\r\n";

  //这就是链表最左边的元素,并弹出它
  const auto val=val_vec.front();
  val_vec.erase(val_vec.begin());

  //和哈希表逻辑一样,发现弹出后空了就干脆把key也删了
  if(val_vec.empty())  lsm->remove(key);
  else  lsm->put(key,join(val_vec));
  return "$"+std::to_string(val.size())+"\r\n"+val+"\r\n";
}



std::string RedisWrapper::redis_rpop(const std::string& key) 
{
  //获取一个链表类型的`key`的尾部元素
  
  {
    std::shared_lock<std::shared_mutex> rlock{redis_mtx};
    if(expire_list_clean(key,rlock))  return "$-1\r\n";
  }

  std::lock_guard<std::shared_mutex> wlock{redis_mtx};
  const auto res=lsm->get(key);
  if(!res.has_value())  return "$-1\r\n";

  auto val_vec=split(res.value());
  if(val_vec.empty())  return "$-1\r\n";

  //这就是链表最右边的元素,并弹出它
  const auto val=val_vec.back();
  val_vec.pop_back();

  //和哈希表逻辑一样,发现弹出后空了就干脆把key也删了
  if(val_vec.empty())  lsm->remove(key);
  else  lsm->put(key,join(val_vec));
  return "$"+std::to_string(val.size())+"\r\n"+val+"\r\n";
}



//返回key对应的链表长度
std::string RedisWrapper::redis_llen(const std::string& key) 
{
  std::shared_lock<std::shared_mutex> rlock(redis_mtx);
  if(expire_list_clean(key,rlock))  return ":0\r\n";
  const auto res=lsm->get(key);
  if(!res.has_value())  return ":0\r\n";
  return ":"+std::to_string(split(res.value()).size())+"\r\n"; 
}



//获取一个链表类型的`key`的指定范围内的元素
std::string RedisWrapper::redis_lrange(const std::string& key, 
      int start,int stop) 
{
  std::shared_lock<std::shared_mutex> rlock(redis_mtx);
  if(expire_list_clean(key,rlock))  return "*0\r\n";
  const auto res=lsm->get(key);
  if(!res.has_value())  return "*0\r\n";
  const auto val_vec=split(res.value());
  if(val_vec.empty())  return "*0\r\n";

  //这里没怎么搞明白
  if(start<0)  start+=val_vec.size();
  if(stop<0)  stop+=val_vec.size();
  if(start<0)  start=0;
  if(stop>=val_vec.size())  stop=val_vec.size()-1;
  if (start > stop)  return "*0\r\n";

  std::ostringstream oss;
  oss<<"*"<<stop-start+1<<"\r\n";
  for(int i=start;i<=stop;++i)
  {
    oss<<"$"<<val_vec[i].size()<<"\r\n"<<val_vec[i]<<"\r\n";
  }
  return oss.str();
}













//无序集合

//其实相当于在key的基础上加一个无序集合结构专用的数据头
std::string get_set_member_prefix(const std::string& key) 
{
  return TomlConfig::getInstance().getRedisSetPrefix()+key+"_";
}


std::string get_set_member_val(const std::string& key,
      const std::string& val) 
{
  return get_set_member_prefix(key)+val;
}



bool RedisWrapper::expire_set_clean(const std::string& key,
      std::shared_lock<std::shared_mutex>& rlock)
{
  const auto expire_key=get_explire_key(key);
  const auto expire_time=lsm->get(expire_key);
  
  //过期,删除整个无序集合结构
  if(is_expired(expire_time,nullptr))
  {
    rlock.unlock();
    std::lock_guard<std::shared_mutex> wlock{redis_mtx};
    lsm->remove(key);
    lsm->remove(expire_key);

    //然后再删除所有的member_val,它们都有着相同的公共前缀member_prefix
    //因此这里的删除需要用到谓词进行范围删除
    
    //先找到所有member_val的公共前缀
    const auto member_prefix=get_set_member_prefix(key);

    //找到所有以member_prefix开头的member_val
    const auto val_set=lsm->lsm_iters_monotony_predicate(
      0,[&member_prefix](const std::string& val)
        {
          return -val.compare(0,member_prefix.size(),member_prefix);
        });

    if(val_set.has_value())
    {
      std::vector<std::string> del_vec;
      const auto [begin,end]=val_set.value();
      for(auto iter=begin;iter!=end;++iter)
      {
        del_vec.push_back(iter->first);
      }
      lsm->remove_batch(del_vec);
    }
    return true;
  }
  return false;
}




//无序集合结构插入<key,val>的详细过程

//1.生成一个member_prefix(它实际上就是key的基础上加上了无序集合专用的数据头)
//它会作为所有member_val的公共前缀(具体什么是member_val详细看下一步)

//2.把member_prefix作为头部,后面加上val形成member_val
//再把member_val作为键插入lsm,值是什么不重要,随便插入一个字符串就行

//3.最后插入<key,val_num>,其实val_num是key对应的无序集合的val数量
std::string RedisWrapper::redis_sadd(std::vector<std::string>& args) 
{
  //如果集合不存在则新建，添加一个元素到集合中

  const auto& key=args[1];
  std::shared_lock<std::shared_mutex> rlock{redis_mtx};
  if(!expire_set_clean(key,rlock))  rlock.unlock();
  std::lock_guard<std::shared_mutex> wlock{redis_mtx};

  //检测清理工作结束,下面是正式工作

  //用来存储待插入的member_val以及一个额外的val_num
  std::vector<std::pair<std::string,std::string>> add_vec;

  for(size_t i=2;i<args.size();++i)
  {
    const auto member_val=get_set_member_val(key,args[i]);
    if(!lsm->get(member_val).has_value())
    {
      //这个值不重要,真的就是随便取了一个
      add_vec.emplace_back(member_val,"1");
    }
  }

  //原有的val数量
  const auto old_num=lsm->get(key);

  //这一次新增的val数量
  auto num_val=add_vec.size();

  //计算出这个key对应的val总数量
  if(old_num.has_value())  num_val+=std::stoull(old_num.value());
  add_vec.emplace_back(key,std::to_string(num_val));
  lsm->put_batch(add_vec);
  return ":"+std::to_string(add_vec.size()-1)+"\r\n";
}



//删除集合中的元素
std::string RedisWrapper::redis_srem(std::vector<std::string>& args) 
{
  const auto& key=args[1];

  //清理掉的数据不能算本次操作删除掉的,因此按0统计
  {
    std::shared_lock<std::shared_mutex> rlock{redis_mtx};
    if(expire_set_clean(key,rlock))  return ":0\r\n";
  }
  std::lock_guard<std::shared_mutex> wlock{redis_mtx};
  std::vector<std::string> del_vec;
  
  for(size_t i=2;i<args.size();++i)
  {
    auto member_val=get_set_member_val(key,args[i]);
    if(lsm->get(member_val).has_value())
    {
      del_vec.push_back(std::move(member_val));
    }
  }

  //删除操作以前这个key对应的val数量
  const auto old_num=lsm->get(key);
  auto cur_num=-del_vec.size();
  if(old_num.has_value())
  {
    cur_num+=std::stoull(old_num.value());
  }
  
  lsm->put(key,std::to_string(cur_num));
  lsm->remove_batch(del_vec);
  return ":"+std::to_string(del_vec.size())+"\r\n";
}



//判断集合中是否存在某个元素
std::string RedisWrapper::redis_sismember(const std::string& key,
      const std::string& val) 
{
  std::shared_lock<std::shared_mutex> rlock{redis_mtx};
  if(expire_set_clean(key,rlock))  return ":0\r\n";
  const auto member_val=get_set_member_val(key,val);
  if(lsm->get(member_val).has_value())  return ":1\r\n";
  return ":0\r\n";
}



//获取集合的元素个数
std::string RedisWrapper::redis_scard(const std::string& key) 
{
  std::shared_lock<std::shared_mutex> rlock{redis_mtx};
  if(expire_set_clean(key,rlock))  return ":0\r\n";
  const auto val_num=lsm->get(key);
  if(!val_num.has_value())  return ":0\r\n";
  return ":"+val_num.value()+"\r\n";
}



//获取集合的所有元素
std::string RedisWrapper::redis_smembers(const std::string& key) 
{
  std::shared_lock<std::shared_mutex> rlock{redis_mtx};
  if(expire_set_clean(key,rlock))  return "*0\r\n";

  //先算出这个key所对应的val的公共前缀
  const auto member_prefix=get_set_member_prefix(key);

  //再利用谓词查询,找出所有以member_prefix开头的member_val
  const auto val_set=lsm->lsm_iters_monotony_predicate(
    0,[&member_prefix](const std::string& val)
      {
        return -val.compare(0,member_prefix.size(),member_prefix);
      });

  if(!val_set.has_value())  return "*0\r\n";
  
  const auto [begin,end]=val_set.value();
  std::vector<std::string> val_vec;
  for(auto iter=begin;iter!=end;++iter)
  {
    const auto member_val=iter->first;
    //把头部信息去掉才是真正的val
    auto val=member_val.substr(member_prefix.size());
    val_vec.push_back(std::move(val));
  }

  std::ostringstream oss;
  oss<<"*"<<val_vec.size()<<"\r\n";
  for(const auto& val:val_vec)
  {
    oss<<"$"<<val.size()<<"\r\n"<<val<<"\r\n";
  }
  return oss.str();
}















//有序集合


//简单的在key前面添加有序集合结构专属的头部
//对于给定的key,不管是key_val还是key_score,它们公共前缀都是这个字符串
std::string get_zset_key_preffix(const std::string& key) 
{
  return TomlConfig::getInstance().getRedisSortedSetPrefix()+key+"_";
}


//对于给定的key,生成的key_score的前缀必然是这个字符串
std::string get_zset_score_preffix(const std::string& key) 
{
  return get_zset_key_preffix(key)+"SCORE_";
}


//对于给定的key,生成的key_val的前缀必然是这个字符串
std::string get_zset_val_preffix(const std::string& key) 
{
  return get_zset_key_preffix(key)+"VAL_";
}



//通过key和val联合编码成key_val
std::string get_zset_key_val(const std::string& key,
                             const std::string& val) 
{
  return get_zset_val_preffix(key)+val;
}



//通过key和score联合编码成key_score
std::string get_zset_key_socre(const std::string& key,
                               const std::string& score) 
{
  //这里需要把score格式化成固定字符串
  std::ostringstream oss;
  oss<<std::setw(TomlConfig::getInstance().getRedisSortedSetScoreLen())
    <<std::setfill('0')<<score;
  
  return get_zset_score_preffix(key)+oss.str();
}



//根据key_score去掉前缀取出score本身
std::string get_zset_score_item(const std::string& key_score) 
{
  const std::string prefix{"_SCORE_"};
  size_t score_pos=key_score.find(prefix);
  if(score_pos==std::string::npos)  return ""; 

  //其实就是返回"_SCORE_"右侧的部分
  return key_score.substr(score_pos+prefix.size());
}




bool RedisWrapper::expire_zset_clean(const std::string& key,
      std::shared_lock<std::shared_mutex>& rlock)
{
  const auto expire_key=get_explire_key(key);
  const auto expire_time=lsm->get(expire_key);
  if(is_expired(expire_time,nullptr))
  {
    rlock.unlock();
    std::lock_guard<std::shared_mutex> wlock{redis_mtx};

    //正式开始清理工作
    lsm->remove(expire_key);
    lsm->remove(key);
    
    //然后我还要删除所有的<key_score,val>和<key_val,score>
    
    //先找出所有key_score和key_val的公共前缀
    const auto prefix=get_zset_key_preffix(key);

    //利用lsm的谓词查询查出所有以prefix开头的
    const auto res=lsm->lsm_iters_monotony_predicate(
      0,[&prefix](const std::string& str)
      {
        return -str.compare(0,prefix.size(),prefix);
      });

    if(res.has_value())
    {
      const auto [begin,end]=res.value();
      std::vector<std::string> del_vec;
      for(auto iter=begin;iter!=end;++iter)
      {
        del_vec.push_back(iter->first);
      }
      lsm->remove_batch(del_vec);
    }
    return true;
  }
  return false;
}




//有序集合加入<key,score,val>的规则如下
//1.通过key生成一个zkey(它其实就是key前面加一个有序集合专属的头部,
//实际上zkey也可以作为所有key_val和key_score的公共前缀)
//在lsm中插入<key,zkey>

//2.生成一个key_score(它由key和score联合编码而成)
//在lsm中插入<key_score,val>

//3.生成一个key_val(它由key和val联合编码而成)
//在lsm中插入<key_val,score>
std::string RedisWrapper::redis_zadd(std::vector<std::string>& args) 
{
  //如果有序集合不存在则新建，添加一个元素到有序集合中

  const auto& key=args[1];
  std::shared_lock<std::shared_mutex> rlock{redis_mtx};
  if(!expire_zset_clean(key,rlock))  rlock.unlock();
  std::lock_guard<std::shared_mutex> wlock{redis_mtx};
  
  std::vector<std::pair<std::string,std::string>> add_vec;
  std::vector<std::string> del_vec;

  //插入<key,zkey>
  const auto zkey=get_zset_key_preffix(key);
  if(!lsm->get(key).has_value())
  {
    add_vec.emplace_back(key,zkey);
  }

  //插入所有的key_val和key_score
  int add_num=0;
  for(size_t i=2;i<args.size();i+=2)
  {
    const auto& score=args[i];
    const auto& val=args[i+1];
    const auto key_score=get_zset_key_socre(key,score);
    const auto key_val=get_zset_key_val(key,val);

    const auto old_score=lsm->get(key_val);
    if(old_score.has_value())
    {
      //新旧score一样就不用再插进去了
      if(old_score.value()==score)  continue;
      
      //否则就是不一样,还要把老的score相关信息删除
      auto old_key_score=get_zset_key_socre(key,old_score.value());
      del_vec.push_back(std::move(old_key_score));
    }
    add_vec.emplace_back(key_score,val);
    add_vec.emplace_back(key_val,score);
    ++add_num;
  }
  lsm->put_batch(add_vec);
  lsm->remove_batch(del_vec);
  return ":"+std::to_string(add_num)+"\r\n";
}



//删除有序集合中的元素
std::string RedisWrapper::redis_zrem(std::vector<std::string>& args) 
{
  const auto& key=args[1];
  {
    std::shared_lock<std::shared_mutex> rlock{redis_mtx};
    if(expire_zset_clean(key,rlock))  return ":0\r\n";
  }

  std::lock_guard<std::shared_mutex> wlock{redis_mtx}; 
  int del_num=0;
  for(size_t i=2;i<args.size();++i)
  {
    const auto& val=args[i];
    const auto key_val=get_zset_key_val(key,val);
    const auto score_opt=lsm->get(key_val);

    //实际上肯定也会走进这个分支,否则可能是设计错误
    if(score_opt.has_value())
    {
      const auto score=score_opt.value();
      const auto key_score=get_zset_key_socre(key,score);
      lsm->remove(key_score);
      lsm->remove(key_val);
      ++del_num;
    }
  }
  return ":"+std::to_string(del_num)+"\r\n";
}



//获取有序集合中指定范围内的元素
std::string RedisWrapper::redis_zrange(std::vector<std::string>& args) 
{
  const auto& key=args[1];
  int start=std::stoi(args[2]);
  int stop=std::stoi(args[3]);
  std::shared_lock<std::shared_mutex> rlock{redis_mtx};
  if(expire_zset_clean(key,rlock))  return "*0\r\n";

  //范围查询:按照score查询就能满足zrange的顺序
  const auto prefix=get_zset_score_preffix(key);
  const auto res=lsm->lsm_iters_monotony_predicate(
    0,[&prefix](const std::string& str)
    {
      return -str.compare(0,prefix.size(),prefix);
    });

  if(!res.has_value())  return "*0\r\n";
  const auto [begin,end]=res.value();
  std::vector<std::pair<std::string,std::string>> val_vec;
  for(auto iter=begin;iter!=end;++iter)
  {
    const auto [key_score,val]=*iter;
    const auto score=get_zset_score_item(key_score);
    val_vec.emplace_back(score,val);
  }

  //这里和链表的range操作那里是一样的逻辑
  if(start<0)  start+=val_vec.size();
  if(stop<0)  stop+=val_vec.size();
  if(start<0)  start=0;
  if(stop>=val_vec.size())  stop=val_vec.size()-1;
  if(start>stop)  return "*0\r\n";

  std::ostringstream oss;
  oss<<"*"<<(stop-start+1)<<"\r\n";
  for(int i=start;i<=stop;++i)
  {
    const auto& val=val_vec[i].second;
    oss<<"$"<<val.size()<<"\r\n"<<val<<"\r\n";
  }
  return oss.str();
}



//获取有序集合的元素个数
std::string RedisWrapper::redis_zcard(const std::string& key) 
{
  std::shared_lock<std::shared_mutex> rlock{redis_mtx};
  if(expire_zset_clean(key,rlock))  return ":0\r\n";

  //先获取所有key_val的公共前缀字符串
  const auto prefix=get_zset_val_preffix(key);

  //范围查询得到所有前缀是prefix的字符串
  const auto res=lsm->lsm_iters_monotony_predicate(
    0,[&prefix](const std::string& str)
    {
      return -str.compare(0,prefix.size(),prefix);
    });
  
  if(!res.has_value())  return ":0\r\n";
  const auto [begin,end]=res.value();
  int count=0;
  for(auto iter=begin;iter!=end;++iter)  ++count;
  return ":"+std::to_string(count)+"\r\n";
}



//获取有序集合中元素的分数
std::string RedisWrapper::redis_zscore(const std::string& key,
      const std::string& val) 
{
  std::shared_lock<std::shared_mutex> rlock{redis_mtx};
  if(expire_zset_clean(key,rlock))  return "$-1\r\n";
  const auto key_val=get_zset_key_val(key,val);
  const auto res=lsm->get(key_val);
  if(!res.has_value())  return "$-1\r\n";
  return "$"+std::to_string(res.value().size())+"\r\n"
      +res.value()+"\r\n";
}



//对有序集合中元素的分数进行增加
std::string RedisWrapper::redis_zincrby(const std::string& key,
      const std::string& increment,const std::string& val) 
{
  std::shared_lock<std::shared_mutex> rlock{redis_mtx};
  if(!expire_zset_clean(key,rlock))  rlock.unlock();
  std::lock_guard<std::shared_mutex> wlock{redis_mtx};
  
  const auto key_val=get_zset_key_val(key,val);
  const auto score_opt=lsm->get(key_val);
  uint64_t new_score;
  
  //查询不到就新建一下
  if(!score_opt.has_value())  new_score=std::stod(increment);
  else
  {
    const auto old_score=score_opt.value();
    new_score=std::stol(old_score)+std::stod(increment);
    
    //还要把老分数的信息删除
    const auto old_key_score=get_zset_key_socre(key,old_score);
    lsm->remove(old_key_score);
  }
  
  //然后再插入新信息
  //也就是新的<key_val,score>和新的<key_score,val>
  const auto new_score_str=std::to_string(new_score);
  const auto new_key_score=get_zset_key_socre(key,new_score_str);
  lsm->put(key_val,new_score_str);
  lsm->put(new_key_score,val);

  //最后返回新的分数
  return ":"+new_score_str+"\r\n";
}



//获取有序集合中元素的排名
std::string RedisWrapper::redis_zrank(const std::string& key,
      const std::string& val) 
{
  std::shared_lock<std::shared_mutex> rlock{redis_mtx};
  if(expire_zset_clean(key,rlock))  return "$-1\r\n";
  
  //这里是为了获取score
  const auto key_val=get_zset_key_val(key,val);
  const auto score_opt=lsm->get(key_val);
  if(!score_opt.has_value())  return "$-1\r\n"; 
  const auto score=score_opt.value();
  const auto key_score=get_zset_key_socre(key,score);

  //然后再通过谓词查询,有多少个key_score比这个key_score大/小呢
  const auto prefix=get_zset_score_preffix(key);
  const auto res=lsm->lsm_iters_monotony_predicate(
    0,[&prefix](const std::string& str)
    {
      return -str.compare(0,prefix.size(),prefix);
    });
  
  if(!res.has_value())  return "$-1\r\n";

  int rank=0;
  const auto [begin,end]=res.value();
  for(auto iter=begin;iter!=end;++iter)
  {
    ++rank;
    if(iter->first==key_score)
    {
      return ":"+std::to_string(rank)+"\r\n";
    }
  }
  return "$-1\r\n";
}
} // namespace tiny_lsm


