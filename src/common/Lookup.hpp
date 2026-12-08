#pragma once

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>
#include <utility>

// A name -> value table: a short constexpr list of pairs is clearer than a
// chain of string comparisons, and stays a single place to add a name.
template <typename Value, std::size_t N>
using NameTable = std::array<std::pair<std::string_view, Value>, N>;

// The value table pairs with key, or nullopt. Several names may share a
// value (aliases); the first matching row wins.
template <typename Value, std::size_t N>
constexpr std::optional<Value> Lookup(const NameTable<Value, N>& table, std::string_view key)
{
    const auto it = std::ranges::find(table, key, &std::pair<std::string_view, Value>::first);
    return it == table.end() ? std::nullopt : std::optional<Value>(it->second);
}
