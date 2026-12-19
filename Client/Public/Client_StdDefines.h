#pragma once

#if __has_include("Shared_Macros.h")
#include "Shared_Macros.h"
#else
#include "../../Shared/Public/Shared_Macros.h"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iomanip>
#include <iosfwd>
#include <iterator>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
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
enum class PLAYER_STANCE_ID : uint8_t;
enum class WORLD_ID : uint8_t;
NS_END

NS_BEGIN(Client)
using LostArk::Shared::CHARACTER_CLASS_ID;
using LostArk::Shared::PLAYER_STANCE_ID;
using LostArk::Shared::WORLD_ID;

// Client 헤더와 독립 도구가 같은 표준 타입 이름을 사용한다.
using std::array;
using std::atomic;
using std::atomic_bool;
using std::atomic_flag;
using std::condition_variable;
using std::deque;
using std::error_code;
using std::exception;
using std::format;
using std::fstream;
using std::function;
using std::ifstream;
using std::initializer_list;
using std::invalid_argument;
using std::istringstream;
using std::length_error;
using std::list;
using std::lock_guard;
using std::map;
using std::monostate;
using std::mutex;
using std::nullopt;
using std::numeric_limits;
using std::ofstream;
using std::optional;
using std::ostringstream;
using std::pair;
using std::recursive_mutex;
using std::runtime_error;
using std::scoped_lock;
using std::set;
using std::shared_ptr;
using std::size_t;
using std::span;
using std::string;
using std::string_view;
using std::thread;
using std::tuple;
using std::unique_lock;
using std::unique_ptr;
using std::unordered_map;
using std::unordered_set;
using std::variant;
using std::vector;
using std::weak_ptr;
using std::wostringstream;
using std::wstring;
using std::wstring_view;

NS_END

// 클라이언트의 독립 도구와 게임 코드가 같은 타입을 사용한다.
using namespace Client;
