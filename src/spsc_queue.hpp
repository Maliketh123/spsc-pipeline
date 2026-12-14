#pragma once
#include<vector>
#include<atomic>

template<class T>
class SpscQueue{
    std::atomic<std::size_t> s;
    std::vector<T> q;
    std::atomic<std::size_t> count;
    std::atomic<std::size_t> front;
    std::atomic<std::size_t> rear;
    public:
    explicit SpscQueue(std:: size_t size) : q(size){
        s.store(size);
        q.reserve(size);
        count.store(0);
        front.store(0);
        rear.store(0);
    }
    SpscQueue& operator=(const SpscQueue&) =delete;
    SpscQueue& operator=(const SpscQueue&&) = delete;
    bool push(const T& item){
        if(count.load() == s.load())return false;
        if(rear.load() == s.load() && front.load() != 0){
            rear.store(0);
        }
        auto local = rear.fetch_add(1);
        q[local] = item;
        count++;
        return true;
    }

    bool pop(T& out){
        if(count.load() == 0)return false;
        if(front.load() == s.load() && rear.load() != 0){
            front.store(0);
        }
        auto local = front.fetch_add(1);
        out = q[local];
        count--;
        return true;
    }

    std::size_t size() const{
        return count.load();
    }
    std::size_t capacity() const{
        return s.load();
    }
    bool empty()const{
        return count.load() == 0;
    }

};