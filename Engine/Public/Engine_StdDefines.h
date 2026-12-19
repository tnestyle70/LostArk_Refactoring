#pragma once

// Engine SDK에는 Shared_Macros.h가 이 헤더와 함께 설치된다. 소스 도구는 Shared의 원본을 읽는다.
#if __has_include("Shared_Macros.h")
#include "Shared_Macros.h"
#else
#include "../../Shared/Public/Shared_Macros.h"
#endif

// 장치나 DLL을 쓰지 않는 JSON·모델 도구도 Engine 공개 타입을 같은 이름으로 읽는다.
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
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
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

NS_BEGIN(Engine)
using std::array;
using std::atomic;
using std::atomic_bool;
using std::atomic_flag;
using std::deque;
using std::error_code;
using std::exception;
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
