#pragma once

// WTF::Function as std::function, as far as the repatch queue uses it.

#include <functional>

template<typename T> using Function = std::function<T>;
