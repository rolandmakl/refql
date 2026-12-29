#ifndef REFQL_TEST_PMR_DOMAIN_H
#define REFQL_TEST_PMR_DOMAIN_H

#include <memory_resource>
#include <string>
#include <string_view>

struct label
{
    using allocator_type = std::pmr::polymorphic_allocator<>;
    std::pmr::string text;

    explicit label(allocator_type alloc = {}) : text(alloc) {}
    label(std::string_view value, allocator_type alloc = {}) : text(value, alloc) {}
    label(const label& other, allocator_type alloc) : text(other.text, alloc) {}
    label(label&& other, allocator_type alloc) : text(std::move(other.text), alloc) {}

    allocator_type get_allocator() const { return text.get_allocator(); }
};

static_assert(std::uses_allocator_v<label, label::allocator_type>);

#ifdef REFQL_SQLITE_PMR_H
namespace refql::sqlite {

template<>
struct codec<label>
{
    static constexpr auto storage = storage_class::text;
    static result<void> bind(statement& stmt, int i, const label& value)
    {
        return codec<std::pmr::string>::bind(stmt, i, value.text);
    }
    static result<label> read(const row_view& row, int i, std::pmr::memory_resource& resource)
    {
        return row.text(i).transform([&](std::string_view bytes) { return label(bytes, &resource); });
    }
    static result<label> read(const row_view& row, int i)
    {
        return read(row, i, *std::pmr::get_default_resource());
    }
};

} // namespace refql::sqlite
#endif

#ifdef REFQL_POSTGRES_PMR_H
namespace refql::postgres {

template<>
struct codec<label>
{
    static constexpr auto type = data_type::text;
    static result<std::string> encode(const label& value)
    {
        return codec<std::pmr::string>::encode(value.text);
    }
    static result<label> decode(std::string_view bytes, std::pmr::memory_resource& resource)
    {
        return label(bytes, &resource);
    }
    static result<label> decode(std::string_view bytes)
    {
        return decode(bytes, *std::pmr::get_default_resource());
    }
};

} // namespace refql::postgres
#endif

#endif // REFQL_TEST_PMR_DOMAIN_H
