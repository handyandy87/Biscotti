#pragma once

// WTF::Vector on std::vector, as far as the repatch queue uses it.

#include <utility>
#include <vector>

template<typename T>
class Vector : public std::vector<T> {
public:
    using std::vector<T>::vector;
    void append(T&& value) { this->push_back(std::move(value)); }
    bool isEmpty() const { return this->empty(); }
};
