#pragma once
#include<mutex>
#include"queue.hpp"

template<class T>
class LockedQueue{
    private:
    Queue<T> q;
    mutable std::mutex mtx;
    public:
    explicit LockedQueue(std::size_t s) : q(s){};
    bool push(const T& item){
        std::lock_guard<std::mutex> lock(mtx);
        return q.push(item);
    }
    bool pop(T& out){
        std::lock_guard<std::mutex> lock(mtx);
        return q.pop(out);
    }
     std::size_t size() const{
        std::lock_guard<std::mutex> lock(mtx);
        return q.size();
    }
    std::size_t capacity() const{
        std::lock_guard<std::mutex> lock(mtx);
        return q.capacity();
    }
    bool empty() const{
        std::lock_guard<std::mutex> lock(mtx);
        return q.size() == 0;
    }

};