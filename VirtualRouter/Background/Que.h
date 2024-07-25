#ifndef QUE_H
#define QUE_H

#include <vector>
#include <stdexcept>

template<typename T>
class RingBuffer {
public:
    explicit RingBuffer(size_t capacity);
    void enqueue(const T& item);
    T dequeue();
    bool isEmpty() const;
    bool isFull() const;
    size_t size() const;
    size_t capacity() const;

private:
    std::vector<T> buffer_;
    size_t head_;
    size_t tail_;
    bool full_;
};


#endif
