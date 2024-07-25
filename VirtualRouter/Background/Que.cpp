#include "Que.h"
#include <stdexcept>

template class RingBuffer<std::string>;


template<typename T>
RingBuffer<T>::RingBuffer(size_t capacity)
    : buffer_(capacity), head_(0), tail_(0), full_(false) {}

template<typename T>
void RingBuffer<T>::enqueue(const T& item) {
    buffer_[head_] = item;

    if (full_) {
        tail_ = (tail_ + 1) % buffer_.size();
    }

    head_ = (head_ + 1) % buffer_.size();
    full_ = (head_ == tail_);
}

template<typename T>
T RingBuffer<T>::dequeue() {
    if (isEmpty()) {
        throw std::runtime_error("Queue is empty");
    }

    auto item = buffer_[tail_];
    full_ = false;
    tail_ = (tail_ + 1) % buffer_.size();
    return item;
}

template<typename T>
bool RingBuffer<T>::isEmpty() const {
    return (!full_ && (head_ == tail_));
}

template<typename T>
bool RingBuffer<T>::isFull() const {
    return full_;
}

template<typename T>
size_t RingBuffer<T>::size() const {
    return buffer_.size();
}

template<typename T>
size_t RingBuffer<T>::capacity() const {
    return buffer_.capacity();
}
