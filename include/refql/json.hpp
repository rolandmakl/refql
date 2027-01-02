#ifndef REFQL_JSON_H
#define REFQL_JSON_H

#include <refql/pmr/types.hpp>
#include <array>
#include <concepts>
#include <initializer_list>
#include <limits>
#include <cstdint>
#include <string_view>
#include <type_traits>
#include <utility>

namespace refql {

// Paths own every byte, including keys originating in a runtime string.
// Short paths also support persistent constant expressions in C++20.
class json_path
{
public:
    struct segment
    {
        std::string_view key;
        int index = -1;
        constexpr segment(std::string_view text) : key(text) {}
        template<class Alloc>
        constexpr segment(const std::basic_string<char, std::char_traits<char>, Alloc>& text) : key(text) {}
        template<std::size_t N> constexpr segment(const char (&s)[N]) : key(s, N - 1) {}
        template<std::integral I> requires (!std::same_as<I, bool>)
        constexpr segment(I i) : index(i >= 0 && static_cast<std::uintmax_t>(i) <= std::numeric_limits<int>::max()
                                      ? static_cast<int>(i) : -2) {}
    };

private:
    std::array<char, 64> local_{};
    std::vector<char> extended_;
    std::size_t used_ = 0, count_ = 0;
    bool valid_ = true;

    constexpr void push(char c)
    {
        if (used_ < local_.size()) local_[used_] = c;
        else {
            if (extended_.empty()) extended_.assign(local_.begin(), local_.end());
            extended_.push_back(c);
        }
        ++used_;
    }

public:
    constexpr json_path() = default;
    constexpr json_path(std::initializer_list<segment> parts)
    {
        for (auto part : parts) push_back(part);
    }

    constexpr void push_back(segment part)
    {
        if (!valid()) return;
        if (++count_ > 64 || part.index == -2) { valid_ = false; return; }
        push(part.index < 0 ? 'k' : 'i');
        if (part.index < 0) {
            for (auto c : part.key) {
                if (c == '"' || c == '\\' || static_cast<unsigned char>(c) < 32) { valid_ = false; return; }
                push(c);
            }
            push(0);
        } else {
            for (unsigned shift = 0; shift < 32; shift += 8)
                push(static_cast<char>(static_cast<unsigned>(part.index) >> shift));
        }
    }

    [[nodiscard]] constexpr bool valid() const noexcept { return valid_ && (used_ <= local_.size() || extended_.size() == used_); }
    [[nodiscard]] constexpr std::size_t size() const noexcept { return count_; }

    constexpr void visit(auto key, auto index) const
    {
        if (!valid()) return;
        auto data = extended_.empty() ? local_.data() : extended_.data();
        for (std::size_t i = 0; i < used_;) {
            if (data[i++] == 'k') {
                std::string_view name(data + i);
                key(name);
                i += name.size() + 1;
            } else {
                unsigned n = 0;
                for (unsigned shift = 0; shift < 32; shift += 8)
                    n |= unsigned(static_cast<unsigned char>(data[i++])) << shift;
                index(int(n));
            }
        }
    }
};

enum class json_kind { missing, null, boolean, number, string, array, object };
struct json_null_t {};
inline constexpr json_null_t json_null{};

namespace detail {

// Binary selects database storage. Even a borrowed document exposes UTF-8.
template<class Text> struct document_allocator {};
template<> struct document_allocator<pmr::string> { using allocator_type = pmr::string::allocator_type; };

template<bool Binary, class Text>
class document : public document_allocator<Text>
{
    Text text_;
public:
    static constexpr bool binary = Binary;
    using storage_type = Text;

    document() : text_("null") {}
    explicit document(std::string_view text) : text_(text) {}
    template<class S> requires std::same_as<S, Text>
    explicit document(S&& text) : text_(std::move(text)) {}
    document(std::string_view text, std::pmr::memory_resource& resource)
        requires std::same_as<Text, pmr::string> : text_(text, &resource) {}

    explicit document(pmr::string::allocator_type alloc)
        requires std::same_as<Text, pmr::string> : text_("null", alloc) {}
    document(std::string_view text, pmr::string::allocator_type alloc)
        requires std::same_as<Text, pmr::string> : text_(text, alloc) {}
    document(const document& other, pmr::string::allocator_type alloc)
        requires std::same_as<Text, pmr::string> : text_(other.text_, alloc) {}
    document(document&& other, pmr::string::allocator_type alloc)
        requires std::same_as<Text, pmr::string> : text_(std::move(other.text_), alloc) {}

    [[nodiscard]] std::string_view text() const noexcept { return text_; }
    [[nodiscard]] auto get_allocator() const requires std::same_as<Text, pmr::string>
    { return text_.get_allocator(); }
    bool operator==(const document& other) const { return text_ == other.text_; }
};

template<class T> struct document_traits : std::false_type {};
template<bool B, class S> struct document_traits<document<B, S>> : std::true_type {};
template<class T> concept json_document = document_traits<T>::value;
template<class T> concept owning_document = json_document<T> && !std::same_as<typename T::storage_type, std::string_view>;
template<class T> concept borrowed_document = json_document<T> && !owning_document<T>;

} // namespace detail

using json = detail::document<false, std::string>;
using jsonb = detail::document<true, std::string>;
using json_view = detail::document<false, std::string_view>;
using jsonb_view = detail::document<true, std::string_view>;

namespace pmr {
using json = detail::document<false, string>;
using jsonb = detail::document<true, string>;
} // namespace pmr

} // namespace refql

#endif // REFQL_JSON_H
