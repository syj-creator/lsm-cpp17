#include "../include/handler.h"



// 将字符串转换为小写
std::string toLower(const std::string& str) 
{
  std::string lowerStr=str;
  std::transform(lowerStr.begin(),lowerStr.end(),lowerStr.begin(),
                [](unsigned char c) 
                { 
                  return std::tolower(c); 
                });
  return lowerStr;
}





// 将操作类型字符串转换为枚举类型 OPS
OPS string2Ops(const std::string& opStr) 
{
  std::string lowerOpStr=toLower(opStr);

  if(lowerOpStr=="ping")  return OPS::PING;
  if(lowerOpStr=="flushall")  return OPS::FLUSHALL;
  if(lowerOpStr=="save")  return OPS::SAVE;
  if(lowerOpStr=="get")  return OPS::GET;
  if(lowerOpStr=="set")  return OPS::SET;
  if(lowerOpStr=="del")  return OPS::DEL;
  if(lowerOpStr=="incr")  return OPS::INCR;
  if(lowerOpStr=="decr")  return OPS::DECR;
  if(lowerOpStr=="expire")  return OPS::EXPIRE;
  if(lowerOpStr=="ttl")  return OPS::TTL;
  if(lowerOpStr=="hset")  return OPS::HSET;
  if(lowerOpStr=="hget")  return OPS::HGET;
  if(lowerOpStr=="hdel")  return OPS::HDEL;
  if(lowerOpStr=="hkeys")  return OPS::HKEYS;
  if(lowerOpStr=="rpush")  return OPS::RPUSH;
  if(lowerOpStr=="lpush")  return OPS::LPUSH;
  if(lowerOpStr=="rpop")  return OPS::RPOP;
  if(lowerOpStr=="lpop")  return OPS::LPOP;
  if(lowerOpStr=="llen")  return OPS::LLEN;
  if(lowerOpStr=="lrange")  return OPS::LRANGE;
  if(lowerOpStr=="zadd")  return OPS::ZADD;
  if(lowerOpStr=="zcard")  return OPS::ZCARD;
  if(lowerOpStr=="zincrby")  return OPS::ZINCRBY;
  if(lowerOpStr=="zrange")  return OPS::ZRANGE;
  if(lowerOpStr=="zrank")  return OPS::ZRANK;
  if(lowerOpStr=="zrem")  return OPS::ZREM;
  if(lowerOpStr=="zscore")  return OPS::ZSCORE;
  if(lowerOpStr=="sadd")  return OPS::SADD;
  if(lowerOpStr=="scard")  return OPS::SCARD;
  if(lowerOpStr=="smembers")  return OPS::SMEMBERS;
  if(lowerOpStr=="srem")  return OPS::SREM;
  if(lowerOpStr=="sismember")  return OPS::SISMEMBER;
  return OPS::UNKNOWN;
}



std::string flushall_handler(RedisWrapper& engine) 
{
  engine.clear();
  return "+OK\r\n";
}



std::string save_handler(RedisWrapper& engine) 
{
  // 这里数据库中的flush是指刷盘的意思, 和redis中的flush含义不同
  engine.flushall();
  return "+OK\r\n";
}




// **************************** 基础操作 ****************************
std::string set_handler(std::vector<std::string>& args,RedisWrapper& engine) 
{
  if (args.size()!=3) 
  {
    return "-ERR wrong number of arguments for 'SET' command\r\n";
  }
  return engine.set(args);
}


std::string get_handler(std::vector<std::string>& args,RedisWrapper& engine) 
{
  if (args.size() != 2)
    return "-ERR wrong number of arguments for 'GET' command\r\n";

  return engine.get(args);
}

std::string del_handler(std::vector<std::string> &args, RedisWrapper &engine) {
  if (args.size() < 2)
    return "-ERR wrong number of arguments for 'DEL' command\r\n";

  return engine.del(args);
}

std::string incr_handler(std::vector<std::string> &args, RedisWrapper &engine) {
  if (args.size() != 2)
    return "-ERR wrong number of arguments for 'INCR' command\r\n";

  auto res = engine.incr(args);

  return ":" + res + "\r\n";
}

std::string decr_handler(std::vector<std::string> &args, RedisWrapper &engine) {
  if (args.size() != 2)
    return "-ERR wrong number of arguments for 'DECR' command\r\n";

  auto res = engine.decr(args);

  return ":" + res + "\r\n";
}

std::string expire_handler(std::vector<std::string> &args,
                           RedisWrapper &engine) {
  if (args.size() != 3)
    return "-ERR wrong number of arguments for 'EXPIRE' command\r\n";

  return engine.expire(args);
}

std::string ttl_handler(std::vector<std::string> &args, RedisWrapper &engine) {
  if (args.size() != 2)
    return "-ERR wrong number of arguments for 'TTL' command\r\n";

  return engine.ttl(args);
}
// **************************** 哈希操作 ****************************
std::string hset_handler(std::vector<std::string> &args, RedisWrapper &engine) {
  if (args.size() < 4)
    return "-ERR wrong number of arguments for 'HSET' command\r\n";

  return engine.hset(args);
}

