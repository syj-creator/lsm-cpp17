#pragma once
#include <set>

template <class T>
std::set<T> compressSet(const std::set<T>& s) 
{
    if(s.empty())  return std::set<T>{};
    std::set<T> result;
    auto it=s.begin();
    while(it!=s.end()) 
    {
        T current=*it;
        T max_in_sequence=current;
        
        //寻找连续序列的最后一个元素
        auto next=it;
        ++next;
        while(next!=s.end()&&*next==max_in_sequence+1) 
        {
            max_in_sequence=*next;
            ++next;
        }
        
        // 只保留连续序列中的最大值
        result.insert(max_in_sequence);
        
        // 移动到下一个不连续的元素
        it=next;
    }
    return result;
}