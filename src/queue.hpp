#pragma once
#include<vector>
#include<cstddef>

template<class T>
class Queue{
    private:
    std::size_t s;
    std::vector<T> q;
    std::size_t front;
    std::size_t rear;
    std:: size_t count;

    public:
    explicit Queue(std:: size_t n) : s(n),front(0),rear(0),q(n),count(0){
        q.reserve(n);
    }
    bool push(const T& item){
        if(count == s){
            return false;
        }
        if(rear == s && front != 0){
            rear = 0;
        }
        q[rear] = item;
        count++;
        rear++;
        return true;
    }
    bool pop(T& out){
            if(count == 0){
                return false;
            }
        if(front == s && rear != 0){
            front = 0;
        }
        out = q[front];
        front++;
        count--;
        return true;
    }
    std::size_t size() const{
        return count;
    }
    std:: size_t capacity() const{
        return q.size();
    }
    bool empty() const{
        return count == 0;
    }
};