std::string hget_handler(std::vector<std::string> &args, RedisWrapper &engine) {
  if (args.size() != 3)
    return "-ERR wrong number of arguments for 'HGET' command\r\n";

  return engine.hget(args);
}

std::string hdel_handler(std::vector<std::string> &args, RedisWrapper &engine) {
  if (args.size() != 3)
    return "-ERR wrong number of arguments for 'HDEL' command\r\n";

  return engine.hdel(args);
}

std::string hkeys_handler(std::vector<std::string> &args,
                          RedisWrapper &engine) {
  if (args.size() != 2)
    return "-ERR wrong number of arguments for 'HKEYS' command\r\n";

  return engine.hkeys(args);
}

// ***************************** 链表操作 ****************************
std::string lpush_handler(std::vector<std::string> &args,
                          RedisWrapper &engine) {
  if (args.size() != 3)
    return "-ERR wrong number of arguments for 'LPUSH' command\r\n";

  return engine.lpush(args);
}

std::string rpush_handler(std::vector<std::string> &args,
                          RedisWrapper &engine) {
  if (args.size() != 3)
    return "-ERR wrong number of arguments for 'RPUSH' command\r\n";

  return engine.rpush(args);
}

std::string lpop_handler(std::vector<std::string> &args, RedisWrapper &engine) {
  if (args.size() != 2)
    return "-ERR wrong number of arguments for 'LPOP' command\r\n";

  return engine.lpop(args);
}

std::string rpop_handler(std::vector<std::string> &args, RedisWrapper &engine) {
  if (args.size() != 2)
    return "-ERR wrong number of arguments for 'RPOP' command\r\n";

  return engine.rpop(args);
}

std::string llen_handler(std::vector<std::string> &args, RedisWrapper &engine) {
  if (args.size() != 3)
    return "-ERR wrong number of arguments for 'LLEN' command\r\n";

  return engine.llen(args);
}

std::string lrange_handler(std::vector<std::string> &args,
                           RedisWrapper &engine) {
  if (args.size() != 4)
    return "-ERR wrong number of arguments for 'LRANGE' command\r\n";

  return engine.lrange(args);
}

// ****************************** 有序集合操作 ******************************
std::string zadd_handler(std::vector<std::string> &args, RedisWrapper &engine) {
  if (args.size() < 4 || (args.size() - 2) % 2 != 0) {
    return "-ERR wrong number of arguments for 'zadd' command\r\n";
  }
  return engine.zadd(args);
}
std::string zrem_handler(std::vector<std::string> &args, RedisWrapper &engine) {
  if (args.size() < 3) {
    return "-ERR wrong number of arguments for 'zrem' command\r\n";
  }
  return engine.zrem(args);
}
std::string zrange_handler(std::vector<std::string> &args,
                           RedisWrapper &engine) {
  if (args.size() < 4) {
    return "-ERR wrong number of arguments for 'zrange' command\r\n";
  }
  return engine.zrange(args);
}
std::string zcard_handler(std::vector<std::string> &args,
                          RedisWrapper &engine) {
  if (args.size() != 2) {
    return "-ERR wrong number of arguments for 'zcard' command\r\n";
  }
  return engine.zcard(args);
}
std::string zscore_handler(std::vector<std::string> &args,
                           RedisWrapper &engine) {
  if (args.size() != 3) {
    return "-ERR wrong number of arguments for 'zscore' command\r\n";
  }
  return engine.zscore(args);
}
std::string zincrby_handler(std::vector<std::string> &args,
                            RedisWrapper &engine) {
  if (args.size() != 4) {
    return "-ERR wrong number of arguments for 'zincrby' command\r\n";
  }
  return engine.zincrby(args);
}

std::string zrank_handler(std::vector<std::string> &args,
                          RedisWrapper &engine) {
  if (args.size() != 3) {
    return "-ERR wrong number of arguments for 'zrank' command\r\n";
  }
  return engine.zrank(args);
}


// ******************************* 无序集合操作 ******************************
std::string sadd_handler(std::vector<std::string>& args,RedisWrapper& engine) 
{
  if(args.size()<3) 
  {
    return "-ERR wrong number of arguments for 'sadd' command\r\n";
  }
  return engine.sadd(args);
}

std::string srem_handler(std::vector<std::string>& args,RedisWrapper& engine) {
  if (args.size() < 3) {
    return "-ERR wrong number of arguments for 'srem' command\r\n";
  }
  return engine.srem(args);
}


std::string sismember_handler(std::vector<std::string>& args,
                              RedisWrapper& engine) 
{
  if(args.size()!=3) 
  {
    return "-ERR wrong number of arguments for 'sismember' command\r\n";
  }
  return engine.sismember(args);
}


std::string scard_handler(std::vector<std::string>& args,
                          RedisWrapper& engine) 
{
  if(args.size()!=2) 
  {
    return "-ERR wrong number of arguments for 'scard' command\r\n";
  }
  return engine.scard(args);
}

std::string smembers_handler(std::vector<std::string>& args,
                             RedisWrapper& engine) 
{
  if (args.size()!=2) 
  {
    return "-ERR wrong number of arguments for 'smembers' command\r\n";
  }
  return engine.smembers(args);
}