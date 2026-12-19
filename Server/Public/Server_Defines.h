#pragma once

#include "Shared_Macros.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <bitset>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iosfwd>
#include <iostream>
#include <iterator>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <random>
#include <ranges>
#include <set>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

NS_BEGIN(LostArk::Shared)
enum class CHARACTER_CLASS_ID : uint8_t;
enum class WORLD_ID : uint8_t;
NS_END

NS_BEGIN(LostArk::Server)

using LostArk::Shared::CHARACTER_CLASS_ID;
using LostArk::Shared::WORLD_ID;


// Server 헤더와 독립 도구가 같은 표준 타입 이름을 사용한다.
using std::abs;
using std::adjacent_find;
using std::any_of;
using std::array;
using std::atomic;
using std::atomic_bool;
using std::atomic_flag;
using std::bitset;
using std::cerr;
using std::char_traits;
using std::condition_variable;
using std::count;
using std::cout;
using std::deque;
using std::error_code;
using std::exception;
using std::exchange;
using std::fabs;
using std::find;
using std::floor;
using std::fstream;
using std::function;
using std::getline;
using std::greater_equal;
using std::ifstream;
using std::initializer_list;
using std::int32_t;
using std::invalid_argument;
using std::ios;
using std::isfinite;
using std::istream;
using std::istringstream;
using std::length_error;
using std::list;
using std::lock_guard;
using std::make_shared;
using std::make_unique;
using std::map;
using std::max;
using std::memory_order_relaxed;
using std::min;
using std::monostate;
using std::move;
using std::mt19937;
using std::mutex;
using std::nullopt;
using std::numeric_limits;
using std::ofstream;
using std::optional;
using std::ostringstream;
using std::pair;
using std::priority_queue;
using std::quoted;
using std::random_device;
using std::recursive_mutex;
using std::runtime_error;
using std::scoped_lock;
using std::set;
using std::shared_ptr;
using std::size;
using std::size_t;
using std::sort;
using std::span;
using std::streamoff;
using std::streamsize;
using std::string;
using std::string_view;
using std::thread;
using std::to_string;
using std::tuple;
using std::uint16_t;
using std::uint32_t;
using std::uint64_t;
using std::uint8_t;
using std::unique_lock;
using std::unique_ptr;
using std::unordered_map;
using std::unordered_set;
using std::variant;
using std::vector;
using std::weak_ptr;
using std::wostringstream;
using std::ws;
using std::wstring;
using std::wstring_view;

NS_END
